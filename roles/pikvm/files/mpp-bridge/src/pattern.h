// SPDX-License-Identifier: GPL-3.0-or-later
//
// Synthetic "KVM screen" test pattern rendered as NV12 (optionally packed to UYVY).

#pragma once

#include <stdint.h>
#include <stddef.h>

typedef enum {
	PATTERN_TERMINAL = 0, // scrolling text log only (typical serial console / BIOS log)
	PATTERN_DESKTOP,      // text log + UI panel + window with slowly moving gradient content
	PATTERN_VIDEO,        // the same window filled with temporal noise (worst case for the encoder)
} pattern_kind_e;

typedef struct pattern pattern_s;

pattern_s *pattern_init(int width, int height, pattern_kind_e kind, uint32_t seed);
void pattern_free(pattern_s *p);

int pattern_width(const pattern_s *p);
int pattern_height(const pattern_s *p);

// Renders frame n into NV12 planes. y_stride/uv_stride are in bytes; the planes may be larger than the image.
void pattern_render(pattern_s *p, int n, uint8_t *y, int y_stride, uint8_t *uv, int uv_stride);

// Packs an NV12 image into packed UYVY (the format of the rkisp mainpath node).
void pattern_pack_uyvy(const uint8_t *y, int y_stride, const uint8_t *uv, int uv_stride, int w, int h, uint8_t *uyvy, int uyvy_stride);
