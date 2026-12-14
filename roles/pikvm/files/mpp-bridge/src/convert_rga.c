// SPDX-License-Identifier: GPL-3.0-or-later
//
// UYVY / YUYV -> NV12 on the Rockchip 2D engine (RGA) through librga (im2d API).
//
// Cache coherency. The source is the copy of the memsink frame in a dma-heap buffer, written by
// the CPU (memcpy under the sink lock); the engine reads DRAM behind an IOMMU. Before every job
// the CPU cache of that buffer is cleaned explicitly (DMA_BUF_IOCTL_SYNC, rga_src_flush()), and
// both buffers are imported once as RGA handles, so a job only pays for the submit. The
// destination is the dma-buf of the encoder input: the CPU never writes to it in this mode, so
// the cache clean of the encoder (mpp_buffer_sync_end) has nothing stale to write back over the
// engine output. A frame written by the CPU has to start with the cache invalidate of
// mpp_buffer_sync_begin, which drops the lines the engine changed behind the CPU.
//
// The source is a dma-heap buffer and not malloc'ed memory because the RGA driver of the vendor
// kernel maps pinned user pages as a single DMA segment only (rga_dma_map_sgt), which strict
// IOMMU domains never deliver for scattered pages; dma-buf imports (rga_dma_map_fd) may scatter.

#include "convert_rga.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if HAVE_RGA
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <linux/dma-buf.h>

#include <time.h>

#include <rga/im2d.h>

// dma-heap UAPI: the vendor kernel carries heap_flags, mainline does not
struct rga_heap_alloc_vendor {
	uint64_t len;
	uint32_t fd;
	uint32_t fd_flags;
	uint64_t heap_flags;
};

struct rga_heap_alloc_mainline {
	uint64_t len;
	uint32_t fd;
	uint32_t fd_flags;
};

struct rga_src {
	uint8_t *data;
	size_t size;
	int fd; // -1: plain memory
	char why[128]; // why the dma-heap was not used
};

struct rga_cvt {
	rga_buffer_handle_t src, dst;
	// parameters of the imported buffers
	int src_fd;
	int dst_fd;
	double job_ms;
	uint32_t width, height, format;
	int src_stride; // pixels
	int y_stride, v_stride;
	uint32_t dst_gen;
	char version[96];
	char err[192];
};

static void set_err(rga_cvt_s *c, const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(c->err, sizeof(c->err), fmt, ap);
	va_end(ap);
}

bool rga_heap_alloc(size_t size, int *fd, uint8_t **va, char *err, size_t err_cap) {
	const int heap = open("/dev/dma_heap/system", O_RDWR | O_CLOEXEC);
	if (heap < 0) {
		snprintf(err, err_cap, "/dev/dma_heap/system: %s", strerror(errno));
		return false;
	}
	struct rga_heap_alloc_vendor v = { .len = size, .fd_flags = O_CLOEXEC | O_RDWR };
	struct rga_heap_alloc_mainline m = { .len = size, .fd_flags = O_CLOEXEC | O_RDWR };
	if (ioctl(heap, _IOWR('H', 0x0, struct rga_heap_alloc_vendor), &v) == 0) {
		*fd = v.fd;
	} else if (ioctl(heap, _IOWR('H', 0x0, struct rga_heap_alloc_mainline), &m) == 0) {
		*fd = m.fd;
	} else {
		snprintf(err, err_cap, "DMA_HEAP_IOCTL_ALLOC of %zu bytes: %s", size, strerror(errno));
		close(heap);
		return false;
	}
	close(heap);
	*va = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, *fd, 0);
	if (*va == MAP_FAILED) {
		snprintf(err, err_cap, "mmap of a %zu byte dma-heap buffer: %s", size, strerror(errno));
		close(*fd);
		*fd = -1;
		return false;
	}
	return true;
}

rga_src_s *rga_src_alloc(size_t size, char *err, size_t err_cap) {
	rga_src_s *s = calloc(1, sizeof(*s));
	if (!s) {
		snprintf(err, err_cap, "out of memory");
		return NULL;
	}
	s->fd = -1;
	if (!rga_heap_alloc(size, &s->fd, &s->data, err, err_cap)) {
		snprintf(s->why, sizeof(s->why), "%s", err);
		s->data = malloc(size);
		if (!s->data) {
			snprintf(err, err_cap, "out of memory");
			free(s);
			return NULL;
		}
	}
	s->size = size;
	return s;
}

void rga_src_free(rga_src_s *s) {
	if (!s) {
		return;
	}
	if (s->fd >= 0) {
		munmap(s->data, s->size);
		close(s->fd);
	} else {
		free(s->data);
	}
	free(s);
}

uint8_t *rga_src_data(const rga_src_s *s) {
	return s->data;
}

