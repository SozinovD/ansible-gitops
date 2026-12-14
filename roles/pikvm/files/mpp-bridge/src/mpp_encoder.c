// SPDX-License-Identifier: GPL-3.0-or-later

#include "mpp_encoder.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <rockchip/mpp_buffer.h>
#include <rockchip/mpp_frame.h>
#include <rockchip/mpp_packet.h>
#include <rockchip/mpp_meta.h>
#include <rockchip/rk_venc_cfg.h>
#include <rockchip/rk_venc_cmd.h>
#include <rockchip/rk_venc_rc.h>

#define ALIGN16(x) (((x) + 15) & ~15)
#define OUTPUT_TIMEOUT_MS 2000

double now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static int set_cfg(mpp_enc_s *e, const char *key, int value) {
	const MPP_RET ret = mpp_enc_cfg_set_s32(e->cfg, key, value);
	if (ret != MPP_OK) {
		fprintf(stderr, "mpp: can't set %s=%d: %d\n", key, value, ret);
		return -1;
	}
	return 0;
}

#define SET_CFG(key, value) do { if (set_cfg(e, key, (value)) < 0) { goto error; } } while (0)

int mpp_enc_open(mpp_enc_s *e, const mpp_enc_params_s *params) {
	memset(e, 0, sizeof(*e));
	e->p = *params;
	e->hor_stride = ALIGN16(params->width);
	e->ver_stride = ALIGN16(params->height);
	MPP_RET ret;

	if ((ret = mpp_create(&e->ctx, &e->mpi)) != MPP_OK) {
		fprintf(stderr, "mpp_create failed: %d\n", ret);
		goto error;
	}

	RK_S64 timeout = OUTPUT_TIMEOUT_MS;
	if ((ret = e->mpi->control(e->ctx, MPP_SET_OUTPUT_TIMEOUT, &timeout)) != MPP_OK) {
		fprintf(stderr, "mpp: can't set output timeout: %d\n", ret);
		goto error;
	}

	if ((ret = mpp_init(e->ctx, MPP_CTX_ENC, MPP_VIDEO_CodingAVC)) != MPP_OK) {
		fprintf(stderr, "mpp_init (H.264 encoder) failed: %d\n", ret);
		goto error;
	}

	if ((ret = mpp_enc_cfg_init(&e->cfg)) != MPP_OK) {
		fprintf(stderr, "mpp_enc_cfg_init failed: %d\n", ret);
		goto error;
	}
	if ((ret = e->mpi->control(e->ctx, MPP_ENC_GET_CFG, e->cfg)) != MPP_OK) {
		fprintf(stderr, "MPP_ENC_GET_CFG failed: %d\n", ret);
		goto error;
	}

	SET_CFG("codec:type", MPP_VIDEO_CodingAVC);
	SET_CFG("prep:width", params->width);
	SET_CFG("prep:height", params->height);
	SET_CFG("prep:hor_stride", e->hor_stride);
	SET_CFG("prep:ver_stride", e->ver_stride);
	SET_CFG("prep:format", MPP_FMT_YUV420SP);
	SET_CFG("prep:colorrange", MPP_FRAME_RANGE_MPEG);
	if (params->bt709) {
		SET_CFG("prep:colorspace", MPP_FRAME_SPC_BT709);
		SET_CFG("prep:colorprim", MPP_FRAME_PRI_BT709);
		SET_CFG("prep:colortrc", MPP_FRAME_TRC_BT709);
	}

	SET_CFG("rc:mode", params->rc_mode);
	SET_CFG("rc:bps_target", (int)params->bps);
	SET_CFG("rc:bps_max", (int)(params->bps * 17 / 16));
	SET_CFG("rc:bps_min", (int)(params->bps * 1 / 16));
	SET_CFG("rc:gop", (int)params->gop);
	SET_CFG("rc:fps_in_num", params->fps);
	SET_CFG("rc:fps_in_denom", 1);
	SET_CFG("rc:fps_out_num", params->fps);
	SET_CFG("rc:fps_out_denom", 1);
	// No re-encoding and no frame dropping: predictable per-frame latency
	SET_CFG("rc:max_reenc_times", 0);
	SET_CFG("rc:drop_mode", MPP_ENC_RC_DROP_FRM_DISABLED);
	SET_CFG("rc:super_mode", MPP_ENC_RC_SUPER_FRM_NONE);
	if (params->rc_mode == MPP_ENC_RC_MODE_FIXQP) {
		SET_CFG("rc:qp_init", params->qp);
		SET_CFG("rc:qp_max", params->qp);
		SET_CFG("rc:qp_min", params->qp);
		SET_CFG("rc:qp_max_i", params->qp);
		SET_CFG("rc:qp_min_i", params->qp);
		SET_CFG("rc:qp_ip", 0);
		SET_CFG("rc:fqp_min_i", params->qp);
		SET_CFG("rc:fqp_max_i", params->qp);
		SET_CFG("rc:fqp_min_p", params->qp);
		SET_CFG("rc:fqp_max_p", params->qp);
	} else {
		SET_CFG("rc:qp_init", -1);
		SET_CFG("rc:qp_max", params->qp_max);
		SET_CFG("rc:qp_min", params->qp_min);
		SET_CFG("rc:qp_max_i", params->qp_max);
		SET_CFG("rc:qp_min_i", params->qp_min);
		SET_CFG("rc:qp_ip", 2);
		SET_CFG("rc:fqp_min_i", params->qp_min);
		SET_CFG("rc:fqp_max_i", params->qp_max);
		SET_CFG("rc:fqp_min_p", params->qp_min);
		SET_CFG("rc:fqp_max_p", params->qp_max);
	}

	SET_CFG("h264:stream_type", 0); // Annex-B
	SET_CFG("h264:profile", params->profile);
	SET_CFG("h264:level", params->level);
	SET_CFG("h264:cabac_en", params->cabac ? 1 : 0);
	if (params->cabac) {
		SET_CFG("h264:cabac_idc", 0);
	}
	SET_CFG("base:low_delay", params->low_delay ? 1 : 0);

	if ((ret = e->mpi->control(e->ctx, MPP_ENC_SET_CFG, e->cfg)) != MPP_OK) {
		fprintf(stderr, "MPP_ENC_SET_CFG failed: %d\n", ret);
		goto error;
	}

	MppEncSeiMode sei = MPP_ENC_SEI_MODE_DISABLE;
	e->mpi->control(e->ctx, MPP_ENC_SET_SEI_CFG, &sei);

	// A client can join at any moment and starts from the next frame it sees,
	// so every IDR has to carry its parameter sets (like V4L2_CID_MPEG_VIDEO_REPEAT_SEQ_HEADER).
	MppEncHeaderMode header = MPP_ENC_HEADER_MODE_EACH_IDR;
	if ((ret = e->mpi->control(e->ctx, MPP_ENC_SET_HEADER_MODE, &header)) != MPP_OK) {
		fprintf(stderr, "MPP_ENC_SET_HEADER_MODE failed: %d\n", ret);
		goto error;
	}

	const size_t frame_size = (size_t)e->hor_stride * e->ver_stride * 3 / 2;
	if ((ret = mpp_buffer_group_get_internal(&e->grp, MPP_BUFFER_TYPE_DRM | MPP_BUFFER_FLAGS_CACHABLE)) != MPP_OK) {
		fprintf(stderr, "mpp_buffer_group_get_internal failed: %d\n", ret);
		goto error;
	}
	if ((ret = mpp_buffer_get(e->grp, &e->frm_buf, frame_size)) != MPP_OK) {
		fprintf(stderr, "mpp_buffer_get (frame) failed: %d\n", ret);
		goto error;
	}
	if ((ret = mpp_buffer_get(e->grp, &e->pkt_buf, frame_size)) != MPP_OK) {
		fprintf(stderr, "mpp_buffer_get (packet) failed: %d\n", ret);
		goto error;
	}

	if ((ret = mpp_frame_init(&e->frame)) != MPP_OK) {
		fprintf(stderr, "mpp_frame_init failed: %d\n", ret);
		goto error;
	}
	mpp_frame_set_width(e->frame, params->width);
	mpp_frame_set_height(e->frame, params->height);
	mpp_frame_set_hor_stride(e->frame, e->hor_stride);
	mpp_frame_set_ver_stride(e->frame, e->ver_stride);
	mpp_frame_set_fmt(e->frame, MPP_FMT_YUV420SP);
	mpp_frame_set_buffer(e->frame, e->frm_buf);

	e->idr_pending = true;
	return 0;

error:
	mpp_enc_close(e);
	return -1;
}

