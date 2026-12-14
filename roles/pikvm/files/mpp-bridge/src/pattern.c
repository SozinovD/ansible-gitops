// SPDX-License-Identifier: GPL-3.0-or-later

#include "pattern.h"

#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLYPH_W 5
#define GLYPH_H 8
#define CELL_W 7
#define CELL_H 12

#define PACK_H 16

struct pattern {
	int w, h;
	int hs, vs;
	pattern_kind_e kind;

	uint8_t *chrome; // static background, NV12, hs x vs
	uint8_t *strip;  // scrolling log, NV12, hs x strip_h
	int strip_h;
	uint8_t *tex[4]; // "video" window textures, NV12, tex_w x tex_h
	int tex_w, tex_h;

	int log_x, log_y, log_w, log_h;
	int vid_x, vid_y, vid_w, vid_h;
};

// ===== random =====

static uint32_t rng_state;

static void rng_seed(uint32_t seed) {
	rng_state = seed ? seed : 0xA5A5A5A5u;
}

static uint32_t rng_next(void) {
	uint32_t x = rng_state;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	rng_state = x;
	return x;
}

static int rng_range(int lo, int hi) {
	return lo + (int)(rng_next() % (uint32_t)(hi - lo + 1));
}

static uint32_t mix32(uint32_t x) {
	x ^= x >> 16;
	x *= 0x7feb352dU;
	x ^= x >> 15;
	x *= 0x846ca68bU;
	x ^= x >> 16;
	return x;
}

// ===== drawing (Y plane) =====

static void fill_rect(uint8_t *y, int stride, int x0, int y0, int w, int h, uint8_t lum) {
	for (int r = 0; r < h; r++) {
		memset(y + (size_t)(y0 + r) * stride + x0, lum, w);
	}
}

static void fill_rect_uv(uint8_t *uv, int stride, int x0, int y0, int w, int h, uint8_t u, uint8_t v) {
	// x0/y0/w/h are luma coordinates
	for (int r = 0; r < (h + 1) / 2; r++) {
		uint8_t *row = uv + (size_t)((y0 >> 1) + r) * stride + (x0 & ~1);
		for (int c = 0; c < (w + 1) / 2; c++) {
			row[2 * c] = u;
			row[2 * c + 1] = v;
		}
	}
}

static void draw_glyph(uint8_t *y, int stride, int x0, int y0, int ch, uint8_t lum) {
	if (ch == ' ') {
		return;
	}
	uint32_t h = mix32((uint32_t)ch * 0x9E3779B1u + 0x12345u);
	for (int r = 0; r < GLYPH_H; r++) {
		uint8_t *row = y + (size_t)(y0 + r) * stride + x0;
		for (int c = 0; c < GLYPH_W; c++) {
			h = mix32(h + 0x9E3779B9u);
			const int edge = (c == 0 || c == GLYPH_W - 1 || r == 0 || r == GLYPH_H / 2 || r == GLYPH_H - 1);
			const int on = ((h % 100) < (edge ? 55 : 18));
			if (on) {
				row[c] = lum;
			}
		}
	}
}

static void draw_text(uint8_t *y, int stride, int x0, int y0, const char *text, uint8_t lum) {
	for (int i = 0; text[i]; i++) {
		draw_glyph(y, stride, x0 + i * CELL_W, y0, text[i], lum);
	}
}

static void copy_nv12_rect(
	const uint8_t *sy, int sy_stride, const uint8_t *suv, int suv_stride, int sx, int sy0,
	uint8_t *dy, int dy_stride, uint8_t *duv, int duv_stride, int dx, int dy0, int w, int h) {

	for (int r = 0; r < h; r++) {
		memcpy(dy + (size_t)(dy0 + r) * dy_stride + dx, sy + (size_t)(sy0 + r) * sy_stride + sx, w);
	}
	for (int r = 0; r < (h + 1) / 2; r++) {
		memcpy(
			duv + (size_t)((dy0 >> 1) + r) * duv_stride + (dx & ~1),
			suv + (size_t)((sy0 >> 1) + r) * suv_stride + (sx & ~1),
			(w + 1) & ~1
		);
	}
}

// ===== content =====

