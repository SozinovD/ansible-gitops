// SPDX-License-Identifier: GPL-3.0-or-later
//
// pikvm-mpp-bridge: feeds the hardware H.264 encoder (Rockchip MPP) of a Radxa Zero 3
// from the uStreamer raw memsink and publishes the bitstream in the uStreamer H.264 memsink
// that kvmd-media / the Janus plugin read.
//
// Modes:
//   enc     encode frames from the built-in test pattern, a file or stdin (benchmark)
//   gen     write raw test pattern frames to a file/stdout (reference for PSNR, x264 input)
//   pub     lab only: publish test pattern frames as a raw memsink server
//   bridge  raw memsink -> MPP H.264 -> h264 memsink

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "convert.h"
#include "convert_rga.h"
#include "memsink.h"
#include "mpp_encoder.h"
#include "pattern.h"

static volatile sig_atomic_t g_stop = 0;
static FILE *g_report; // stdout, or stderr when stdout carries the raw stream (`--output -`)

static void on_signal(int sig) {
	(void)sig;
	g_stop = 1;
}

static double cpu_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static double wall_s(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int cmp_double(const void *a, const void *b) {
	const double x = *(const double *)a, y = *(const double *)b;
	return (x > y) - (x < y);
}

typedef struct {
	double wall0;
	double cpu0;
	struct rusage ru0;

	long frames;
	long keyframes;
	long long bytes;
	long long idr_bytes;
	long max_frame_bytes;
	long long idr_count;

	double *lat;
	size_t lat_n, lat_cap;

	double cpu_gen, cpu_begin, cpu_conv, cpu_enc, cpu_write;
	double lat_sum, sync_ms, put_ms, get_ms;
	double active_s; // bridge: time with H.264 clients
	long overruns;
	long errors;
	long sw_frames;   // converted on the CPU
	long rga_errors; // failed jobs of the 2D engine
} stats_s;

static void stats_init(stats_s *s) {
	memset(s, 0, sizeof(*s));
	s->wall0 = wall_s();
	s->cpu0 = cpu_ms();
	getrusage(RUSAGE_SELF, &s->ru0);
}

static void stats_add_lat(stats_s *s, const mpp_enc_timing_s *t) {
	const double ms = t->total_ms;
	s->lat_sum += ms;
	s->sync_ms += t->sync_ms;
	s->put_ms += t->put_ms;
	s->get_ms += t->get_ms;
	if (s->lat_n == s->lat_cap) {
		s->lat_cap = s->lat_cap ? s->lat_cap * 2 : 4096;
		s->lat = realloc(s->lat, s->lat_cap * sizeof(double));
	}
	s->lat[s->lat_n++] = ms;
}

static double pct_of(const double *v, size_t n, double p) {
	if (n == 0) {
		return 0;
	}
	size_t i = (size_t)(p * (double)(n - 1));
	return v[i];
}

static void stats_report(stats_s *s, const char *header, bool final) {
	const double wall = wall_s() - s->wall0;
	const double cpu = cpu_ms() - s->cpu0;
	struct rusage ru;
	getrusage(RUSAGE_SELF, &ru);
	const double user = (double)(ru.ru_utime.tv_sec - s->ru0.ru_utime.tv_sec) * 1000.0
		+ (double)(ru.ru_utime.tv_usec - s->ru0.ru_utime.tv_usec) / 1000.0;
	const double sys = (double)(ru.ru_stime.tv_sec - s->ru0.ru_stime.tv_sec) * 1000.0
		+ (double)(ru.ru_stime.tv_usec - s->ru0.ru_stime.tv_usec) / 1000.0;

	if (s->lat_n > 1) {
		qsort(s->lat, s->lat_n, sizeof(double), cmp_double);
	}

	fprintf(g_report, "%s %s\n", final ? "=== mpp-bridge summary ===" : "--- mpp-bridge progress ---", header ? header : "");
		fprintf(g_report, "frames=%ld keyframes=%ld wall_s=%.2f fps=%.2f errors=%ld overruns=%ld sw_frames=%ld rga_errors=%ld\n",
		s->frames, s->keyframes, wall, (wall > 0) ? s->frames / wall : 0, s->errors, s->overruns, s->sw_frames, s->rga_errors);
	fprintf(g_report, "cpu_total_pct=%.1f cpu_user_pct=%.1f cpu_sys_pct=%.1f%s%.1f\n",
		(wall > 0) ? cpu / (wall * 10.0) : 0, (wall > 0) ? user / (wall * 10.0) : 0, (wall > 0) ? sys / (wall * 10.0) : 0,
		(s->active_s > 0) ? " cpu_total_pct_while_active=" : "",
		(s->active_s > 0) ? cpu / (s->active_s * 10.0) : 0.0);
	fprintf(g_report, "cpu_gen_pct=%.1f cpu_convert_pct=%.1f (cache_invalidate_pct=%.1f) cpu_encode_pct=%.1f cpu_write_pct=%.1f\n",
		(wall > 0) ? s->cpu_gen / (wall * 10.0) : 0, (wall > 0) ? s->cpu_conv / (wall * 10.0) : 0,
		(wall > 0) ? s->cpu_begin / (wall * 10.0) : 0,
		(wall > 0) ? s->cpu_enc / (wall * 10.0) : 0, (wall > 0) ? s->cpu_write / (wall * 10.0) : 0);
	if (s->lat_n > 0) {
		const double sum = s->cpu_enc;
		const double n = (double)s->lat_n;
		fprintf(g_report, "latency_ms min=%.2f p50=%.2f p95=%.2f p99=%.2f max=%.2f avg=%.2f (cache_flush=%.2f put=%.2f get=%.2f)\n",
			s->lat[0], pct_of(s->lat, s->lat_n, 0.50), pct_of(s->lat, s->lat_n, 0.95),
			pct_of(s->lat, s->lat_n, 0.99), s->lat[s->lat_n - 1], s->lat_sum / n,
			s->sync_ms / n, s->put_ms / n, s->get_ms / n);
		(void)sum;
	}
	fprintf(g_report, "bytes=%lld bitrate_kbps=%.0f avg_frame_bytes=%lld max_frame_bytes=%ld",
		s->bytes, (wall > 0) ? (double)s->bytes * 8 / wall / 1000.0 : 0,
		s->frames ? s->bytes / s->frames : 0, s->max_frame_bytes);
	if (s->idr_count) {
		fprintf(g_report, " idr_avg_bytes=%lld", s->idr_bytes / s->idr_count);
	}
	fprintf(g_report, "\n");
	fflush(g_report);
}

// ===== options =====

typedef enum { CONVERT_AUTO, CONVERT_RGA, CONVERT_NEON } convert_mode_e;

typedef struct {
	const char *mode;
	int width, height, fps;
	pattern_kind_e kind;
	convert_mode_e convert;
	uint32_t seed;

	const char *source;      // pattern | file | stdin
	const char *input;
	const char *input_format; // nv12 | uyvy | yuyv
	const char *output;
	const char *gen_format;  // nv12 | uyvy
	long frames;             // 0 = unlimited
	double duration;         // 0 = unlimited
	bool realtime;
	double report_interval;

	const char *raw_sink;
	const char *h264_sink;
	mode_t h264_sink_mode;
	mode_t raw_sink_mode;
	int client_ttl;

	mpp_enc_params_s enc;
	long idr_every;
	const char *stats_csv;
	bool verbose;
} opts_s;

static void usage(FILE *out) {
	fprintf(out,
		"Usage: mpp-bridge <mode> [options]\n"
		"Modes: enc (benchmark encoder), gen (raw test pattern), pub (lab raw memsink publisher),\n"
		"       bridge (raw memsink -> MPP H.264 -> h264 memsink)\n"
		"Common:\n"
		"  --width N --height N --fps N      frame geometry (default 1920 1080 30)\n"
		"  --pattern terminal|desktop|video  test pattern (default desktop)\n"
		"  --seed N                          test pattern seed\n"
		"  --frames N | --duration S         stop after N frames / S seconds (default: until EOF or SIGTERM)\n"
		"  --realtime                        pace frames to --fps (default: as fast as possible)\n"
		"  --report-interval S               progress report every S seconds (default 0 = final only)\n"
		"  --stats FILE                      per-frame CSV: n,key,bytes,gen_ms,convert_ms,encode_ms,late_ms\n"
		"enc / gen:\n"
		"  --source pattern|file|stdin       (enc, default pattern)\n"
		"  --input FILE --input-format FMT   FMT: nv12, uyvy, yuyv (enc; stride is assumed tight)\n"
		"  --output FILE|-                   default stdout\n"
		"  --gen-format nv12|uyvy            (gen, default uyvy)\n"
		"enc / bridge:\n"
		"  --bps N      target bitrate, bit/s (default 5000000)\n"
		"  --gop N      IDR interval in frames (default 30)\n"
		"  --profile N  66 baseline (default), 77 main, 100 high\n"
		"  --level N    level_idc (default 40)\n"
		"  --rc MODE    cbr (default), vbr, fixqp\n"
		"  --qp N       fixed QP (fixqp)\n"
		"  --qp-min N --qp-max N   QP range for cbr/vbr (default 12 35)\n"
		"  --cabac              enable CABAC (default CAVLC)\n"
		"  --low-delay         base:low_delay (no re-encode buffering)\n"
		"  --bt709             signal BT.709 limited range in the VUI (default on)\n"
		"  --no-bt709\n"
		"  --idr-every N       force an IDR every N frames (default 0, only the GOP)\n"
		"  --convert MODE       UYVY -> NV12 conversion: auto (default: the 2D engine when usable, else CPU), rga, neon\n"
		"pub / bridge:\n"
		"  --raw-sink OBJ       raw memsink (default lab::ustreamer::raw for pub, kvmd::ustreamer::raw for bridge)\n"
		"  --raw-sink-mode N    (pub) octal mode of the raw sink (default 0660)\n"
		"  --h264-sink OBJ      h264 memsink (default kvmd::ustreamer::h264)\n"
		"  --h264-sink-mode N   octal mode of the h264 sink (default 0660)\n"
		"  --client-ttl S       memsink client TTL, seconds (default 10, as ustreamer)\n"
	);
}

static pattern_kind_e parse_kind(const char *s) {
	if (!strcmp(s, "terminal")) return PATTERN_TERMINAL;
	if (!strcmp(s, "video")) return PATTERN_VIDEO;
	return PATTERN_DESKTOP;
}

static bool parse_opts(opts_s *o, int argc, char **argv) {
	memset(o, 0, sizeof(*o));
	o->width = 1920;
	o->height = 1080;
	o->fps = 30;
	o->kind = PATTERN_DESKTOP;
	o->convert = CONVERT_AUTO;
	o->seed = 20261214;
	o->source = "pattern";
	o->input_format = "uyvy";
	o->output = "-";
	o->gen_format = "uyvy";
	o->raw_sink = NULL;
	o->h264_sink = "kvmd::ustreamer::h264";
	o->h264_sink_mode = 0660;
	o->raw_sink_mode = 0660;
	o->client_ttl = 10;
	o->enc.bps = 5000000;
	o->enc.gop = 30;
	o->enc.profile = 66;
	o->enc.level = 40;
	o->enc.rc_mode = MPP_ENC_RC_MODE_CBR;
	o->enc.qp = 28;
	o->enc.qp_min = 12;
	o->enc.qp_max = 35;
	o->enc.cabac = false;
	o->enc.low_delay = false;
	o->enc.bt709 = true;

	enum {
		OPT_BPS = 1000, OPT_GOP, OPT_PROFILE, OPT_LEVEL, OPT_RC, OPT_QP, OPT_QP_MIN, OPT_QP_MAX,
		OPT_CABAC, OPT_LOW_DELAY, OPT_BT709, OPT_NO_BT709, OPT_IDR_EVERY,
		OPT_RAW_SINK, OPT_RAW_SINK_MODE, OPT_H264_SINK, OPT_H264_SINK_MODE, OPT_CLIENT_TTL,
		OPT_GEN_FORMAT, OPT_REPORT_INTERVAL, OPT_CONVERT,
	};
	static const struct option longs[] = {
		{"width", required_argument, NULL, 'w'},
		{"height", required_argument, NULL, 'h'},
		{"fps", required_argument, NULL, 'f'},
		{"pattern", required_argument, NULL, 'p'},
		{"seed", required_argument, NULL, 's'},
		{"frames", required_argument, NULL, 'n'},
		{"duration", required_argument, NULL, 'd'},
		{"realtime", no_argument, NULL, 'R'},
		{"stats", required_argument, NULL, 'S'},
		{"source", required_argument, NULL, 'i'},
		{"input", required_argument, NULL, 'I'},
		{"input-format", required_argument, NULL, 'F'},
		{"output", required_argument, NULL, 'o'},
		{"bps", required_argument, NULL, OPT_BPS},
		{"gop", required_argument, NULL, OPT_GOP},
		{"profile", required_argument, NULL, OPT_PROFILE},
		{"level", required_argument, NULL, OPT_LEVEL},
		{"rc", required_argument, NULL, OPT_RC},
		{"qp", required_argument, NULL, OPT_QP},
		{"qp-min", required_argument, NULL, OPT_QP_MIN},
		{"qp-max", required_argument, NULL, OPT_QP_MAX},
		{"cabac", no_argument, NULL, OPT_CABAC},
		{"low-delay", no_argument, NULL, OPT_LOW_DELAY},
		{"bt709", no_argument, NULL, OPT_BT709},
		{"no-bt709", no_argument, NULL, OPT_NO_BT709},
		{"idr-every", required_argument, NULL, OPT_IDR_EVERY},
		{"raw-sink", required_argument, NULL, OPT_RAW_SINK},
		{"raw-sink-mode", required_argument, NULL, OPT_RAW_SINK_MODE},
		{"h264-sink", required_argument, NULL, OPT_H264_SINK},
		{"h264-sink-mode", required_argument, NULL, OPT_H264_SINK_MODE},
		{"client-ttl", required_argument, NULL, OPT_CLIENT_TTL},
		{"gen-format", required_argument, NULL, OPT_GEN_FORMAT},
		{"report-interval", required_argument, NULL, OPT_REPORT_INTERVAL},
		{"convert", required_argument, NULL, OPT_CONVERT},
		{"verbose", no_argument, NULL, 'v'},
		{"help", no_argument, NULL, 'H'},
		{NULL, 0, NULL, 0},
	};
	int c;
	while ((c = getopt_long(argc, argv, "w:h:f:p:s:n:d:RS:i:I:F:o:vH", longs, NULL)) != -1) {
		switch (c) {
			case 'w': o->width = atoi(optarg); break;
			case 'h': o->height = atoi(optarg); break;
			case 'f': o->fps = atoi(optarg); break;
			case 'p': o->kind = parse_kind(optarg); break;
			case 's': o->seed = (uint32_t)strtoul(optarg, NULL, 0); break;
			case 'n': o->frames = atol(optarg); break;
			case 'd': o->duration = atof(optarg); break;
			case 'R': o->realtime = true; break;
			case 'S': o->stats_csv = optarg; break;
			case 'i': o->source = optarg; break;
			case 'I': o->input = optarg; break;
			case 'F': o->input_format = optarg; break;
			case 'o': o->output = optarg; break;
			case 'v': o->verbose = true; break;
			case 'H': usage(stdout); exit(0);
			case OPT_BPS: o->enc.bps = (uint32_t)strtoul(optarg, NULL, 0); break;
			case OPT_GOP: o->enc.gop = (uint32_t)strtoul(optarg, NULL, 0); break;
			case OPT_PROFILE: o->enc.profile = atoi(optarg); break;
			case OPT_LEVEL: o->enc.level = atoi(optarg); break;
			case OPT_RC:
				if (!strcmp(optarg, "vbr")) o->enc.rc_mode = MPP_ENC_RC_MODE_VBR;
				else if (!strcmp(optarg, "fixqp")) o->enc.rc_mode = MPP_ENC_RC_MODE_FIXQP;
				else o->enc.rc_mode = MPP_ENC_RC_MODE_CBR;
				break;
			case OPT_QP: o->enc.qp = atoi(optarg); break;
			case OPT_QP_MIN: o->enc.qp_min = atoi(optarg); break;
			case OPT_QP_MAX: o->enc.qp_max = atoi(optarg); break;
			case OPT_CABAC: o->enc.cabac = true; break;
			case OPT_LOW_DELAY: o->enc.low_delay = true; break;
			case OPT_BT709: o->enc.bt709 = true; break;
			case OPT_NO_BT709: o->enc.bt709 = false; break;
			case OPT_IDR_EVERY: o->idr_every = atol(optarg); break;
			case OPT_RAW_SINK: o->raw_sink = optarg; break;
			case OPT_RAW_SINK_MODE: o->raw_sink_mode = (mode_t)strtoul(optarg, NULL, 8); break;
			case OPT_H264_SINK: o->h264_sink = optarg; break;
			case OPT_H264_SINK_MODE: o->h264_sink_mode = (mode_t)strtoul(optarg, NULL, 8); break;
			case OPT_CLIENT_TTL: o->client_ttl = atoi(optarg); break;
			case OPT_GEN_FORMAT: o->gen_format = optarg; break;
			case OPT_REPORT_INTERVAL: o->report_interval = atof(optarg); break;
			case OPT_CONVERT:
				if (!strcmp(optarg, "rga")) o->convert = CONVERT_RGA;
				else if (!strcmp(optarg, "neon")) o->convert = CONVERT_NEON;
				else if (!strcmp(optarg, "auto")) o->convert = CONVERT_AUTO;
				else { usage(stderr); return false; }
				break;
			default: usage(stderr); return false;
		}
	}
	if (optind < argc) {
		o->mode = argv[optind++];
	}
	if (!o->mode || optind < argc) {
		usage(stderr);
		return false;
	}
	o->enc.width = o->width;
	o->enc.height = o->height;
	o->enc.fps = o->fps;
	if (!o->raw_sink) {
		o->raw_sink = !strcmp(o->mode, "pub") ? "lab::ustreamer::raw" : "kvmd::ustreamer::raw";
	}
	return true;
}

static void describe(const opts_s *o, char *buf, size_t cap) {
	snprintf(buf, cap,
		"mode=%s geometry=%dx%d@%d pattern=%s input=%s/%s convert=%s rc=%s bps=%u gop=%u profile=%d level=%d cabac=%d low_delay=%d qp=[%d..%d]",
		o->mode, o->width, o->height, o->fps,
		o->kind == PATTERN_TERMINAL ? "terminal" : (o->kind == PATTERN_VIDEO ? "video" : "desktop"),
		o->source, o->input_format,
		o->convert == CONVERT_RGA ? "rga" : (o->convert == CONVERT_NEON ? "neon" : "auto"),
		o->enc.rc_mode == MPP_ENC_RC_MODE_CBR ? "cbr" : (o->enc.rc_mode == MPP_ENC_RC_MODE_VBR ? "vbr" : "fixqp"),
		o->enc.bps, o->enc.gop, o->enc.profile, o->enc.level, o->enc.cabac, o->enc.low_delay,
		o->enc.qp_min, o->enc.qp_max);
}

// ===== UYVY -> NV12 conversion =====

// The Rockchip 2D engine (RGA) or the CPU. auto and rga try the engine and keep the stream on
// the CPU when it fails: one journal line per outcome, a silent retry every RGA_RETRY_S seconds.
#define RGA_RETRY_S 5.0

typedef struct {
	convert_mode_e mode;
	rga_cvt_s *rga;
	double retry_ts;
	bool reported; // the decision is logged once
	bool failed;   // an RGA job failed
} converter_s;

static void converter_init(converter_s *cv, convert_mode_e mode) {
	memset(cv, 0, sizeof(*cv));
	cv->mode = mode;
}

static void converter_close(converter_s *cv) {
	rga_cvt_close(cv->rga);
	cv->rga = NULL;
}

// Opens the engine when needed; true when convert_frame() will try it
static bool rga_ready(converter_s *cv) {
	if (cv->mode == CONVERT_NEON) {
		return false;
	}
	if (cv->rga == NULL && wall_s() >= cv->retry_ts) {
		char err[160];
		cv->rga = rga_cvt_open(err, sizeof(err));
		if (cv->rga == NULL) {
			if (!cv->reported) {
				fprintf(stderr, "RGA is not usable (%s), converting on the CPU\n", err);
				cv->reported = true;
			}
			cv->retry_ts = wall_s() + RGA_RETRY_S;
			return false;
		}
		if (!cv->reported) {
			fprintf(stderr, "converting on the Rockchip 2D engine (RGA %s)\n", rga_cvt_version(cv->rga));
			cv->reported = true;
		}
	}
	return cv->rga != NULL;
}

// true: the frame is in the encoder input, written by the engine.
// false: the caller writes it with convert_to_nv12() (the CPU, also for the RGB24 "no signal" frame).
static bool convert_frame(converter_s *cv, stats_s *st, const mpp_enc_s *enc, const ms_shared_s *meta,
	rga_src_s *src, uint32_t dst_gen) {
	if (!rga_cvt_supported(meta->format) || !rga_ready(cv)) {
		return false;
	}
	if (rga_cvt_frame(cv->rga, meta, src, mpp_enc_fd(enc), enc->hor_stride, enc->ver_stride, dst_gen)) {
		return true;
	}
	if (!cv->failed) {
		fprintf(stderr, "RGA conversion failed (%s), converting on the CPU\n", rga_cvt_error(cv->rga));
		cv->failed = true;
	}
	st->rga_errors++;
	rga_cvt_close(cv->rga);
	cv->rga = NULL;
	cv->retry_ts = wall_s() + RGA_RETRY_S;
	return false;
}

// ===== frame source =====

typedef struct {
	const opts_s *o;
	pattern_s *pattern;
	FILE *file;
	uint8_t *nv12;   // pattern scratch (hs x vs)
	uint8_t *packed; // UYVY scratch
	uint8_t *in_buf; // file/stdin input
	int hs, vs;
	bool pack;       // render through UYVY (the capture format)
} source_s;

static bool source_open(source_s *s, const opts_s *o) {
	memset(s, 0, sizeof(*s));
	s->o = o;
	if (!strcmp(o->source, "pattern")) {
		s->pattern = pattern_init(o->width, o->height, o->kind, o->seed);
		if (!s->pattern) {
			return false;
		}
		s->hs = (o->width + 15) / 16 * 16;
		s->vs = (o->height + 15) / 16 * 16;
		s->nv12 = malloc((size_t)s->hs * s->vs * 3 / 2);
		s->pack = !strcmp(o->input_format, "uyvy");
		if (s->pack) {
			s->packed = malloc((size_t)o->width * o->height * 2);
		}
	} else {
		const char *path = !strcmp(o->source, "stdin") ? "-" : o->input;
		if (!path) {
			fprintf(stderr, "--input is required for --source file\n");
			return false;
		}
		s->file = !strcmp(path, "-") ? stdin : fopen(path, "rb");
		if (!s->file) {
			perror(path);
			return false;
		}
		s->in_buf = malloc((size_t)o->width * o->height * 2);
	}
	return true;
}

static void source_close(source_s *s) {
	if (s->pattern) {
		pattern_free(s->pattern);
		free(s->nv12);
		free(s->packed);
	}
	if (s->file && s->file != stdin) {
		fclose(s->file);
	}
	free(s->in_buf);
}

// Fills meta (memsink-like header) and returns the raw frame; NULL at EOF
static const uint8_t *source_next(source_s *s, int n, ms_shared_s *meta) {
	const opts_s *o = s->o;
	memset(meta, 0, sizeof(*meta));
	meta->width = o->width;
	meta->height = o->height;
	meta->online = true;

	if (s->pattern) {
		if (s->pack) {
			pattern_render(s->pattern, n, s->nv12, s->hs, s->nv12 + (size_t)s->hs * s->vs, s->hs);
			pattern_pack_uyvy(s->nv12, s->hs, s->nv12 + (size_t)s->hs * s->vs, s->hs,
				o->width, o->height, s->packed, 2 * o->width);
			meta->format = MS_FMT_UYVY;
			meta->stride = 2 * o->width;
			return s->packed;
		}
		// NV12 direct: the caller reads pattern_render output through meta
		pattern_render(s->pattern, n, s->nv12, s->hs, s->nv12 + (size_t)s->hs * s->vs, s->hs);
		meta->format = 0; // "nv12" marker for the caller
		meta->stride = s->hs;
		return s->nv12;
	}

	const bool is_420 = !strcmp(o->input_format, "nv12");
	const size_t frame_bytes = is_420 ? (size_t)o->width * o->height * 3 / 2 : (size_t)o->width * o->height * 2;
	const size_t got = fread(s->in_buf, 1, frame_bytes, s->file);
	if (got < frame_bytes) {
		return NULL;
	}
	if (is_420) {
		meta->format = 0;
		meta->stride = o->width;
	} else {
		meta->format = !strcmp(o->input_format, "yuyv") ? MS_FMT_YUYV : MS_FMT_UYVY;
		meta->stride = 2 * o->width;
	}
	return s->in_buf;
}

// ===== modes =====

static int run_gen(const opts_s *o) {
	source_s src;
	if (!source_open(&src, o)) {
		return 1;
	}
	FILE *out = !strcmp(o->output, "-") ? stdout : fopen(o->output, "wb");
	if (!out) {
		perror(o->output);
		return 1;
	}
	g_report = stderr; // the raw stream goes to stdout
	setvbuf(out, NULL, _IONBF, 0);

	const bool uyvy = !strcmp(o->gen_format, "uyvy");
	stats_s st;
	stats_init(&st);
	const double period = 1.0 / (double)o->fps;
	const double t_start = wall_s();
	double next_report = o->report_interval > 0 ? t_start + o->report_interval : 0;

	for (int n = 0; !g_stop; n++) {
		if (o->frames && n >= o->frames) break;
		if (o->duration && wall_s() - t_start >= o->duration) break;

		double c0 = cpu_ms();
		ms_shared_s meta;
		const uint8_t *frame = source_next(&src, n, &meta);
		c0 = cpu_ms();
		bool ok = true;
		if (uyvy) {
			ok = (fwrite(frame, 1, (size_t)o->width * o->height * 2, out) == (size_t)o->width * o->height * 2);
		} else {
			// tight NV12: the scratch image may have a padded vertical stride
			const size_t y_bytes = (size_t)o->width * o->height;
			ok = (fwrite(src.nv12, 1, y_bytes, out) == y_bytes)
				&& (fwrite(src.nv12 + (size_t)src.hs * src.vs, 1, y_bytes / 2, out) == y_bytes / 2);
		}
		st.cpu_gen += cpu_ms() - c0;
		if (!ok) {
			st.errors++;
			break;
		}
		st.cpu_write += 0;
		st.frames++;

		if (o->realtime) {
			struct timespec dl;
			const double target = t_start + (double)(n + 1) * period;
			dl.tv_sec = (time_t)target;
			dl.tv_nsec = (long)((target - (double)dl.tv_sec) * 1e9);
			if (wall_s() < target) {
				clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &dl, NULL);
			} else {
				st.overruns++;
			}
		}
		if (o->report_interval > 0 && wall_s() >= next_report) {
			stats_report(&st, "gen", false);
			next_report += o->report_interval;
		}
	}
	if (out != stdout) {
		fclose(out);
	}
	stats_report(&st, "gen", true);
	source_close(&src);
	return 0;
}

