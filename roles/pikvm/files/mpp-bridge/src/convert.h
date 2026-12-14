// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <stdint.h>
#include <stddef.h>

#include "memsink.h"

// Converts one packed frame (UYVY / YUYV as captured by the rkisp mainpath node, or the RGB24
// "no signal" frame of ustreamer) into an NV12 image with the given plane strides.
// The frame layout is taken from the memsink header (width, height, stride, format).
// Returns false for an unsupported format.
bool convert_to_nv12(const ms_shared_s *meta, const uint8_t *src, uint8_t *y, int y_stride, uint8_t *uv, int uv_stride);
