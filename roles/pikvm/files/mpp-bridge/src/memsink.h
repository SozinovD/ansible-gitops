// SPDX-License-Identifier: GPL-3.0-or-later
//
// uStreamer memsink protocol (POSIX shared memory frame sink), version 7.
// Layout and locking follow ustreamer 6.47 src/libs/{memsinksh.h,frame.h,memsink.c}
// so that kvmd-media, kvmd-vnc and the Janus plugin can read what we publish.

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#define MS_MAGIC ((uint64_t)0xCAFEBABECAFEBABE)
#define MS_VERSION ((uint32_t)7)

// V4L2 fourcc values used by ustreamer
#define MS_FOURCC(a, b, c, d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define MS_FMT_H264 MS_FOURCC('H', '2', '6', '4')    // V4L2_PIX_FMT_H264
#define MS_FMT_JPEG MS_FOURCC('J', 'P', 'E', 'G')    // V4L2_PIX_FMT_JPEG
#define MS_FMT_MJPEG MS_FOURCC('M', 'J', 'P', 'G')   // V4L2_PIX_FMT_MJPEG
#define MS_FMT_UYVY MS_FOURCC('U', 'Y', 'V', 'Y')    // V4L2_PIX_FMT_UYVY
#define MS_FMT_YUYV MS_FOURCC('Y', 'U', 'Y', 'V')    // V4L2_PIX_FMT_YUYV
#define MS_FMT_RGB24 MS_FOURCC('R', 'G', 'B', '3')   // V4L2_PIX_FMT_RGB24

typedef long double ldf;

// Must match us_memsink_shared_s (aarch64: sizeof == 144)
typedef struct {
	uint64_t magic;
	uint32_t version;
	uint64_t id;
	size_t used;
	ldf last_client_ts;
	bool key_requested;
	uint32_t width;
	uint32_t height;
	uint32_t format;
	uint32_t stride;
	bool online;
	bool key;
	uint32_t gop;
	ldf grab_begin_ts;
	ldf grab_end_ts;
	ldf encode_begin_ts;
	ldf encode_end_ts;
} ms_shared_s;

typedef struct {
	const char *name;
	const char *obj;
	size_t data_size;
	bool server;
	int fd;
	ms_shared_s *mem;
	uint64_t last_readed_id;
	bool has_clients;
	ldf unsafe_last_client_ts;
	uint32_t client_ttl;
} ms_sink_s;

ldf ms_now(void);
uint64_t ms_now_id(void);

ms_sink_s *ms_open(const char *name, const char *obj, bool server, mode_t mode, bool rm, uint32_t client_ttl, bool quiet);
void ms_close(ms_sink_s *sink);

// Server side: true when a client is alive or the sink must be (re)initialised
bool ms_server_check(ms_sink_s *sink, const ms_shared_s *frame_meta);
// Lock-free peek: a client asked for a key frame (the flag is a single bool)
bool ms_server_key_requested(const ms_sink_s *sink);
// Returns 0 = published, 1 = skipped (a reader holds the lock), -1 = error.
int ms_server_put(ms_sink_s *sink, const uint8_t *data, size_t used, const ms_shared_s *meta, bool *key_requested);

// Client side. Returns 1 = new frame, 0 = no data, -1 = error.
int ms_client_get(ms_sink_s *sink, ms_shared_s *meta, uint8_t *data, size_t data_cap, bool key_required, double timeout);