static int run_enc(const opts_s *o) {
	source_s src;
	if (!source_open(&src, o)) {
		return 1;
	}

	mpp_enc_s enc;
	if (o->enc.rc_mode != MPP_ENC_RC_MODE_FIXQP && !strcmp(o->source, "pattern")) {
		// nothing special, kept for symmetry
	}
	if (mpp_enc_open(&enc, &o->enc) < 0) {
		fprintf(stderr, "can't open the MPP encoder\n");
		source_close(&src);
		return 1;
	}

	FILE *out = NULL;
	if (o->output && strcmp(o->output, "none")) {
		out = !strcmp(o->output, "-") ? stdout : fopen(o->output, "wb");
		if (!out) {
			perror(o->output);
			return 1;
		}
	}
	FILE *csv = NULL;
	if (o->stats_csv) {
		csv = fopen(o->stats_csv, "w");
		if (csv) {
			fprintf(csv, "n,key,bytes,gen_ms,convert_ms,encode_ms,late_ms\n");
		}
	}

	stats_s st;
	stats_init(&st);
	converter_s cv;
	converter_init(&cv, o->convert);
	char cvt_err[160];
	rga_src_s *src_buf = rga_src_alloc((size_t)o->width * o->height * 3, cvt_err, sizeof(cvt_err));
	if (!src_buf) {
		fprintf(stderr, "can't allocate the frame buffer: %s\n", cvt_err);
		mpp_enc_close(&enc);
		source_close(&src);
		return 1;
	}
	char header[512];
	describe(o, header, sizeof(header));
	fprintf(stderr, "%s\n", header);

	const double period = 1.0 / (double)o->fps;
	const double t_start = wall_s();
	double next_report = o->report_interval > 0 ? t_start + o->report_interval : 0;

	for (int n = 0; !g_stop; n++) {
		if (o->frames && n >= o->frames) break;
		if (o->duration && wall_s() - t_start >= o->duration) break;

		const double deadline = t_start + (double)(n + 1) * period;
		double c0 = cpu_ms();
		ms_shared_s meta;
		const uint8_t *frame = source_next(&src, n, &meta);
		if (!frame) {
			break;
		}
		const double gen_ms = cpu_ms() - c0;
		st.cpu_gen += gen_ms;

		if (o->idr_every && n % o->idr_every == 0) {
			mpp_enc_request_idr(&enc);
		}

		c0 = cpu_ms();
		const bool try_rga = meta.format != 0 && rga_ready(&cv);
		if (try_rga) { // the engine reads a shared buffer: copy the frame into it like the bridge does
			memcpy(rga_src_data(src_buf), frame, (size_t)o->width * o->height * 2);
			st.cpu_gen += cpu_ms() - c0;
			c0 = cpu_ms();
		}
		const bool by_rga = try_rga && convert_frame(&cv, &st, &enc, &meta, src_buf, 0);
		if (!by_rga && meta.format != 0 && o->convert == CONVERT_RGA) { // the benchmark asked for the engine
			fprintf(stderr, "--convert=rga: frame %d was not converted by RGA\n", n);
			st.errors++;
			break;
		}
		if (by_rga) {
			st.cpu_conv += cpu_ms() - c0;
		} else {
			st.sw_frames += (meta.format != 0);
			c0 = cpu_ms();
			mpp_enc_begin_frame(&enc); // the CPU writes the frame: drop stale lines first
			st.cpu_begin += cpu_ms() - c0;
			c0 = cpu_ms();
		}
		if (meta.format == 0) { // NV12 in, possibly another stride
			const uint8_t *sy = frame;
			// the scratch image of the pattern has a padded vertical stride (16-aligned)
			const uint8_t *suv = frame + (size_t)src.hs * src.vs;
			uint8_t *dy = mpp_enc_y(&enc);
			uint8_t *duv = mpp_enc_uv(&enc);
			for (int r = 0; r < o->height; r++) {
				memcpy(dy + (size_t)r * enc.hor_stride, sy + (size_t)r * meta.stride, o->width);
			}
			for (int r = 0; r < (o->height + 1) / 2; r++) {
				memcpy(duv + (size_t)r * enc.hor_stride, suv + (size_t)r * meta.stride, o->width);
			}
		} else if (!by_rga) {
			if (!convert_to_nv12(&meta, frame, mpp_enc_y(&enc), enc.hor_stride, mpp_enc_uv(&enc), enc.hor_stride)) {
				fprintf(stderr, "unsupported input format\n");
				st.errors++;
				break;
			}
		}
		const double conv_ms = cpu_ms() - c0;
		st.cpu_conv += conv_ms;

		const uint8_t *pkt;
		size_t pkt_len;
		bool key;
		mpp_enc_timing_s timing;
		c0 = cpu_ms();
		if (mpp_enc_encode(&enc, &pkt, &pkt_len, &key, &timing) < 0) {
			st.errors++;
			fprintf(stderr, "encode failed on frame %d\n", n);
			break;
		}
		st.cpu_enc += cpu_ms() - c0;
		stats_add_lat(&st, &timing);

		c0 = cpu_ms();
		if (out && fwrite(pkt, 1, pkt_len, out) != pkt_len) {
			st.errors++;
			break;
		}
		st.cpu_write += cpu_ms() - c0;

		st.frames++;
		st.bytes += (long long)pkt_len;
		if ((long)pkt_len > st.max_frame_bytes) {
			st.max_frame_bytes = (long)pkt_len;
		}
		if (key) {
			st.keyframes++;
			st.idr_bytes += (long long)pkt_len;
			st.idr_count++;
		}
		if (csv) {
			fprintf(csv, "%d,%d,%zu,%.3f,%.3f,%.3f,%.3f\n", n, key ? 1 : 0, pkt_len,
				gen_ms, conv_ms, timing.total_ms,
				(wall_s() > deadline) ? (wall_s() - deadline) * 1000.0 : 0.0);
		}

		if (o->realtime) {
			struct timespec dl;
			dl.tv_sec = (time_t)deadline;
			dl.tv_nsec = (long)((deadline - (double)dl.tv_sec) * 1e9);
			if (wall_s() < deadline) {
				clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &dl, NULL);
			} else {
				st.overruns++;
			}
		}
		if (o->report_interval > 0 && wall_s() >= next_report) {
			stats_report(&st, header, false);
			next_report += o->report_interval;
		}
	}

	if (out && out != stdout) {
		fclose(out);
	}
	if (csv) {
		fclose(csv);
	}
	stats_report(&st, header, true);
	converter_close(&cv);
	rga_src_free(src_buf);
	mpp_enc_close(&enc);
	source_close(&src);
	return (st.errors || st.frames == 0) ? 1 : 0;
}

