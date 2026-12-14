# pikvm-mpp-bridge

Hardware H.264 encoding for a PiKVM on a Radxa Zero 3 (Rockchip RK3566), using the
SoC video encoder (`rkvenc`, `/dev/mpp_service`, Rockchip MPP) instead of the CPU.

**Verdict: viable with caveats.** The encoder works on the vendor kernel
(`6.1.172-vendor-rk35xx`), produces a clean Constrained Baseline stream at
1080p30, needs about 13 ms and 1 ms of CPU per frame, ran ten minutes without a
single error or kernel message, and fits the uStreamer memsink interface that
kvmd-media and the Janus plugin already consume. The bridge around it (format
conversion plus the memsink protocol) costs about 17 % of one core while a
viewer is connected since phase 3 converts on the 2D engine (38 % with the
conversion on the CPU), against ~135 % for the current CPU MJPEG; libx264
cannot even hold 30 fps on this SoC (21 fps at 200 % with `ultrafast`). The caveats:
the hardware encoder needs about 1.3x the bitrate of x264 for the same quality
and 5 Mbit/s is too little for crisp 1-pixel text (8 Mbit/s recommended), the
rate control needs an open QP range for noisy content, the browser side was not
exercised in phase 1, and the stack lives outside Debian (librockchip-mpp has
to be built on the board, librga comes as a prebuilt library from airockchip).

This repository is the phase 1 prototype: research, measurements and a working
encoder/bridge. Nothing here is deployed; the integration into the `pikvm` role
of ansible-gitops is planned in [docs/integration-plan.md](docs/integration-plan.md).

## What it does

```
                 ustreamer (unchanged, owns /dev/video0)
HDMI -> TC358743 -> rkisp -> UYVY 1920x1080@30 --+-- CPU JPEG -> HTTP MJPEG, snapshots, VNC
                                                 |
                                                 +-- --raw-sink=kvmd::ustreamer::raw
                                                        |
                     mpp-bridge bridge  (this repository, one process)
                     UYVY -> NV12 (2D engine) -> /dev/mpp_service H.264 -> kvmd::ustreamer::h264
                                                        |
                                   +--------------------+---------------------+
                          kvmd-media ("Direct H.264", WebCodecs)   kvmd-janus (WebRTC, optional)
```

`mpp-bridge` is one small C program with four modes:

| mode | purpose |
| --- | --- |
| `bridge` | the product: client of the raw memsink, server of the H.264 memsink; encodes only while a viewer reads the H.264 sink |
| `enc` | benchmark encoder: test pattern, file or stdin -> Annex-B H.264, with per-frame latency and CPU statistics |
| `gen` | writes the raw test pattern (NV12 or UYVY) to a file or stdout: input for libx264 and reference for PSNR |
| `pub` | lab only: publishes the test pattern as a raw memsink server, i.e. plays ustreamer without touching the capture device |

The synthetic pattern (`src/pattern.c`) imitates a KVM screen: a scrolling
terminal log with coloured lines, a settings panel, a window with slowly moving
gradient content (`desktop`), a log only (`terminal`) or a window full of
temporal noise (`video`, the worst case for the encoder). All benchmarks use
it; the live capture device was never opened.

## Measured results

Board: Radxa Zero 3W, RK3566 (4x Cortex-A55), 2 GB, Armbian 26.11.7 (Debian
trixie), kernel 6.1.172-vendor-rk35xx, ondemand governor, Wi-Fi. librockchip-mpp
built from `rockchip-linux/mpp` commit `9b56348c` (develop, 2026-11-03).
Settings unless noted: 1920x1080, 30 fps, 5 Mbit/s CBR, Constrained Baseline
level 4.0, CAVLC, GOP 30, QP 12..35. "CPU" is the process CPU time divided by
the wall time, 100 % = one core.

### Encoder alone (`mpp-bridge enc`, test pattern, as fast as possible)

