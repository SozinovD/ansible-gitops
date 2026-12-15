# mpp_bridge

Hardware H.264 for PiKVM on Rockchip boards that expose the hardware encoder
as `/dev/mpp_service` (RK3399, RK3566/RK3568, RK3588 on vendor kernels). The
`mpp-bridge` daemon reads the raw frames ustreamer publishes
(`kvmd::ustreamer::raw`), converts them to NV12 on the Rockchip 2D engine
(`/dev/rga`, the CPU is the fallback), encodes H.264 (Constrained Baseline,
level 4.0, CBR, SPS/PPS on every IDR) with the hardware encoder and publishes
the bitstream in the uStreamer memsink `kvmd::ustreamer::h264`, which
kvmd-media reads for "Direct H.264" in the Web UI. It encodes only while a
viewer is connected, an idle KVM pays nothing for it.

The role installs a ready-made release artifact of the `pikvm-mpp-bridge`
project (`mpp-bridge-<version>-linux-aarch64.tar.gz`: Rockchip MPP linked
statically, librga bundled next to the binary), verifies its sha256 and
compiles nothing on the device. On a board where `/dev/mpp_service` is not a
character device the role prints a notice, removes the kvmd override below and
does nothing else.

## Contract with the pikvm role

| | |
| --- | --- |
| Order | `pikvm` before `mpp_bridge` in `extra_roles`: `pikvm` owns the `kvmd` user, `/etc/kvmd`, the ustreamer command line and the `kvmd-media` proxy this role relies on |
| Reads | the raw memsink `mpp_bridge_raw_sink_obj`: ustreamer publishes it because `pikvm_h264_enabled: true` adds `--raw-sink` (0660, group `kvmd`) |
| Writes | the H.264 memsink `mpp_bridge_h264_sink_obj` (0660, group `kvmd`), the object kvmd-media reads; it is kept across restarts of the bridge because kvmd-media holds it mapped between sessions |
| Switch | `mpp_bridge_override_file` sets `kvmd.streamer.h264_bitrate.default` and `h264_gop.default`, which makes kvmd offer Direct H.264. `pikvm` renders the bitrate as 0 (the menu is hidden), this file is the only thing that shows the menu |

A failing bridge leaves MJPEG and HID working and hides H.264 in the Web UI
without manual steps:

- On every run the role tests the encoder as the service user
  (`mpp-bridge enc --frames 10 --output none`), starts the unit and checks
  that it stays up and creates the sink object. When one of these steps
  fails, the run prints a warning, removes the override (kvmd is restarted
  and shows MJPEG only) and stops the unit; the other roles and the rest of
  the pull are not affected, the next run tests the encoder again.
- Between two runs `Restart=always` covers a single crash. When the unit
  keeps restarting, `OnFailure=mpp-bridge-off.service` waits
  `mpp_bridge_failure_wait` seconds and, if the unit restarted at least
  `mpp_bridge_failure_restarts` times meanwhile, removes the override,
  restarts kvmd and stops the bridge. The next run starts the unit again and
  puts the menu back when the encoder works.
