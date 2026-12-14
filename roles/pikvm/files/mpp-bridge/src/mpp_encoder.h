// SPDX-License-Identifier: GPL-3.0-or-later
//
// Minimal Rockchip MPP H.264 encoder (Annex-B, SPS/PPS on every IDR).

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <rockchip/rk_mpi.h>

typedef struct {
	int width;
	int height;
	int fps;
	uint32_t bps;      // bits per second
	uint32_t gop;      // frames between IDR frames
	int profile;       // 66 baseline, 77 main, 100 high
	int level;         // level_idc * 10 / 10, e.g. 40
	int rc_mode;       // 0 VBR, 1 CBR, 2 FIXQP
	int qp;            // FIXQP only
	int qp_min;        // rate controlled modes
	int qp_max;
	bool cabac;
	bool low_delay;
	bool bt709;        // signal BT.709 limited range in the VUI
} mpp_enc_params_s;

typedef struct {
	mpp_enc_params_s p;
	int hor_stride;
	int ver_stride;

	MppCtx ctx;
	MppApi *mpi;
	MppEncCfg cfg;
	MppBufferGroup grp;
	MppBuffer frm_buf;
	MppBuffer pkt_buf;
	MppFrame frame;
	MppPacket packet;
	bool idr_pending;
	uint32_t frame_index;
} mpp_enc_s;

int mpp_enc_open(mpp_enc_s *e, const mpp_enc_params_s *params);
void mpp_enc_close(mpp_enc_s *e);

// NV12 destination of the next input frame (call before writing into the planes)
void mpp_enc_begin_frame(mpp_enc_s *e);
uint8_t *mpp_enc_y(const mpp_enc_s *e);
uint8_t *mpp_enc_uv(const mpp_enc_s *e);

// dma-buf fd of the input frame (the 2D engine writes it through this fd)
int mpp_enc_fd(const mpp_enc_s *e);

// Ask for an IDR on the next encode()
void mpp_enc_request_idr(mpp_enc_s *e);

typedef struct {
	double sync_ms;  // cache flush of the input frame (mpp_buffer_sync_end)
	double put_ms;   // encode_put_frame
	double get_ms;   // encode_get_packet
	double total_ms;
} mpp_enc_timing_s;

// Encodes the frame written via mpp_enc_y()/mpp_enc_uv(). The output stays valid until
// the next call. Returns 0 on success.
int mpp_enc_encode(mpp_enc_s *e, const uint8_t **out, size_t *out_len, bool *key, mpp_enc_timing_s *t);