size_t rga_src_size(const rga_src_s *s) {
	return s->size;
}

int rga_src_fd(const rga_src_s *s) {
	return s->fd;
}

bool rga_src_flush(rga_src_s *s) {
	if (s->fd < 0) {
		errno = EINVAL;
		return false;
	}
	struct dma_buf_sync sync = { .flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE };
	if (ioctl(s->fd, DMA_BUF_IOCTL_SYNC, &sync) < 0) {
		return false;
	}
	return true;
}

bool rga_cvt_supported(uint32_t format) {
	return format == MS_FMT_UYVY || format == MS_FMT_YUYV;
}

static int rga_format(uint32_t format) {
	switch (format) {
		case MS_FMT_UYVY: return RK_FORMAT_UYVY_422;
		case MS_FMT_YUYV: return RK_FORMAT_YUYV_422;
		default: return 0;
	}
}

// "RGA version           : RGA_2_Enhance \n" -> "RGA_2_Enhance"
static const char *field(char *out, size_t cap, const char *text, const char *key) {
	const char *p = strstr(text, key);
	p = p ? strchr(p, ':') : NULL;
	if (!p) {
		return NULL;
	}
	p++;
	while (*p == ' ') {
		p++;
	}
	size_t n = 0;
	while (p[n] && p[n] != '\n' && p[n] != ' ' && n + 1 < cap) {
		out[n] = p[n];
		n++;
	}
	out[n] = '\0';
	return n ? out : NULL;
}

rga_cvt_s *rga_cvt_open(char *err, size_t err_cap) {
	rga_cvt_s *c = calloc(1, sizeof(*c));
	if (!c) {
		snprintf(err, err_cap, "out of memory");
		return NULL;
	}
	c->src_fd = -1;
	c->dst_fd = -1;
	if (access("/dev/rga", R_OK | W_OK) < 0) {
		snprintf(err, err_cap, "/dev/rga: %s", strerror(errno));
		free(c);
		return NULL;
	}
	const char *query = querystring(RGA_VERSION);
	if (!query || !*query) {
		snprintf(err, err_cap, "librga can't query the RGA driver");
		free(c);
		return NULL;
	}
	char hw[48] = "", api[48] = "";
	const char *v = field(hw, sizeof(hw), query, "RGA version");
	const char *a = field(api, sizeof(api), query, "RGA_api version");
	snprintf(c->version, sizeof(c->version), "%s, rga_api %s, librga %s", v ? v : "unknown",
		a ? a : "?", RGA_API_VERSION);
	return c;
}

void rga_cvt_close(rga_cvt_s *c) {
	if (!c) {
		return;
	}
	if (c->dst) {
		releasebuffer_handle(c->dst);
	}
	if (c->src) {
		releasebuffer_handle(c->src);
	}
	free(c);
}

const char *rga_cvt_version(const rga_cvt_s *c) {
	return c->version;
}

const char *rga_cvt_error(const rga_cvt_s *c) {
	return c->err;
}

double rga_cvt_job_ms(const rga_cvt_s *c) {
	return c->job_ms;
}

static bool import_src(rga_cvt_s *c, const rga_src_s *src, int h, int stride_px, int fmt) {
	if (c->src && c->src_fd == src->fd && c->height == (uint32_t)h && c->format == (uint32_t)fmt
		&& c->src_stride == stride_px) {
		return true;
	}
	if (c->src) {
		releasebuffer_handle(c->src);
		c->src = 0;
	}
	im_handle_param_t p = { (uint32_t)stride_px, (uint32_t)h, (uint32_t)fmt };
	c->src = importbuffer_fd(src->fd, &p);
	if (!c->src) {
		set_err(c, "can't import the frame source %dx%d (fd %d)", stride_px, h, src->fd);
		return false;
	}
	c->src_fd = src->fd;
	c->height = (uint32_t)h;
	c->format = (uint32_t)fmt;
	c->src_stride = stride_px;
	return true;
}

static bool import_dst(rga_cvt_s *c, int fd, int y_stride, int v_stride, uint32_t gen) {
	if (c->dst && c->dst_fd == fd && c->y_stride == y_stride && c->v_stride == v_stride
		&& c->dst_gen == gen) {
		return true;
	}
	if (c->dst) {
		releasebuffer_handle(c->dst);
		c->dst = 0;
	}
	im_handle_param_t p = { (uint32_t)y_stride, (uint32_t)v_stride, RK_FORMAT_YCbCr_420_SP };
	c->dst = importbuffer_fd(fd, &p);
	if (!c->dst) {
		set_err(c, "can't import the destination buffer %dx%d (fd %d)", y_stride, v_stride, fd);
		return false;
	}
	c->dst_fd = fd;
	c->y_stride = y_stride;
	c->v_stride = v_stride;
	c->dst_gen = gen;
	return true;
}

