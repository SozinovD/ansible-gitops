// SPDX-License-Identifier: GPL-3.0-or-later

#include "memsink.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static ldf now_monotonic(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (ldf)ts.tv_sec + ((ldf)ts.tv_nsec) / 1000000000.0L;
}

ldf ms_now(void) {
	return now_monotonic();
}

static uint32_t triple_u32(uint64_t x) {
	x ^= x >> 32;
	x *= 0xd6e8feb86659fd93ULL;
	x ^= x >> 32;
	x *= 0xd6e8feb86659fd93ULL;
	x ^= x >> 32;
	return (uint32_t)x;
}

uint64_t ms_now_id(void) {
	const uint64_t now = (uint64_t)(now_monotonic() * 1000000.0L);
	return (uint64_t)triple_u32(now) | ((uint64_t)triple_u32(now + 12345) << 32);
}

static size_t calculate_size(const char *obj) {
	const char *ptr = strrchr(obj, ':');
	if (ptr == NULL) {
		ptr = strrchr(obj, '.');
	}
	if (ptr != NULL) {
		ptr += 1;
		if (!strcasecmp(ptr, "jpeg")) {
			return 4 * 1024 * 1024;
		} else if (!strcasecmp(ptr, "h264")) {
			return 2 * 1024 * 1024;
		} else if (!strcasecmp(ptr, "raw")) {
			return 1920 * 1200 * 3; // RGB
		}
	}
	return 0;
}

static int flock_timedwait(int fd, double timeout) {
	const ldf deadline_ts = now_monotonic() + timeout;
	int retval = -1;
	while (true) {
		retval = flock(fd, LOCK_EX | LOCK_NB);
		if (retval == 0 || errno != EWOULDBLOCK || now_monotonic() > deadline_ts) {
			break;
		}
		if (usleep(1000) < 0) {
			break;
		}
	}
	return retval;
}

static uint8_t *data_of(ms_shared_s *mem) {
	return (uint8_t *)(mem) + sizeof(ms_shared_s);
}

ms_sink_s *ms_open(const char *name, const char *obj, bool server, mode_t mode, bool rm, uint32_t client_ttl, bool quiet) {
	(void)rm;
	ms_sink_s *sink = calloc(1, sizeof(*sink));
	sink->name = name;
	sink->obj = obj;
	sink->server = server;
	sink->client_ttl = client_ttl;
	sink->fd = -1;

	if ((sink->data_size = calculate_size(obj)) == 0) {
		fprintf(stderr, "%s-sink: invalid object suffix\n", name);
		goto error;
	}

	const mode_t mask = umask(0);
	sink->fd = shm_open(obj, (server ? O_RDWR | O_CREAT : O_RDWR), mode);
	umask(mask);
	if (sink->fd == -1) {
		if (!quiet) {
			perror("shm_open");
		}
		goto error;
	}
	if (server && ftruncate(sink->fd, sizeof(ms_shared_s) + sink->data_size) < 0) {
		perror("ftruncate");
		goto error;
	}
	sink->mem = mmap(NULL, sizeof(ms_shared_s) + sink->data_size, PROT_READ | PROT_WRITE, MAP_SHARED, sink->fd, 0);
	if (sink->mem == MAP_FAILED) {
		perror("mmap");
		sink->mem = NULL;
		goto error;
	}
	if (server) {
		// The object is kept across restarts of the bridge: kvmd-media holds it open and polls it
		// between its sessions, so it must never be replaced, only its content. A new object is
		// zeroed until the first frame is published: without the magic every liveness check would
		// take the empty sink for one with clients (the lab chain always had a reader from the
		// start, so this was never seen there). The frame of an earlier bridge is not ours.
		if (flock(sink->fd, LOCK_EX) == 0) {
			sink->mem->magic = MS_MAGIC;
			sink->mem->version = MS_VERSION;
			sink->mem->used = 0;
			sink->mem->key_requested = false;
			flock(sink->fd, LOCK_UN);
		}
	}
	return sink;

error:
	if (!quiet) {
		fprintf(stderr, "%s-sink: can't open shared memory %s\n", name, obj);
	}
	if (sink->fd >= 0) {
		close(sink->fd);
	}
	free(sink);
	return NULL;
}

void ms_close(ms_sink_s *sink) {
	if (!sink) {
		return;
	}
	if (sink->mem) {
		munmap(sink->mem, sizeof(ms_shared_s) + sink->data_size);
	}
	if (sink->fd >= 0) {
		close(sink->fd);
	}
	free(sink);
}

static bool geometry_differs(const ms_shared_s *a, const ms_shared_s *b) {
	return (
		a->used != b->used
		|| a->width != b->width
		|| a->height != b->height
		|| a->format != b->format
		|| a->stride != b->stride
		|| a->online != b->online
		|| a->key != b->key
		|| a->gop != b->gop
	);
}