static void make_log_line(pattern_s *p, int row, char *buf, int cap, uint8_t *lum, uint8_t *u, uint8_t *v) {
	int pos = 0;
	const int indent = (rng_next() % 4 == 0) ? 4 : (rng_next() % 3 == 0 ? 2 : 0);
	for (int i = 0; i < indent; i++) {
		buf[pos++] = ' ';
	}
	if (rng_next() % 5 < 3) { // "[ 123.456 ] " style prefix
		pos += snprintf(buf + pos, cap - pos, "[%4u.%03u] ", rng_range(0, 9999), rng_range(0, 999));
	}
	const int words = rng_range(2, 10);
	for (int wI = 0; wI < words && pos < cap - 16; wI++) {
		const int len = rng_range(1, 12);
		for (int i = 0; i < len && pos < cap - 2; i++) {
			buf[pos++] = (char)rng_range('!', '~');
		}
		buf[pos++] = ' ';
	}
	buf[(pos < cap) ? pos : cap - 1] = '\0';
	(void)p;
	(void)row;

	const uint32_t c = rng_next() % 100;
	if (c < 78) {
		*lum = 205; *u = 128; *v = 128; // light grey
	} else if (c < 88) {
		*lum = 170; *u = 63; *v = 45;  // green
	} else if (c < 94) {
		*lum = 175; *u = 95; *v = 226; // red
	} else if (c < 98) {
		*lum = 200; *u = 40; *v = 150; // yellow
	} else {
		*lum = 235; *u = 128; *v = 128; // white
	}
}

static void build_strip(pattern_s *p) {
	const int rows = p->log_w / CELL_W;
	char *buf = malloc(rows + 8);
	for (int y = 0; y + CELL_H <= p->strip_h; y += CELL_H) {
		uint8_t lum, u, v;
		make_log_line(p, y, buf, rows + 8, &lum, &u, &v);
		draw_text(p->strip, p->hs, p->log_x + 8, y + 2, buf, lum);
		fill_rect_uv(p->strip + (size_t)p->hs * p->strip_h, p->hs, p->log_x, y, p->log_w, CELL_H, u, v);
	}
	free(buf);
}

static void build_chrome(pattern_s *p) {
	const int w = p->w, h = p->h;
	uint8_t *y = p->chrome;
	uint8_t *uv = p->chrome + (size_t)p->hs * p->vs;

	fill_rect(y, p->hs, 0, 0, w, h, 36);
	fill_rect_uv(uv, p->hs, 0, 0, w, h, 124, 130);

	// top status bar
	fill_rect(y, p->hs, 0, 0, w, (int)(h * 0.03), 52);
	draw_text(y, p->hs, 10, 3, "KVM TEST PATTERN  HOST-01: TTY1", 180);
	// bottom bar
	fill_rect(y, p->hs, 0, (int)(h * 0.975), w, h - (int)(h * 0.975), 52);
	draw_text(y, p->hs, 10, (int)(h * 0.975) + 2, "F1 HELP  F2 SAVE  F3 EXIT  [RUNNING]", 180);

	// log window frame
	fill_rect(y, p->hs, p->log_x, p->log_y, p->log_w, p->log_h, 90);
	fill_rect(y, p->hs, p->log_x + 2, p->log_y + 2, p->log_w - 4, p->log_h - 4, 16);
	fill_rect_uv(uv, p->hs, p->log_x, p->log_y, p->log_w, p->log_h, 128, 128);

	if (p->kind == PATTERN_TERMINAL) {
		return;
	}

	// settings panel
	const int px = p->vid_x, pw = p->vid_w;
	const int py = (int)(h * 0.05), ph = (int)(h * 0.49);
	fill_rect(y, p->hs, px, py, pw, ph, 205);
	fill_rect_uv(uv, p->hs, px, py, pw, ph, 124, 132);
	fill_rect(y, p->hs, px, py, pw, (int)(h * 0.035), 64);
	fill_rect_uv(uv, p->hs, px, py, pw, (int)(h * 0.035), 210, 118);
	draw_text(y, p->hs, px + 8, py + 4, "SETTINGS", 235);

	const int rows = 8;
	const int row_h = (ph - (int)(h * 0.035) - 8) / rows;
	for (int i = 0; i < rows; i++) {
		const int ry = py + (int)(h * 0.035) + 6 + i * row_h;
		draw_text(y, p->hs, px + 10, ry + 2, (i % 2) ? "OPTION VALUE ENABLED" : "PARAMETER NAME", 30);
		// toggle
		const int tx = px + pw - 70, ty = ry + 2;
		const int on = (i % 3 != 1);
		fill_rect(y, p->hs, tx, ty, 56, 16, on ? 150 : 120);
		fill_rect_uv(uv, p->hs, tx, ty, 56, 16, on ? 70 : 128, on ? 50 : 128);
		fill_rect(y, p->hs, on ? tx + 38 : tx + 2, ty + 2, 16, 12, 235);
		if (i < rows - 1) {
			fill_rect(y, p->hs, px + 6, ry + row_h - 2, pw - 12, 1, 170);
		}
	}

	// video window frame
	fill_rect(y, p->hs, p->vid_x, p->vid_y, p->vid_w, p->vid_h, 90);
	fill_rect(y, p->hs, p->vid_x + 2, p->vid_y + 2, p->vid_w - 4, p->vid_h - 4, 24);
	fill_rect_uv(uv, p->hs, p->vid_x, p->vid_y, p->vid_w, p->vid_h, 128, 128);
}