| | value |
| --- | --- |
| Encode latency per 1080p frame (put + get, blocking) | p50 12.9 ms, p99 14.6 ms, max 17 ms |
| Same for 1280x720 / 1024x768 | 6.4 ms / 5.6 ms |
| CPU for the encode call | ~1.1 ms per 1080p frame (3.3 % of a core at 30 fps) |
| Hardware throughput implied by the latency | ~77 frames/s at 1080p |
| Bitstream | Constrained Baseline, level 4.0, no B-frames, SPS/PPS before every IDR, Annex-B, BT.709 limited range in the VUI |
| Decode check | 300/300 frames with ffmpeg, no errors |
| `base:low_delay` | no measurable change (it matters only with slice splitting) |
| CABAC with Main or High profile | 3 % smaller frames, same latency; not used for browser compatibility |
| Rate control | CBR keeps 5 Mbit/s at 30 fps (4.8-4.9 Mbit/s measured); with `qp_max` 35 noisy content escapes the target (28 Mbit/s), with `qp_max` 51 it stays at 4.8 Mbit/s |

### End to end through the real uStreamer memsink protocol

Chain: `pub` (UYVY 30 fps) -> `lab::ustreamer::raw` -> `bridge` ->
`lab::ustreamer::h264` -> `ustreamer.Memsink` from the kvmd venv (the client
code of kvmd-media), 60 s, `desktop` pattern, viewer connected all the time
(`scripts/bench-bridge.sh`, `bench/mpp-desktop-*`):

| | value |
| --- | --- |
| Frames delivered to the client | 1799 in 60.0 s = 29.97 fps |
| Bitrate / frame size | 4.87 Mbit/s, avg 20.4 KB, IDR avg 225 KB, max 335 KB |
| Bridge CPU while a viewer is connected | 37.8 % of one core: UYVY->NV12 24.1 %, encode call 4.2 %, cache maintenance 0.5 %, memsink polling and loop the rest |
| Encode latency seen by the client | p50 13.5 ms, p99 16.6 ms, max 24.3 ms |
| Key frame request -> IDR delivered | avg 42 ms, max 68 ms (11 requests) |
| Encoder errors / late frames | 0 / 0 |
| SoC temperature | max 47.8 C |

Other patterns (30 s): `terminal` 29.96 fps, 4.05 Mbit/s, 37.6 % CPU; `video`
(noise) 29.91 fps at 37.5 % CPU, but 28 Mbit/s with QP <= 35 and 4.8 Mbit/s with
`--qp-max 51` — the encoder needs the wider QP range to hold noisy content at
5 Mbit/s.

### Against libx264 on the same input

libx264 (Debian ffmpeg 7.1.6) fed with the same UYVY pattern through a pipe,
`-tune zerolatency -profile:v baseline -b:v 5M`, realtime pacing at 30 fps
(`scripts/bench-x264.sh`, `bench/x264-*-clean-*`); no ansible-pull run active:

| encoder | frames delivered in 60 s | CPU | bitrate |
| --- | --- | --- | --- |
| MPP bridge (`bridge` mode) | 1799 (29.97 fps) | 38 % of one core | 4.87 Mbit/s |
| libx264 `ultrafast` | 1248 (20.8 fps, cannot keep up) | 200 % | 3.89 Mbit/s |
| libx264 `veryfast` | 771 (12.8 fps) | 210 % | 2.27 Mbit/s |

Unpaced, 100 frames from a tmpfs file, both with the CPU conversion to 4:2:0
included (`bench/throughput-summary.txt`):

| encoder | 100 frames (1080p) in | frames/s | CPU of the encoder process |
| --- | --- | --- | --- |
| MPP via `mpp-bridge` (tmpfs read + NEON conversion + hardware encode, one thread) | 3.05 s | 32.8 | 57 % of one core: read 17 %, conversion 34 %, encode call 4.5 % |
| libx264 `ultrafast` (ffmpeg: swscale conversion + x264, 4 threads) | 5.89 s | 17.0 | about 200 % (see the realtime run) |
| libx264 `veryfast` (ffmpeg) | 14.78 s | 6.8 | about 210 % |