void mpp_enc_close(mpp_enc_s *e) {
	if (e->frame) {
		mpp_frame_deinit(&e->frame);
		e->frame = NULL;
	}
	if (e->pkt_buf) {
		mpp_buffer_put(e->pkt_buf);
		e->pkt_buf = NULL;
	}
	if (e->frm_buf) {
		mpp_buffer_put(e->frm_buf);
		e->frm_buf = NULL;
	}
	if (e->grp) {
		mpp_buffer_group_put(e->grp);
		e->grp = NULL;
	}
	if (e->cfg) {
		mpp_enc_cfg_deinit(e->cfg);
		e->cfg = NULL;
	}
	if (e->ctx) {
		mpp_destroy(e->ctx);
		e->ctx = NULL;
		e->mpi = NULL;
	}
}

void mpp_enc_begin_frame(mpp_enc_s *e) {
	mpp_buffer_sync_begin(e->frm_buf);
}

uint8_t *mpp_enc_y(const mpp_enc_s *e) {
	return (uint8_t *)mpp_buffer_get_ptr(e->frm_buf);
}

uint8_t *mpp_enc_uv(const mpp_enc_s *e) {
	return mpp_enc_y(e) + (size_t)e->hor_stride * e->ver_stride;
}

int mpp_enc_fd(const mpp_enc_s *e) {
	return mpp_buffer_get_fd(e->frm_buf);
}