static void build_texture(pattern_s *p, int variant) {
	const int tw = p->tex_w, th = p->tex_h;
	uint8_t *y = p->tex[variant];
	uint8_t *uv = y + (size_t)tw * th;

	rng_seed(0xC0FFEEu + variant * 7919u);
	for (int r = 0; r < th; r++) {
		for (int c = 0; c < tw; c++) {
			double v = 128.0
				+ 55.0 * sin(c * 0.011) * cos(r * 0.013)
				+ 35.0 * sin((c + r) * 0.0042)
				+ 20.0 * sin(r * 0.05);
			if (p->kind == PATTERN_VIDEO) {
				v += (double)((int)(rng_next() & 0x7F) - 64) * 0.9;
			}
			if (v < 16) v = 16;
			if (v > 235) v = 235;
			y[(size_t)r * tw + c] = (uint8_t)v;
		}
	}
	for (int r = 0; r < th / 2; r++) {
		for (int c = 0; c < tw / 2; c++) {
			double u = 128.0 + 70.0 * sin(c * 0.009 + 1.0) + 30.0 * sin(r * 0.02);
			double vv = 128.0 + 70.0 * cos(r * 0.011) + 30.0 * cos(c * 0.017);
			if (p->kind == PATTERN_VIDEO) {
				u += (double)((int)(rng_next() & 0x3F) - 32);
				vv += (double)((int)(rng_next() & 0x3F) - 32);
			}
			if (u < 16) u = 16;
			if (u > 240) u = 240;
			if (vv < 16) vv = 16;
			if (vv > 240) vv = 240;
			uv[(size_t)r * tw + 2 * c] = (uint8_t)u;
			uv[(size_t)r * tw + 2 * c + 1] = (uint8_t)vv;
		}
	}
	// sharp shapes
	const int cx[3] = {tw / 4, tw / 2, 3 * tw / 4};
	const int cy[3] = {th / 3, 2 * th / 3, th / 2};
	const int rad[3] = {th / 7, th / 9, th / 12};
	for (int k = 0; k < 3; k++) {
		for (int r = cy[k] - rad[k]; r <= cy[k] + rad[k] && r < th; r++) {
			if (r < 0) continue;
			for (int c = cx[k] - rad[k]; c <= cx[k] + rad[k] && c < tw; c++) {
				if (c < 0) continue;
				const int dx = c - cx[k], dy = r - cy[k];
				const int d2 = dx * dx + dy * dy;
				if (d2 <= rad[k] * rad[k]) {
					const int edge = (d2 > (rad[k] - 3) * (rad[k] - 3));
					y[(size_t)r * tw + c] = edge ? 235 : (k == 1 ? 60 : 180);
				}
			}
		}
	}
}

// ===== public =====

pattern_s *pattern_init(int width, int height, pattern_kind_e kind, uint32_t seed) {
	pattern_s *p = calloc(1, sizeof(*p));
	p->w = width;
	p->h = height;
	p->hs = (width + PACK_H - 1) / PACK_H * PACK_H;
	p->vs = (height + PACK_H - 1) / PACK_H * PACK_H;
	p->kind = kind;

	p->log_x = (int)(width * 0.02);
	p->log_y = (int)(height * 0.05);
	p->log_w = (kind == PATTERN_TERMINAL) ? (int)(width * 0.96) : (int)(width * 0.60);
	p->log_h = (int)(height * 0.92);

	p->vid_w = (int)(width * 0.34);
	p->vid_x = (int)(width * 0.64);
	p->vid_h = (int)(height * 0.40);
	p->vid_y = (int)(height * 0.57);

	rng_seed(seed ? seed : 20261214u);

	p->chrome = malloc((size_t)p->hs * p->vs * 3 / 2);
	// the log is a wrap-around strip: 4 screens, the last one starts like the first
	p->strip_h = (int)(4.0 * height / CELL_H + 0.5) * CELL_H;
	p->strip = malloc((size_t)p->hs * p->strip_h * 3 / 2);
	memset(p->strip, 16, (size_t)p->hs * p->strip_h);
	memset(p->strip + (size_t)p->hs * p->strip_h, 128, (size_t)p->hs * p->strip_h / 2);

	p->tex_w = 2 * p->vid_w;
	p->tex_h = 2 * p->vid_h;
	for (int i = 0; i < 4; i++) {
		p->tex[i] = malloc((size_t)p->tex_w * p->tex_h * 3 / 2);
	}

	build_chrome(p);
	build_strip(p);
	for (int i = 0; i < 4; i++) {
		build_texture(p, i);
	}
	return p;
}