The MPP figure is limited by the test harness (reading 4 MB per frame and converting on
one core); the hardware itself takes 12.9 ms per frame, i.e. about 77 frames/s. Without
the file read, as in the bridge, conversion plus encode take about 21 ms per frame.

Picture quality against the source frames (300 frames, PSNR/SSIM, higher is
better; `bench/quality-summary.txt`):

Luma PSNR of the decoded streams against the source frames, 300 frames, aligned
frame by frame (`bench/quality-luma.txt`; luma only because ffmpeg rescales a stream
that signals its colour range, as the MPP stream does, before comparing it with an
untagged raw reference — the first attempt in `bench/quality-summary.txt` fell into
that trap and its MPP numbers are invalid):

| stream | bitrate (actual) | PSNR Y | PSNR Y min / max |
| --- | --- | --- | --- |
| MPP, 5 Mbit/s target | 4.67 Mbit/s | 39.6 dB | 33.2 / 50.6 dB |
| MPP, 8 Mbit/s target | 6.2 Mbit/s | 48.0 dB | 42.1 / 50.6 dB |
| libx264 `ultrafast` | 6.09 Mbit/s | 47.4 dB | 37.7 / 56.1 dB |
| libx264 `veryfast` | 5.74 Mbit/s | 44.7 dB | 32.5 / 54.1 dB |

The hardware encoder needs roughly 1.3x the bitrate of `libx264 -preset ultrafast`
for the same quality on this pattern (48 dB at 6.2 Mbit/s vs 47 dB at 6.1 Mbit/s),
and 5 Mbit/s is not enough for crisp 1-pixel text: the 1:1 crops in
`bench/images/` show smeared strokes at 5 Mbit/s and readable text at 8 Mbit/s
(libx264 at 6 Mbit/s stays close to the source). For a KVM that mostly shows
BIOS/console text, 8 Mbit/s is the better starting point; MJPEG at quality 80 is
still sharper on a static screen, H.264 wins on bandwidth (5-8 vs about 25 Mbit/s
for 1080p30 JPEG at that quality) and on CPU.

The current MJPEG path of the board uses about 135 % CPU with a browser client
connected (number given for this task, not re-measured here because the live
streamer was not to be touched).

### Stability

Ten minutes with a viewer connected all the time (`scripts/soak.sh 600`, `desktop`
pattern, `bench/soak-*`):

| | value |
| --- | --- |
| Frames encoded / errors / late frames | 18,059 / 0 / 0 (29.93 fps over 603 s) |
| Frames received by the kvmd-style client | 17,995 in 600 s = 29.99 fps, 4.88 Mbit/s |
| Encode latency | p50 13.6 ms, p99 23.9 ms, max 34.0 ms (the tail is higher than in the short runs: extra benchmark processes were started on the board during the soak) |
| Key frame requests | 119, answered in 47 ms on average, 69 ms worst case |
| Bridge CPU | 37.9 % of one core |
| SoC temperature | max 50.6 C, no throttling |
| Kernel messages during the run | none (`dmesg` diff empty) |
| Recording | 366 MB, 17,995 frames (exactly what the client received), decodes with ffmpeg without errors (`bench/soak-decode.log`)

### UYVY -> NV12 on the 2D engine (phase 3)

The conversion was the expensive part of the bridge. Since phase 3 it runs
on the Rockchip 2D engine (`/dev/rga`, RGA2-Enhance on the Zero 3) through
librga (`airockchip/librga` commit `2b32edcb`, im2d API, shipped as a prebuilt
aarch64 library): `--convert=auto` (default) uses the engine and falls back to
the NEON path of the CPU when the engine is missing or a job fails,
`--convert=rga` and `--convert=neon` force one path (`rga` still falls back
in `bridge` mode rather than break the stream, in `enc` mode it fails).