// lab only: publishes test pattern frames as a raw memsink server
static int run_pub(const opts_s *o) {
	source_s src;
	if (!source_open(&src, o)) {
		return 1;
	}
	if (!src.pattern || !src.packed) {
		fprintf(stderr, "pub renders the test pattern, use --source pattern --input-format uyvy\n");
		return 1;
	}
	ms_sink_s *sink = ms_open("RAW", o->raw_sink, true, o->raw_sink_mode, true, o->client_ttl, false);
	if (!sink) {
		return 1;
	}
	stats_s st;
	stats_init(&st);
	const double period = 1.0 / (double)o->fps;
	const double t_start = wall_s();
	long published = 0;

	for (int n = 0; !g_stop; n++) {
		if (o->frames && n >= o->frames) break;
		if (o->duration && wall_s() - t_start >= o->duration) break;

		const double deadline = t_start + (double)(n + 1) * period;
		if (!ms_server_check(sink, NULL)) {
			// nobody reads the raw sink: keep the pace, publish nothing
			struct timespec dl;
			dl.tv_sec = (time_t)deadline;
			dl.tv_nsec = (long)((deadline - (double)dl.tv_sec) * 1e9);
			if (wall_s() < deadline) {
				clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &dl, NULL);
			}
			continue;
		}

		ms_shared_s meta;
		const uint8_t *frame = source_next(&src, n, &meta);
		const ldf t0 = ms_now();
		meta.grab_begin_ts = t0 - (ldf)period;
		meta.grab_end_ts = t0;
		if (ms_server_put(sink, frame, (size_t)o->width * o->height * 2, &meta, NULL) == 0) {
			published++;
		} else {
			st.overruns++; // skipped: the reader held the lock
		}
		st.frames++;

		if (o->realtime) {
			struct timespec dl;
			dl.tv_sec = (time_t)deadline;
			dl.tv_nsec = (long)((deadline - (double)dl.tv_sec) * 1e9);
			if (wall_s() < deadline) {
				clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &dl, NULL);
			}
		}
	}
	printf("published=%ld frames=%ld\n", published, st.frames);
	ms_close(sink);
	source_close(&src);
	return 0;
}