void mpp_enc_request_idr(mpp_enc_s *e) {
	e->idr_pending = true;
}

// true when the Annex-B packet contains an IDR slice (nal_unit_type 5)
static bool has_idr(const uint8_t *data, size_t len) {
	size_t i = 0;
	int nal_types = 0;
	while (i + 3 < len && nal_types < 4) {
		if (data[i] == 0 && data[i + 1] == 0 && (data[i + 2] == 1 || (data[i + 2] == 0 && i + 3 < len && data[i + 3] == 1))) {
			const size_t h = i + (data[i + 2] == 1 ? 3 : 4);
			if (h < len) {
				const int type = data[h] & 0x1F;
				if (type == 5) {
					return true;
				}
				if (type != 7 && type != 8 && type != 6) {
					return false; // first slice is not an IDR
				}
				nal_types++;
			}
			i = h + 1;
		} else {
			i++;
		}
	}
	return false;
}

int mpp_enc_encode(mpp_enc_s *e, const uint8_t **out, size_t *out_len, bool *key, mpp_enc_timing_s *t) {
	const double t0 = now_ms();
	mpp_buffer_sync_end(e->frm_buf);
	const double t_sync = now_ms();

	if (e->idr_pending) {
		e->mpi->control(e->ctx, MPP_ENC_SET_IDR_FRAME, NULL);
		e->idr_pending = false;
	}

	mpp_frame_set_pts(e->frame, (RK_S64)e->frame_index * 1000000 / (e->p.fps ? e->p.fps : 1));

	MppMeta meta = mpp_frame_get_meta(e->frame);
	MppPacket packet = NULL;
	if (mpp_packet_init_with_buffer(&packet, e->pkt_buf) != MPP_OK) {
		fprintf(stderr, "mpp_packet_init_with_buffer failed\n");
		return -1;
	}
	mpp_packet_set_length(packet, 0);
	mpp_meta_set_packet(meta, KEY_OUTPUT_PACKET, packet);

	MPP_RET ret = e->mpi->encode_put_frame(e->ctx, e->frame);
	const double t_put = now_ms();
	if (ret != MPP_OK) {
		fprintf(stderr, "encode_put_frame failed: %d\n", ret);
		mpp_packet_deinit(&packet);
		return -1;
	}

	while (true) {
		packet = NULL;
		ret = e->mpi->encode_get_packet(e->ctx, &packet);
		if (ret == MPP_OK && packet != NULL) {
			break;
		}
		if (now_ms() - t0 > OUTPUT_TIMEOUT_MS + 500.0) {
			fprintf(stderr, "encode_get_packet: no packet (ret=%d)\n", ret);
			return -1;
		}
		usleep(200);
	}
	const double t_get = now_ms();

	*out = (const uint8_t *)mpp_packet_get_pos(packet);
	*out_len = mpp_packet_get_length(packet);
	*key = has_idr(*out, *out_len);
	mpp_packet_deinit(&packet);
	e->frame_index++;

	t->sync_ms = t_sync - t0;
	t->put_ms = t_put - t_sync;
	t->get_ms = t_get - t_put;
	t->total_ms = t_get - t0;
	return 0;
}