bool ms_server_check(ms_sink_s *sink, const ms_shared_s *frame_meta) {
	if (sink->mem->magic != MS_MAGIC || sink->mem->version != MS_VERSION) {
		return true;
	}

	const ldf unsafe_ts = sink->mem->last_client_ts;
	if (unsafe_ts != sink->unsafe_last_client_ts) {
		// A client touched the sink since our previous check
		sink->unsafe_last_client_ts = unsafe_ts;
		sink->has_clients = true;
		return true;
	}

	if (flock(sink->fd, LOCK_EX | LOCK_NB) < 0) {
		if (errno == EWOULDBLOCK) {
			// A client holds the lock and is reading a frame right now
			sink->has_clients = true;
			return true;
		}
		perror("flock");
		return false;
	}

	const bool has_clients = (sink->mem->last_client_ts + sink->client_ttl > now_monotonic());
	sink->has_clients = has_clients;

	if (flock(sink->fd, LOCK_UN) < 0) {
		perror("flock");
		return false;
	}
	if (has_clients) {
		return true;
	}
	if (frame_meta != NULL && geometry_differs(sink->mem, frame_meta)) {
		return true;
	}
	return false;
}

bool ms_server_key_requested(const ms_sink_s *sink) {
	return sink->mem->key_requested;
}

int ms_server_put(ms_sink_s *sink, const uint8_t *data, size_t used, const ms_shared_s *meta, bool *key_requested) {
	if (used > sink->data_size) {
		fprintf(stderr, "%s-sink: frame is too big (%zu > %zu)\n", sink->name, used, sink->data_size);
		return 0;
	}

	if (flock_timedwait(sink->fd, 1) == 0) {
		// key_requested and last_client_ts belong to the client side
		const ldf last_client_ts = sink->mem->last_client_ts;
		bool key_req = sink->mem->key_requested;

		memcpy(data_of(sink->mem), data, used);
		*sink->mem = *meta;
		sink->mem->id = ms_now_id();
		sink->mem->magic = MS_MAGIC;
		sink->mem->version = MS_VERSION;
		sink->mem->used = used;
		sink->mem->last_client_ts = last_client_ts;

		// A pending keyframe request is served by the key frame published now
		if (key_req && meta->key) {
			key_req = false;
		}
		sink->mem->key_requested = key_req;
		if (key_requested != NULL) {
			*key_requested = key_req;
		}

		sink->has_clients = (sink->mem->last_client_ts + sink->client_ttl > now_monotonic());

		if (flock(sink->fd, LOCK_UN) < 0) {
			perror("flock");
			return -1;
		}
	} else if (errno == EWOULDBLOCK) {
		// A reader is slow; skip this frame like ustreamer does
		return 1;
	} else {
		perror("flock");
		return -1;
	}
	return 0;
}

int ms_client_get(ms_sink_s *sink, ms_shared_s *meta, uint8_t *data, size_t data_cap, bool key_required, double timeout) {
	// Polls the sink until a new frame appears or the timeout expires. Like the Python
	// client of ustreamer it releases the lock and sleeps 1 ms between the attempts,
	// otherwise the publisher can never take the lock for its next frame.
	const ldf deadline_ts = now_monotonic() + timeout;

	while (true) {
		if (flock(sink->fd, LOCK_EX | LOCK_NB) == 0) {
			int retval = 0;

			if (sink->mem->magic != MS_MAGIC) {
				retval = 0; // not initialised yet
			} else if (sink->mem->version != MS_VERSION) {
				fprintf(stderr, "%s-sink: protocol version mismatch: sink=%u, required=%u\n",
					sink->name, sink->mem->version, MS_VERSION);
				retval = -1;
			} else {
				// Let the sink know that the client is alive
				sink->mem->last_client_ts = now_monotonic();

				if (sink->mem->id != sink->last_readed_id && sink->mem->used > 0) {
					if (sink->mem->used > data_cap) {
						fprintf(stderr, "%s-sink: frame does not fit (%zu > %zu)\n",
							sink->name, sink->mem->used, data_cap);
						retval = -1;
					} else {
						memcpy(data, data_of(sink->mem), sink->mem->used);
						*meta = *sink->mem;
						sink->last_readed_id = sink->mem->id;
						if (key_required) {
							sink->mem->key_requested = true;
						}
						retval = 1;
					}
				}
			}

			if (flock(sink->fd, LOCK_UN) < 0) {
				perror("flock");
				retval = -1;
			}
			if (retval != 0) {
				return retval;
			}
		} else if (errno != EWOULDBLOCK) {
			perror("flock");
			return -1;
		}

		if (now_monotonic() > deadline_ts) {
			return 0;
		}
		usleep(1000);
	}
}