// raw memsink -> MPP H.264 -> h264 memsink
static int run_bridge(const opts_s *o) {
	// The raw sink belongs to ustreamer: it appears when the streamer starts and is removed
	// when it stops, so it is (re)opened on demand inside the loop.
	ms_sink_s *raw = NULL;
	ino_t raw_ino = 0;
	bool raw_wait_reported = false;
	uint32_t bad_format = 0;
	double ino_checked = 0;
	char raw_path[512];
	snprintf(raw_path, sizeof(raw_path), "/dev/shm/%s", o->raw_sink);

	ms_sink_s *out = ms_open("H264", o->h264_sink, true, o->h264_sink_mode, true, o->client_ttl, false);
	if (!out) {
		return 1;
	}
	char cvt_err[160];
	rga_src_s *raw_src = rga_src_alloc(1920 * 1200 * 3, cvt_err, sizeof(cvt_err));
	if (!raw_src) {
		fprintf(stderr, "can't allocate the frame buffer: %s\n", cvt_err);
		ms_close(out);
		return 1;
	}
	uint8_t *raw_buf = rga_src_data(raw_src);

	mpp_enc_s enc;
	bool enc_open = false;
	uint32_t enc_gen = 0; // changes at every encoder (re)open: the input buffer is a new one
	ms_shared_s last_geo;
	memset(&last_geo, 0, sizeof(last_geo));
	int last_online = -1;
	double last_encode_ts = 0;
	bool key_requested = false;

	stats_s st;
	stats_init(&st);
	converter_s cv;
	converter_init(&cv, o->convert);
	char header[512];
	describe(o, header, sizeof(header));
	fprintf(stderr, "%s\nraw_sink=%s h264_sink=%s\n", header, o->raw_sink, o->h264_sink);

	const double t_start = wall_s();
	double next_report = o->report_interval > 0 ? t_start + o->report_interval : 0;
	bool active = false;
	double active_since = 0;

	while (!g_stop) {
		if (o->duration && wall_s() - t_start >= o->duration) break;
		if (o->frames && st.frames >= o->frames) break;

		const bool wanted = ms_server_check(out, NULL);
		if (wanted != active) {
			const double now = wall_s();
			fprintf(stderr, "%.1fs: H.264 sink %s\n", now - t_start, wanted ? "has clients, encoding" : "has no clients, idle");
			if (active) {
				st.active_s += now - active_since;
			} else {
				active_since = now;
			}
			active = wanted;
			if (active && enc_open) {
				mpp_enc_request_idr(&enc);
			}
		}
		if (!active) {
			usleep(200000);
			if (o->report_interval > 0 && wall_s() >= next_report) {
				stats_report(&st, header, false);
				next_report += o->report_interval;
			}
			continue;
		}

		if (raw == NULL) {
			raw = ms_open("RAW", o->raw_sink, false, 0, false, 0, true);
			if (!raw) {
				// ustreamer is not running (yet); its sink appears with the streamer.
				// Reported once, not on every poll
				if (!raw_wait_reported) {
					fprintf(stderr, "%.1fs: waiting for the raw sink %s\n", wall_s() - t_start, o->raw_sink);
					raw_wait_reported = true;
				}
				usleep(200000);
				continue;
			}
			raw_wait_reported = false;
			struct stat st_raw;
			fstat(raw->fd, &st_raw);
			raw_ino = st_raw.st_ino;
			fprintf(stderr, "%.1fs: raw sink %s opened\n", wall_s() - t_start, o->raw_sink);
		}

		// ustreamer removes its sink object on exit; a new streamer creates a new one
		if (wall_s() - ino_checked > 1.0) {
			struct stat st_obj;
			ino_checked = wall_s();
			if (stat(raw_path, &st_obj) < 0 || st_obj.st_ino != raw_ino) {
				fprintf(stderr, "%.1fs: raw sink %s is gone, reopening\n", wall_s() - t_start, o->raw_sink);
				ms_close(raw);
				raw = NULL;
				continue;
			}
		}

		ms_shared_s meta;
		const int r = ms_client_get(raw, &meta, raw_buf, 1920 * 1200 * 3, false, 0.2);
		if (r < 0) {
			st.errors++;
			ms_close(raw);
			raw = NULL;
			continue;
		}
		if (r == 0) {
			continue; // no new frame yet
		}

		if (!enc_open || meta.width != last_geo.width || meta.height != last_geo.height
			|| meta.format != last_geo.format || meta.stride != last_geo.stride) {
			if (enc_open) {
				mpp_enc_close(&enc);
				enc_open = false;
			}
			mpp_enc_params_s p = o->enc;
			p.width = (int)meta.width;
			p.height = (int)meta.height;
			if (p.width <= 0 || p.height <= 0 || (p.width & 1) || (p.height & 1)) {
				fprintf(stderr, "bad frame geometry %ux%u\n", meta.width, meta.height);
				usleep(200000);
				continue;
			}
			if (mpp_enc_open(&enc, &p) < 0) {
				fprintf(stderr, "can't open the MPP encoder for %dx%d\n", p.width, p.height);
				st.errors++;
				break;
			}
			enc_open = true;
			enc_gen++;
			last_geo = meta;
			last_online = -1;
			fprintf(stderr, "%.1fs: encoder opened for %ux%u format=%u stride=%u\n",
				wall_s() - t_start, meta.width, meta.height, meta.format, meta.stride);
		}

		// The flag reported by the previous publish is one frame old; peek at the sink as well
		if (ms_server_key_requested(out)) {
			key_requested = true;
		}
		if (key_requested || meta.online != last_online || (wall_s() - last_encode_ts) > 0.5) {
			mpp_enc_request_idr(&enc);
		}

		double c0 = cpu_ms();
		if (convert_frame(&cv, &st, &enc, &meta, raw_src, enc_gen)) {
			st.cpu_conv += cpu_ms() - c0;
		} else {
			st.sw_frames++;
			c0 = cpu_ms();
			mpp_enc_begin_frame(&enc); // the CPU writes the frame: drop stale lines first
			st.cpu_begin += cpu_ms() - c0;
			c0 = cpu_ms();
			if (!convert_to_nv12(&meta, raw_buf, mpp_enc_y(&enc), enc.hor_stride, mpp_enc_uv(&enc), enc.hor_stride)) {
				if (bad_format != meta.format) { // once per format, not once per frame
					fprintf(stderr, "%.1fs: unsupported raw frame format %u, skipping frames\n", wall_s() - t_start, meta.format);
					bad_format = meta.format;
				}
				st.errors++;
				usleep(20000);
				continue;
			}
		}
		bad_format = 0;
		st.cpu_conv += cpu_ms() - c0;

		const uint8_t *pkt;
		size_t pkt_len;
		bool key;
		mpp_enc_timing_s timing;
		c0 = cpu_ms();
		const int er = mpp_enc_encode(&enc, &pkt, &pkt_len, &key, &timing);
		st.cpu_enc += cpu_ms() - c0;
		if (er < 0) {
			st.errors++;
			fprintf(stderr, "encode failed, reopening the encoder\n");
			mpp_enc_close(&enc);
			enc_open = false;
			continue;
		}
		stats_add_lat(&st, &timing);

		const ldf t1 = ms_now();
		ms_shared_s om;
		memset(&om, 0, sizeof(om));
		om.width = meta.width;
		om.height = meta.height;
		om.format = MS_FMT_H264;
		om.stride = 0;
		om.online = meta.online;
		om.key = key;
		om.gop = o->enc.gop;
		om.grab_begin_ts = meta.grab_begin_ts;
		om.grab_end_ts = meta.grab_end_ts;
		om.encode_begin_ts = t1 - (ldf)(timing.total_ms / 1000.0);
		om.encode_end_ts = t1;

		c0 = cpu_ms();
		const int pr = ms_server_put(out, pkt, pkt_len, &om, &key_requested);
		st.cpu_write += cpu_ms() - c0;
		if (pr < 0) {
			st.errors++;
			break;
		}

		st.frames++;
		st.bytes += (long long)pkt_len;
		if ((long)pkt_len > st.max_frame_bytes) {
			st.max_frame_bytes = (long)pkt_len;
		}
		if (key) {
			st.keyframes++;
			st.idr_bytes += (long long)pkt_len;
			st.idr_count++;
		}
		last_online = meta.online ? 1 : 0;
		last_encode_ts = wall_s();

		if (o->report_interval > 0 && wall_s() >= next_report) {
			stats_report(&st, header, false);
			next_report += o->report_interval;
		}
	}

	if (active) {
		st.active_s += wall_s() - active_since;
	}
	stats_report(&st, header, true);
	converter_close(&cv);
	if (enc_open) {
		mpp_enc_close(&enc);
	}
	rga_src_free(raw_src);
	ms_close(raw);
	ms_close(out);
	return (st.errors && st.frames == 0) ? 1 : 0;
}

int main(int argc, char **argv) {
	g_report = stdout;
	opts_s o;
	if (!parse_opts(&o, argc, argv)) {
		return 2;
	}
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGPIPE, SIG_IGN);

	if (!strcmp(o.mode, "gen")) {
		return run_gen(&o);
	} else if (!strcmp(o.mode, "enc")) {
		return run_enc(&o);
	} else if (!strcmp(o.mode, "pub")) {
		return run_pub(&o);
	} else if (!strcmp(o.mode, "bridge")) {
		return run_bridge(&o);
	}
	usage(stderr);
	return 2;
}