bool rga_cvt_frame(rga_cvt_s *c, const ms_shared_s *meta, rga_src_s *src, int dst_fd,
	int y_stride, int v_stride, uint32_t dst_gen) {
	const int w = (int)meta->width;
	const int h = (int)meta->height;
	const int fmt = rga_format(meta->format);
	if (!fmt) {
		set_err(c, "format %u is not a packed YUV 4:2:2 frame", meta->format);
		return false;
	}
	const int stride_px = meta->stride ? (int)(meta->stride / 2) : w;
	if ((w & 1) || (h & 1) || stride_px < w || y_stride < w || v_stride < h
		|| (size_t)stride_px * h * 2 > rga_src_size(src)) {
		set_err(c, "geometry %dx%d stride %d does not fit %dx%d", w, h, stride_px, y_stride, v_stride);
		return false;
	}
	if (src->fd < 0) {
		set_err(c, "the frame source is plain memory (%s)", src->why);
		return false;
	}
	if (!import_src(c, src, h, stride_px, fmt)
		|| !import_dst(c, dst_fd, y_stride, v_stride, dst_gen)) {
		return false;
	}
	if (!rga_src_flush(src)) {
		set_err(c, "can't clean the CPU cache of the frame source: %s", strerror(errno));
		return false;
	}

	rga_buffer_t s = wrapbuffer_handle_t(c->src, w, h, stride_px, h, fmt);
	rga_buffer_t d = wrapbuffer_handle_t(c->dst, w, h, y_stride, v_stride, RK_FORMAT_YCbCr_420_SP);
	rga_buffer_t none;
	memset(&none, 0, sizeof(none));
	const im_rect full = {0, 0, 0, 0};
	struct timespec a, b;
	clock_gettime(CLOCK_MONOTONIC, &a);
	const IM_STATUS st = improcess(s, d, none, full, full, full, IM_SYNC);
	clock_gettime(CLOCK_MONOTONIC, &b);
	c->job_ms = (double)(b.tv_sec - a.tv_sec) * 1000.0 + (double)(b.tv_nsec - a.tv_nsec) / 1000000.0;
	if (st != IM_STATUS_NOERROR && st != IM_STATUS_SUCCESS) {
		set_err(c, "improcess: %s", imStrError_t(st));
		return false;
	}
	return true;
}

#else // !HAVE_RGA

struct rga_src {
	uint8_t *data;
	size_t size;
	int fd;
};

struct rga_cvt {
	char err[128];
};

bool rga_heap_alloc(size_t size, int *fd, uint8_t **va, char *err, size_t err_cap) {
	(void)size;
	(void)va;
	snprintf(err, err_cap, "built without RGA support (make HAVE_RGA=1)");
	*fd = -1;
	return false;
}

rga_src_s *rga_src_alloc(size_t size, char *err, size_t err_cap) {
	rga_src_s *s = calloc(1, sizeof(*s));
	if (!s || !(s->data = malloc(size))) {
		snprintf(err, err_cap, "out of memory");
		free(s);
		return NULL;
	}
	s->fd = -1;
	s->size = size;
	return s;
}

void rga_src_free(rga_src_s *s) {
	if (s) {
		free(s->data);
	}
	free(s);
}

uint8_t *rga_src_data(const rga_src_s *s) {
	return s->data;
}

size_t rga_src_size(const rga_src_s *s) {
	return s->size;
}

int rga_src_fd(const rga_src_s *s) {
	return s->fd;
}

bool rga_src_flush(rga_src_s *s) {
	(void)s;
	errno = EINVAL;
	return false;
}

bool rga_cvt_supported(uint32_t format) {
	return format == MS_FMT_UYVY || format == MS_FMT_YUYV;
}

rga_cvt_s *rga_cvt_open(char *err, size_t err_cap) {
	snprintf(err, err_cap, "built without RGA support (make HAVE_RGA=1)");
	return NULL;
}

void rga_cvt_close(rga_cvt_s *c) {
	free(c);
}

const char *rga_cvt_version(const rga_cvt_s *c) {
	(void)c;
	return "none";
}

double rga_cvt_job_ms(const rga_cvt_s *c) {
	(void)c;
	return 0.0;
}

bool rga_cvt_frame(rga_cvt_s *c, const ms_shared_s *meta, rga_src_s *src, int dst_fd,
	int y_stride, int v_stride, uint32_t dst_gen) {
	(void)meta; (void)src; (void)dst_fd; (void)y_stride; (void)v_stride; (void)dst_gen;
	snprintf(c->err, sizeof(c->err), "built without RGA support");
	return false;
}

const char *rga_cvt_error(const rga_cvt_s *c) {
	return c->err;
}

#endif
