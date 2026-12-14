// SPDX-License-Identifier: GPL-3.0-or-later

#include "convert.h"

#include <string.h>

#if defined(__aarch64__) || defined(__ARM_NEON)
#define CONVERT_NEON 1
#include <arm_neon.h>
#else
#define CONVERT_NEON 0
#endif

static void yuv422_to_nv12(
	const uint8_t *src, int src_stride, uint8_t *y, int y_stride, uint8_t *uv, int uv_stride,
	int w, int h, bool y_first) {

	const int y_off = y_first ? 0 : 1;
	const int u_off = y_first ? 1 : 0;
#if CONVERT_NEON
	// vld2q_u8 splits the packed stream into even and odd bytes: one half is luma,
	// the other half is the U/V sequence already in NV12 order.
	for (int r = 0; r + 1 < h; r += 2) {
		const uint8_t *s0 = src + (size_t)r * src_stride;
		const uint8_t *s1 = s0 + src_stride;
		uint8_t *y0 = y + (size_t)r * y_stride;
		uint8_t *y1 = y0 + y_stride;
		uint8_t *d = uv + (size_t)(r >> 1) * uv_stride;
		int c = 0;
		for (; c + 16 <= w; c += 16) {
			uint8x16x2_t a0 = vld2q_u8(s0 + 2 * c);
			uint8x16x2_t a1 = vld2q_u8(s1 + 2 * c);
			if (y_first) { // Y0 U0 Y1 V0
				vst1q_u8(y0 + c, a0.val[0]);
				vst1q_u8(y1 + c, a1.val[0]);
				vst1q_u8(d + c, vrhaddq_u8(a0.val[1], a1.val[1]));
			} else { // U0 Y0 V0 Y1
				vst1q_u8(y0 + c, a0.val[1]);
				vst1q_u8(y1 + c, a1.val[1]);
				vst1q_u8(d + c, vrhaddq_u8(a0.val[0], a1.val[0]));
			}
		}
		for (; c + 1 < w; c += 2) {
			const uint8_t *p0 = s0 + 2 * c;
			const uint8_t *p1 = s1 + 2 * c;
			y0[c] = p0[y_off];
			y0[c + 1] = p0[y_off + 2];
			y1[c] = p1[y_off];
			y1[c + 1] = p1[y_off + 2];
			d[c] = (uint8_t)((p0[u_off] + p1[u_off] + 1) >> 1);
			d[c + 1] = (uint8_t)((p0[u_off + 2] + p1[u_off + 2] + 1) >> 1);
		}
	}
#else
	for (int r = 0; r + 1 < h; r += 2) {
		const uint8_t *s0 = src + (size_t)r * src_stride;
		const uint8_t *s1 = s0 + src_stride;
		uint8_t *y0 = y + (size_t)r * y_stride;
		uint8_t *y1 = y0 + y_stride;
		uint8_t *d = uv + (size_t)(r >> 1) * uv_stride;
		for (int c = 0; c + 1 < w; c += 2) {
			const uint8_t *p0 = s0 + 2 * c;
			const uint8_t *p1 = s1 + 2 * c;
			y0[c] = p0[y_off];
			y0[c + 1] = p0[y_off + 2];
			y1[c] = p1[y_off];
			y1[c + 1] = p1[y_off + 2];
			d[c] = (uint8_t)((p0[u_off] + p1[u_off] + 1) >> 1);
			d[c + 1] = (uint8_t)((p0[u_off + 2] + p1[u_off + 2] + 1) >> 1);
		}
	}
#endif
	if (h & 1) { // odd height: duplicate the last chroma row
		const int r = h - 1;
		const uint8_t *s0 = src + (size_t)r * src_stride;
		uint8_t *y0 = y + (size_t)r * y_stride;
		uint8_t *d = uv + (size_t)(r >> 1) * uv_stride;
		for (int c = 0; c + 1 < w; c += 2) {
			const uint8_t *p0 = s0 + 2 * c;
			y0[c] = p0[y_off];
			y0[c + 1] = p0[y_off + 2];
			d[c] = p0[u_off];
			d[c + 1] = p0[u_off + 2];
		}
	}
}

static void rgb24_to_nv12(const uint8_t *src, int src_stride, uint8_t *y, int y_stride, uint8_t *uv, int uv_stride, int w, int h) {
	// V4L2_PIX_FMT_RGB24 is stored as B,G,R in memory; the blank frame of ustreamer is grey,
	// so the order only matters for a coloured frame.
	for (int r = 0; r < h; r++) {
		const uint8_t *s = src + (size_t)r * src_stride;
		uint8_t *yr = y + (size_t)r * y_stride;
		uint8_t *uvr = uv + (size_t)(r >> 1) * uv_stride;
		for (int c = 0; c < w; c++) {
			const int b = s[3 * c], g = s[3 * c + 1], rr = s[3 * c + 2];
			const int luma = 16 + (65 * rr + 129 * g + 25 * b) / 256;
			yr[c] = (uint8_t)((luma < 16) ? 16 : (luma > 235 ? 235 : luma));
			if ((r & 1) == 0 && (c & 1) == 0) {
				int u = 128 + (-38 * rr - 74 * g + 112 * b) / 256;
				int v = 128 + (112 * rr - 94 * g - 18 * b) / 256;
				u = (u < 16) ? 16 : (u > 240 ? 240 : u);
				v = (v < 16) ? 16 : (v > 240 ? 240 : v);
				uvr[c] = (uint8_t)u;
				uvr[c + 1] = (uint8_t)v;
			}
		}
	}
}

bool convert_to_nv12(const ms_shared_s *meta, const uint8_t *src, uint8_t *y, int y_stride, uint8_t *uv, int uv_stride) {
	const int w = (int)meta->width;
	const int h = (int)meta->height;
	const int src_stride = meta->stride ? (int)meta->stride : (
		(meta->format == MS_FMT_RGB24) ? 3 * w : 2 * w
	);
	switch (meta->format) {
		case MS_FMT_UYVY:
			yuv422_to_nv12(src, src_stride, y, y_stride, uv, uv_stride, w, h, false);
			break;
		case MS_FMT_YUYV:
			yuv422_to_nv12(src, src_stride, y, y_stride, uv, uv_stride, w, h, true);
			break;
		case MS_FMT_RGB24:
			rgb24_to_nv12(src, src_stride, y, y_stride, uv, uv_stride, w, h);
			break;
		default:
			return false;
	}
	return true;
}