void pattern_free(pattern_s *p) {
	if (!p) {
		return;
	}
	free(p->chrome);
	free(p->strip);
	for (int i = 0; i < 4; i++) {
		free(p->tex[i]);
	}
	free(p);
}

int pattern_width(const pattern_s *p) {
	return p->w;
}

int pattern_height(const pattern_s *p) {
	return p->h;
}

static int scroll_offset(int n) {
	// Speed changes every 60 frames: fast bursts, pauses, steady scrolling
	static const int speeds[] = {2, 0, 6, 1, 10, 3, 0, 14, 4, 1};
	const int period = 60;
	int per_cycle = 0;
	for (int i = 0; i < 10; i++) {
		per_cycle += speeds[i] * period;
	}
	int offset = (n / (period * 10)) * per_cycle;
	const int rem = n % (period * 10);
	for (int i = 0; i < 10 && rem > i * period; i++) {
		const int seg = (rem - i * period < period) ? rem - i * period : period;
		offset += speeds[i] * seg;
	}
	return offset;
}

void pattern_render(pattern_s *p, int n, uint8_t *y, int y_stride, uint8_t *uv, int uv_stride) {
	// static background
	for (int r = 0; r < p->h; r++) {
		memcpy(y + (size_t)r * y_stride, p->chrome + (size_t)r * p->hs, p->w);
	}
	for (int r = 0; r < (p->h + 1) / 2; r++) {
		memcpy(uv + (size_t)r * uv_stride, p->chrome + (size_t)p->hs * p->vs + (size_t)r * p->hs, p->w);
	}

	// scrolling log
	const int inner_x = p->log_x + 2, inner_y = p->log_y + 2;
	const int inner_w = p->log_w - 4, inner_h = p->log_h - 4;
	const int scroll = scroll_offset(n) % p->strip_h;
	const int first = (p->strip_h - scroll < inner_h) ? (p->strip_h - scroll) : inner_h;
	copy_nv12_rect(
		p->strip, p->hs, p->strip + (size_t)p->hs * p->strip_h, p->hs, inner_x, scroll,
		y, y_stride, uv, uv_stride, inner_x, inner_y, inner_w, first
	);
	if (first < inner_h) {
		copy_nv12_rect(
			p->strip, p->hs, p->strip + (size_t)p->hs * p->strip_h, p->hs, inner_x, 0,
			y, y_stride, uv, uv_stride, inner_x, inner_y + first, inner_w, inner_h - first
		);
	}

	// frame counter (changes every frame)
	char buf[32];
	snprintf(buf, sizeof(buf), "FRAME %08d", n);
	draw_text(y, y_stride, p->w - (int)(strlen(buf) * CELL_W) - 10, 3, buf, 235);

	// blinking cursor at the bottom of the log
	if ((n / 15) % 2 == 0) {
		fill_rect(y, y_stride, inner_x + 6, inner_y + inner_h - CELL_H - 2, CELL_W - 1, GLYPH_H + 1, 220);
	}

	if (p->kind == PATTERN_TERMINAL) {
		return;
	}

	// moving content in the video window
	const int vw = p->vid_w - 4, vh = p->vid_h - 4;
	const int variant = (p->kind == PATTERN_VIDEO) ? (n % 4) : 0;
	const int mx = p->tex_w - vw, my = p->tex_h - vh;
	const int tx = mx / 2 + (int)(mx * 0.45 * sin(2.0 * M_PI * n / 240.0));
	const int ty = my / 2 + (int)(my * 0.45 * sin(2.0 * M_PI * n / 173.0 + 1.0));
	uint8_t *ty_plane = p->tex[variant];
	uint8_t *tuv_plane = ty_plane + (size_t)p->tex_w * p->tex_h;
	copy_nv12_rect(
		ty_plane, p->tex_w, tuv_plane, p->tex_w, tx, ty,
		y, y_stride, uv, uv_stride, p->vid_x + 2, p->vid_y + 2, vw, vh
	);
}

void pattern_pack_uyvy(const uint8_t *y, int y_stride, const uint8_t *uv, int uv_stride, int w, int h, uint8_t *uyvy, int uyvy_stride) {
	for (int r = 0; r < h; r++) {
		const uint8_t *yr = y + (size_t)r * y_stride;
		const uint8_t *uvr = uv + (size_t)(r >> 1) * uv_stride;
		uint8_t *dst = uyvy + (size_t)r * uyvy_stride;
		for (int c = 0; c < w; c += 2) {
			dst[4 * (c / 2) + 0] = uvr[c];
			dst[4 * (c / 2) + 1] = yr[c];
			dst[4 * (c / 2) + 2] = uvr[c + 1];
			dst[4 * (c / 2) + 3] = yr[c + 1];
		}
	}
}
