// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "memsink.h"

// Converts one packed YUV 4:2:2 frame to NV12 on the Rockchip 2D engine (RGA) instead of the CPU
// (convert.c). Built without RGA support (HAVE_RGA=0) every call reports a failure, so the caller
// always keeps the software path.

typedef struct rga_src rga_src_s;
typedef struct rga_cvt rga_cvt_s;

// A cacheable dma-heap buffer (the system heap the encoder input comes from), mmap'ed at *va.
bool rga_heap_alloc(size_t size, int *fd, uint8_t **va, char *err, size_t err_cap);

// The frame source: a dma-heap buffer the caller fills (the memsink copy) and the engine reads
// through its fd. The RGA driver of the vendor kernel maps user memory only when its pages are
// physically contiguous (strict IOMMU domains map every page on its own), so malloc'ed memory is
// not a valid engine source. When the dma-heap is not usable the buffer is plain memory (fd -1)
// and the software path is the only one; the caller copies into it the same way in both cases.
rga_src_s *rga_src_alloc(size_t size, char *err, size_t err_cap);
void rga_src_free(rga_src_s *s);
uint8_t *rga_src_data(const rga_src_s *s);
size_t rga_src_size(const rga_src_s *s);
int rga_src_fd(const rga_src_s *s);

// true for the frame formats the engine converts (UYVY and YUYV)
bool rga_cvt_supported(uint32_t format);

// Opens the RGA device through librga. NULL when it is not usable, err gets the reason.
rga_cvt_s *rga_cvt_open(char *err, size_t err_cap);
void rga_cvt_close(rga_cvt_s *c);
const char *rga_cvt_version(const rga_cvt_s *c);

// Makes the bytes the CPU wrote into the frame source visible to the engine (cache clean).
// false with errno set when the kernel refused.
bool rga_src_flush(rga_src_s *s);

// Converts the frame like convert_to_nv12(), with the NV12 destination (plane stride y_stride,
// vertical stride v_stride) in the dma-buf dst_fd (the encoder input). Flushes src; the buffers stay imported into the driver while geometry,
// format, addresses and dst_gen (a number the caller changes whenever the destination buffer may
// be another one, e.g. a reopened encoder) stay the same. Returns false when the engine could not
// do the job, see rga_cvt_error().
bool rga_cvt_frame(rga_cvt_s *c, const ms_shared_s *meta, rga_src_s *src, int dst_fd,
	int y_stride, int v_stride, uint32_t dst_gen);
const char *rga_cvt_error(const rga_cvt_s *c);

// Wall time of the engine call of the last frame (a synchronous improcess waits for the job)
double rga_cvt_job_ms(const rga_cvt_s *c);