- MJPEG (ustreamer's JPEG path) and HID (`kvmd-otg`) are separate processes
  and units, nothing of the bridge is in their path; ustreamer publishes raw
  frames only while the bridge reads them.

A fresh host converges in one pull: `pikvm` first (raw sink, kvmd-media, the
menu hidden), then this role (artifact, user, udev rules, unit, encoder test,
override); the kvmd restart that applies the override is a handler at the
end of the run.

No `meta/main.yml` dependency on `pikvm`: `local.yml` applies the roles with
`include_role`, where a dependency does not replace the role's own turn in
the list. Listed in the wrong order, `pikvm` would run twice in one pull (as
the dependency and again from the list), and `remove_roles: [pikvm]` would be
undone silently by a remaining `mpp_bridge`. The role checks for
`kvmd.service` instead and fails with a hint when `pikvm` has not run; the
order is the host configuration's decision.

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `mpp_bridge_version` | `1.0.0` | release of pikvm-mpp-bridge to install |
| `mpp_bridge_url` | `https://git.example.com/me/pikvm-mpp-bridge/releases/download/v{{ mpp_bridge_version }}/mpp-bridge-{{ mpp_bridge_version }}-linux-aarch64.tar.gz` | download URL of the release tarball; the default is a placeholder, the real location is host configuration. The device downloads it with `get_url`: it must be able to resolve the host name (DNS or `/etc/hosts`) and reach it without interactive login (for example a public release of a git forge on the device's network) |
| `mpp_bridge_checksum` | `sha256:…` | sha256 of the tarball, the download refuses any other file; change it together with the version |
| `mpp_bridge_install_dir` | `/opt/mpp-bridge` | symlink to the installed release `/opt/mpp-bridge-<version>-linux-aarch64` (`bin/mpp-bridge`, `lib/librga.so`); the unit starts `bin/mpp-bridge` through it |
| `mpp_bridge_cache_dir` | `/var/cache/mpp-bridge` | download directory, removed after the install |
| `mpp_bridge_lib_dir` | `/usr/local/lib/mpp-bridge` | directory of the failure handler script |
| `mpp_bridge_device` | `/dev/mpp_service` | encoder node; the role installs only where it is a character device |
| `mpp_bridge_rga_device` | `/dev/rga` | 2D engine node; its udev rule is installed only where it exists |
| `mpp_bridge_user` | `mpp-bridge` | service user (system, no login); the udev rules give it `mpp_service`, `rga` and the DMA heaps |
| `mpp_bridge_user_groups` | `kvmd`, `video` | groups of the service user: `kvmd` for the two memsinks, `video` for `/dev/dri/card0` |
| `mpp_bridge_run_group` | `kvmd` | group of the unit process: the H.264 sink object is created with it, so kvmd-media can read it |
| `mpp_bridge_supplementary_groups` | the user groups plus `mpp-bridge` | `SupplementaryGroups=` of the unit: with `Group=` set, systemd takes the groups from here, not from the user database |
| `mpp_bridge_packages` | `libstdc++6` | runtime packages (the bundled librga needs libstdc++) |
| `mpp_bridge_raw_sink_obj` | `kvmd::ustreamer::raw` | raw memsink read by the bridge (`pikvm_raw_sink_obj`) |
| `mpp_bridge_h264_sink_obj` | `kvmd::ustreamer::h264` | H.264 memsink written by the bridge (`pikvm_h264_sink_obj`) |
| `mpp_bridge_bitrate` | `8000` | H.264 bitrate in kbit/s: the encoder (`--bps`) and `h264_bitrate.default` of the Web UI |
| `mpp_bridge_gop` | `30` | frames between IDR frames (1 s at 30 fps): `--gop` and `h264_gop.default` |
| `mpp_bridge_convert` | `auto` | UYVY -> NV12 conversion: `auto` (2D engine, CPU as the fallback), `rga`, `neon` |
| `mpp_bridge_qp_min` | `12` | lowest QP of the rate control |
| `mpp_bridge_qp_max` | `51` | highest QP of the rate control (51 holds the target on noisy content too) |
| `mpp_bridge_override_file` | `/etc/kvmd/override.d/40-mpp-bridge.yaml` | kvmd override that offers Direct H.264 while the encoder works |
| `mpp_bridge_failure_wait` | `30` | seconds the failure handler waits before it judges a crash loop |
| `mpp_bridge_failure_restarts` | `3` | restarts within that window that count as a crash loop |

## What it does

1. Skips everything (and removes the override) when `mpp_bridge_device` is
   not a character device; refuses to run without `kvmd.service`.
2. Creates the system user and group `mpp-bridge`.
3. Downloads the release into `mpp_bridge_cache_dir` against the checksum,
   unpacks it next to `mpp_bridge_install_dir`, points the symlink at it and
   removes the previous release; nothing happens again while
   `mpp-bridge --version` reports `mpp_bridge_version`. When the device
   cannot resolve or reach the host of `mpp_bridge_url`, the role stops
   with a message naming the URL and the error, and the run ends in the
   warning below (the bridge is stopped, Direct H.264 is not offered).
4. Installs `/etc/udev/rules.d/99-mpp-bridge.rules` (`mpp_service`, `rga`,
   `SUBSYSTEM=="dma_heap"`, group `mpp-bridge`, mode 0660; 0600 root:root
   by default on vendor kernels) and triggers the rules.
5. Installs `mpp-bridge.service` (user `mpp-bridge`, group `kvmd`) and
   `mpp-bridge-off.service` with its script.
6. Tests the encoder with the user, group and supplementary groups of the
   unit (a transient `systemd-run` unit, so the test sees the same device
   permissions as the service), starts the unit and verifies it stays up and
   creates the H.264 sink; a failure ends in the warning above.
7. Writes the kvmd override (`pikvm_h264_enabled: true` required for the
   Web UI) and restarts kvmd when it changed.

## Validated

Radxa Zero 3 (RK3566, Armbian 26.11.7, vendor kernel 6.1) with release
v1.0.0, built in CI and downloaded anonymously from the forge: checksum,
`mpp-bridge --version`, `enc --convert=rga` and `--convert=auto` convert on
the 2D engine (RGA2-Enhance) with no error or software frame, a 20 s live
run against the real ustreamer raw sink delivered 597 frames at 30.1 fps
(Constrained Baseline, level 4.0, 1920x1080, encoder latency p50 12.8 ms,
key frame request answered in 43 ms on average), decoded without errors.
The device resolved the forge through its own DNS, no `/etc/hosts` entry is
needed. Check it with `getent ahosts <host>`: `resolvectl query` also tries
the canonical name of such a record over LLMNR and may report an error
although the name resolves.

The artifact needs glibc 2.38 symbols and libstdc++ (the bundled librga):
Debian trixie / Ubuntu 24.04 or newer, older distributions cannot load it.

## Dependencies

None declared. `pikvm` must run before this role and `pikvm_h264_enabled`
must be true for the Web UI (see the contract above). Removal
(`remove_roles`) stops and removes both units, the override (kvmd restarts
without Direct H.264), the sink object, the udev rules, the installed
releases and the user.