| 1920x1080, 30 fps | CPU (NEON) | 2D engine (RGA) |
| --- | --- | --- |
| `mpp-bridge enc`: conversion, share of one core | 25.5 % | 4.4 % |
| `rga-check`: conversion of one frame | 7.7 ms CPU | 4.5 ms wall, 0.3 ms CPU |
| `rga-check`: cache clean of the frame source before a job | - | 0.22 ms (0.35 ms for the 6.9 MB buffer of the bridge) |
| lab chain pub -> bridge -> client: bridge process, share of one core | 28-38 % (phase 1) | 17.1 % |
| output against the CPU path, 180 pattern frames | reference | luma byte-identical, chroma = even rows |

How it works:

- The frame copy of the bridge lives in a cacheable dma-heap buffer
  (`/dev/dma_heap/system`, mmap'ed), imported once as an RGA handle together
  with the dma-buf of the MPP input frame; a job is one synchronous
  `improcess()` call after an explicit cache clean of the source
  (`DMA_BUF_IOCTL_SYNC`).
- Plain malloc'ed memory can not be the source: the RGA driver of the vendor
  kernel maps pinned user pages as a single DMA segment only
  (`rga_dma_map_sgt`), which a strict IOMMU domain never delivers for
  scattered pages ("dma_map_sg mapped more than one segment" in dmesg); a
  dma-buf import may scatter.
- The engine writes straight into the encoder input. The CPU never writes to
  that buffer in this mode and the encoder never reads it through the CPU,
  so the cache clean of the encoder (`mpp_buffer_sync_end`) has nothing
  stale to write back; a frame that falls back to the CPU starts with the
  cache invalidate of `mpp_buffer_sync_begin`, which drops the lines the
  engine changed.
- The RGB24 "no signal" frame of ustreamer is always converted on the CPU.
- A failed job is logged once, the stream continues on the CPU and the
  engine is retried silently every 5 s; `sw_frames` and `rga_errors` of the
  summary line count what happened.
- The engine has no vertical chroma filter: for 4:2:2 -> 4:2:0 it keeps the
  chroma of the even rows where the NEON path averages both rows (maximum
  difference 4).

Evidence (`bench/rga-*.txt`, `bench/rga-soak-*.log`): `rga-check` compared both
paths byte by byte on 180 pattern frames with source and destination buffers
in a DMA heap filled with garbage before every frame: zero luma mismatches,
zero corrupt frames. A 600 s realtime soak of the lab chain with
`--convert=rga`: 18 063 frames at 29.9 fps, no error, no software
frame, no RGA error, and the recorded stream decodes without an error (17 998 frames, ffmpeg exit 0).
Both paths were also compared after encoding (45 pattern frames, fixed QP 8,
decoded again, `ffmpeg psnr`, y / u / v):

    rga vs neon: PSNR y:62.3 u:39.9 v:41.2 average:45.2
    rga vs libswscale reference: PSNR y:60.2 u:41.2 v:39.9 average:45.2
    neon vs libswscale reference: PSNR y:60.6 u:51.6 v:51.6 average:55.4

Luma is the same for both; the chroma distance comes from the even rows the
engine keeps where the CPU and libswscale average both rows.

## How kvmd streams H.264 and what the bridge implements

Details with source references: [docs/kvmd-h264-path.md](docs/kvmd-h264-path.md).
In short: `kvmd.streamer.h264_bitrate.default` switches the `features.h264`
flag of the Web UI on, ustreamer's own H.264 path needs a V4L2 M2M encoder that
this kernel does not have, and both consumers — `kvmd-media` ("Direct H.264",
WebCodecs in the browser, WebSocket `/api/media/ws`) and the Janus plugin
(WebRTC) — read one POSIX shared memory object, `kvmd::ustreamer::h264`, with
the uStreamer memsink protocol (version 7, `flock` on the fd, Annex-B frames
with a header of width/height/format/online/key/gop/timestamps, a
`key_requested` flag the reader sets under the lock).

The bridge is the server of that object and follows the rules of
`ustreamer/src/libs/memsink.c` and `stream.c`: publish only while readers are
alive (they touch `last_client_ts` on every poll), give each IDR its SPS/PPS,
force an IDR when a reader asks for one, when the stream goes online again or
after a pause, reopen the encoder when the geometry changes and the raw sink
when ustreamer restarts. It was verified end to end with the unmodified
`ustreamer.Memsink` client from the kvmd venv.

## Build and run on the board

Build requirements (Debian trixie): `git cmake make gcc pkg-config libdrm-dev`
(the `pikvm` role already installs the build tools; `cmake` and `libdrm-dev`
are new). Everything is built and installed inside a lab directory, nothing
touches the system:

```sh
git clone <this repository> ~/mpp-lab/pikvm-mpp-bridge
LAB=~/mpp-lab JOBS=2 ~/mpp-lab/pikvm-mpp-bridge/scripts/build.sh
```

`build.sh` clones Rockchip MPP (about 6 minutes with `-j2` on this board),
installs it to `~/mpp-lab/usr`, checks out librga at its pinned commit (the
upstream repository ships the prebuilt aarch64 `librga.so` and the headers,
installed next to MPP; `HAVE_RGA=0` skips it), builds `mpp-bridge` and links
it with an rpath to that directory. Running needs access to `/dev/mpp_service`
and `/dev/rga` (0600 root:root on the vendor kernel, hence the udev rules of
the `pikvm` role) and `/dev/dri/card0` (root:video); the commands below were
run with `sudo`:

```sh
# encode the test pattern for 10 seconds
sudo ~/mpp-lab/pikvm-mpp-bridge/mpp-bridge enc --duration 10 --realtime --output /tmp/test.h264
ffprobe /tmp/test.h264

# the lab chain without the capture device: pub -> bridge -> kvmd-style client
LAB=~/mpp-lab ~/mpp-lab/pikvm-mpp-bridge/scripts/bench-bridge.sh 30
```

The real thing, once installed by the role (see `systemd/kvmd-mpp-bridge.service`):

```sh
mpp-bridge bridge --raw-sink=kvmd::ustreamer::raw --h264-sink=kvmd::ustreamer::h264 --h264-sink-mode=0660
```

ustreamer has to run with `--raw-sink=kvmd::ustreamer::raw --raw-sink-rm` for
that (two lines in the `pikvm` role template `main.yaml.j2`); the Web UI side
needs `kvmd.streamer.h264_bitrate.default: 5000` and the `kvmd-media` pieces
described in the integration plan.

### Reproducing the benchmarks

| script | what it does |
| --- | --- |
| `scripts/bench-bridge.sh [s] [options]` | pub -> bridge -> kvmd-style client through lab memsinks, prints client and bridge statistics |
| `make rga-check HAVE_RGA=1 MPP_PREFIX=…`, then `sudo ./rga-check …` | lab tool: converts every frame with the 2D engine and with the CPU and compares the two NV12 images byte by byte (pattern, raw UYVY file or a live memsink), see the phase 3 section |
| `scripts/bench-x264.sh [s] [preset] [bps]` | libx264 baseline through ffmpeg on a pipe from `gen` |
| `scripts/bench-quality.sh [frames]` | PSNR/SSIM of MPP and libx264 against the source frames, PNG frames for visual inspection |
| `scripts/bench-throughput.sh` | unpaced libx264 vs MPP, 100 frames from tmpfs |
| `scripts/soak.sh [s]` | stability run with dmesg diff, temperature and a decode check of the recording |
| `scripts/monitor.sh`, `scripts/wait-idle.sh` | helpers: temperature / frequency / ansible-pull sampling; wait for an idle ansible-pull |

All of them stay inside `~/mpp-lab` (`logs/`, `out/`) and use lab-only memsink
names (`lab::ustreamer::*`), never `kvmd::ustreamer::*`. The raw results of
this investigation are in `bench/`.

## Integration into ansible-gitops

Planned, not done: see [docs/integration-plan.md](docs/integration-plan.md).
Short version: a new systemd unit `kvmd-mpp-bridge.service` (User=kvmd, draft
in `systemd/`), librockchip-mpp and the bridge built on the board by the
`pikvm` role, a udev rule for `/dev/mpp_service`, `--raw-sink` for ustreamer,
`h264_bitrate.default` plus the `kvmd-media` unit/user/nginx locations from
the kvmd extras. Estimated 3-4 days for the "Direct H.264" path and 2 more
days for WebRTC through Janus (not packaged in Debian, has to be built).

## Measured vs estimated

Measured on the board: everything in the tables above, the memsink protocol
compatibility with the kvmd venv client, the decode correctness with ffmpeg,
the encoder behaviour on the three patterns, the rate control limits.

Estimated, not verified in phase 1: the browser side (WebCodems `VideoDecoder`
with the `avc1.42E01F` codec string that kvmd-media advertises while the
stream is level 4.0 — expected to work, one-line fix if not), the end-to-end
latency with a real browser (2-3 frame periods expected), the behaviour on a
real HDMI mode change (the bridge reopens the encoder on a geometry change, as
ustreamer does), CPU numbers of the ISP self-path alternative, the effort
figures of the integration plan. Phase 3 measured the 2D engine path (see above).

## Open questions

1. Browser check of the real kvmd-media path: codec string/level, first frame
   (the bridge starts every session with an IDR), behaviour on sink overflow.
2. WebRTC or not: Debian trixie has no `janus` package; the gateway and the
   ustreamer plugin would be built from source. Is the "Direct H.264" path
   enough for the LAN use case?
3. CPU of the UYVY->NV12 conversion: solved in phase 3 with the 2D engine (4 %
   instead of 24 % of a core, see above). The ISP self-path (`/dev/video1`,
   NV12 directly from the ISP) would remove the conversion and its copy
   altogether, but it changes the fragile media pipeline of this board and
   stays an alternative.
4. Rate control on noisy content needs `qp_max` 51; the right default and the
   bitrate for text-heavy KVM screens (5 vs 8 Mbit/s) should be decided on a
   real console screen.
5. The vendor MPP service under permanent load: see the soak result; error
   handling reopens the encoder, a hang is caught by the 2 s output timeout,
   but a watchdog for the hardware itself is a kernel matter.
6. The `pikvm` role README notes an ansible-pull run of 8-9 minutes with two
   `ansible-playbook` processes every ~30 minutes; it competes with the video
   path for the CPU (visible as frame gaps in the soak) and is worth a look
   independently of this work.

## Installed on the board for this prototype

`cmake`, `ffmpeg`, `x264`, `libdrm-dev` with their dependencies (190 packages,
mostly shared libraries of ffmpeg; the list is in `bench/installed-packages.txt`),
plus the lab directory `~/mpp-lab` (MPP sources and build, the prototype and the logs,
about 64 MB after removing the recordings). Nothing was installed system wide except those
apt packages; `~/mpp-lab` and the packages can be removed without a trace.

## Prior art and sources

* uStreamer / kvmd sources on the board (see `docs/kvmd-h264-path.md`).
* Rockchip MPP: <https://github.com/rockchip-linux/mpp> (encoder API
  `MppEncCfg`, `MPP_ENC_SET_IDR_FRAME`, `MPP_ENC_HEADER_MODE_EACH_IDR`).
* Armbian forum, "Neep help with h264 - Radxa Zero 3W/3E": real-time 1080p
  `h264_rkmpp` on the same SoC reported by several users, always with a
  self-built or jellyfin-ffmpeg build.
* pollen-robotics/microduck-gst-plugins: Debian ships no Rockchip encoder in
  any suite; `/dev/mpp_service` is 0600 root:root; the GStreamer `mpph264enc`
  does not offer constrained baseline without a patch.
* nyanmisaka/ffmpeg-rockchip (`h264_rkmpp`) and Rockchip's gst-rockchip
  (`mpph264enc`) were evaluated as alternatives and not built: both need the
  same librockchip-mpp, add process and pipe boundaries, and the GStreamer
  path needs patches for the profile the Web UI advertises.

## License

GPL-3.0-or-later (the memsink wire format is the one of uStreamer, GPLv3).
