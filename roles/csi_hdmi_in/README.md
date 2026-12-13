# csi_hdmi_in

Working setup for a Toshiba TC358743/748/749 HDMI-to-CSI adapter
(Waveshare-compatible board) on Radxa Zero 3W / 3E with Armbian and the
vendor kernel (`*-vendor-rk35xx`): stable 1920x1080p30 capture through the
SoC ISP (`/dev/video0`, NV12).

## Why

Five things are broken with the stock Armbian image, see the kit README for
the full story:

- the camera I2C bus is I2C2_M1 without external pull-ups: at 100 kHz every
  read returns garbage, so the overlay runs it at 10 kHz with SoC pull-ups;
- the adapter crystal is 27 MHz, not the 26 MHz the stock driver assumes;
- Rockchip's built-in `tc35874x` driver writes 16/32-bit registers
  byte-swapped and leaves the CSI TX unconfigured, so it is kept out of the
  way with `initcall_blacklist=` and the upstream `tc358743` module is used
  instead;
- the ISP and rkcif drop async subdevs that are not ready at the end of
  kernel init, so their `*_clr_unready_dev` late initcalls are blacklisted
  too;
- the ISP/dphy need Rockchip sensor conventions the upstream module lacks
  (`UYVY8_2X8` bus code, `MEDIA_ENT_F_CAM_SENSOR`, `V4L2_CID_PIXEL_RATE`,
  `V4L2_CID_LINK_FREQ`): the module is built out of tree from the patched
  sources in `files/tc358743-patched/`.

## What it does

- Detects the board by `fdtfile=` in `/boot/armbianEnv.txt`
  (`rk3566-radxa-zero3`) and the kernel suffix; other hosts are skipped.
- Installs `device-tree-compiler`, `v4l-utils`, `i2c-tools`, kernel headers
  (`linux-headers-vendor-rk35xx`) and build tools.
- Compiles `radxa-zero3-tc358743.dts` into
  `/boot/dtb/rockchip/overlay/radxa-zero3-tc358743.dtbo`, checks it applies
  to the board dtb (`fdtoverlay`) before installing. The dts is the
  known-good source from the kit: I2C2_M1 at 10 kHz with pull-ups, the
  bridge at 0x0f with a 27 MHz refclk, 2 CSI lanes on `rockchip-csi2-dphy0`
  and `link-frequencies = <297000000>` (do not remove it).
- Manages the `overlays=` line as a space separated list: the role's
  overlays are added, other entries are kept, `overlays=` is parsed by
  spaces and commas (so the output of `radxa_i2c3` is understood).
- Adds `initcall_blacklist=tc35874x_driver_init,rkisp_clr_unready_dev,rkcif_clr_unready_dev`
  to `extraargs=` (merged into an existing `initcall_blacklist=` entry).
- Builds the patched upstream `tc358743` module against the running
  kernel's headers and installs it over the distro module (the original is
  kept as `tc358743.ko.orig`); rebuilt automatically after a kernel update
  and whenever the installed module no longer matches the stamp checksum
  (e.g. the kernel package was reinstalled over it).
  `tc358743` is loaded at boot via `/etc/modules-load.d/hdmi-in.conf`.
- Generates the sink EDID with `make_edid.py` (`csi_hdmi_in_edid_vics`:
  1080p30 preferred, VIC 34 and 4, RGB only, Rec.709/sRGB chromaticity)
  and installs `hdmi-in.service` that loads it into the bridge at boot
  (`hdmi-in-setup.sh`). With the default VICs the generated EDID is
  byte-identical to the one verified on the board (256 bytes, md5
  `d09cac61857e7548a51b5567b33dd1c5`). The service is ordered after
  `systemd-modules-load.service`, not after `multi-user.target`: a unit
  wanted by `multi-user.target` but ordered after it forms an ordering
  cycle with any service that `multi-user.target` waits for and that is
  ordered after `hdmi-in.service` (`pikvm` does this for `kvmd`), and
  systemd then drops the `hdmi-in.service` start job. The script waits
  up to 30 seconds for the deferred probe of the bridge to register
  the subdev.
- Installs the kit capture helpers in `/opt/csi_hdmi-in/`:
  `hdmi-in-capture.sh [count] [prefix] [--no-convert]` configures the
  rkisp pipeline for the detected HDMI mode (DV timings, UYVY8_2X8 formats,
  full ISP crop and the full mainpath `dcrop`) and grabs NV12 frames,
  `nv12topng.py` converts them to PNG.
- Before the first reboot with a changed boot config the original
  `armbianEnv.txt` is saved as `armbianEnv.txt.bak-hdmi-in` and
  `hdmi-in-failsafe.timer` is armed: 3 minutes after the next boot without
  network it restores the backup and reboots; after a good boot it disarms
  itself. `tasks/failsafe.yml` (the arming steps) is also included by the
  `pikvm` role for the reboot after its OTG overlay change.

The role reboots the host once when the boot config changes
(`csi_hdmi_in_reboot: false` to reboot yourself; the failsafe stays armed
for that reboot). `ansible.builtin.reboot` refuses a local connection, so
under ansible-pull (`-c local`) the role schedules `shutdown -r +1`
instead and the run finishes before the board goes down; over SSH it
waits for the host to come back.

## Colour

The first EDID of the kit carried garbage chromaticity coordinates in its
base block (white point deep red, a grey-blue "blue"). macOS builds the
display colour profile from the EDID and colour-manages the desktop into
it, so the *source* sent orange RGB for neutral content (white text as
YUV ~(145, 63, 178)) and the bridge decoded it faithfully: on every mode
the source negotiated from that EDID, grey came out deep orange. The one
mode the Mac chose without reading the EDID (1080p60 CVT-RB) was neutral,
which was the clue. Neither the bridge decoder nor its registers were at
fault.

`make_edid.py` now writes Rec.709/sRGB primaries and a D65 white point
(byte 20 `0xA2`: digital, 8 bpc, HDMI-a); with it the same source at
1080p30 sends neutral colour (98.9 % of bright pixels neutral). This role
deploys that script, so the EDID it loads at boot is the corrected one.
Any source that colour-manages from the EDID shows the same class of
cast; a source that ignores the chromaticity never did. The software
`--fix` colour "plaster" is gone from `nv12topng.py`: it was measured on
the orange frames and would tint a correct one.

Residual (closed): white kept a slight warm cast (U ~120 instead of 128,
blue ~7 % low) with the Mac source on its dock; the same board with a
direct HDMI source (NanoPi M4V2, 1080p30, no dock) captures white as
(235,128,128) and black as (16,128,128) against an X screenshot of the
source, U/V bias 0.0 over the grey axis, so the cast came from the
dock/HDMI path of that source, not from the bridge or the ISP. Nothing
is corrected in software.

## Known limitations

- 2-lane bridge: up to 1080p30 / 720p60, no 1080p60.
- No colour cast with a direct HDMI source (measured against the source
  screenshot); sources behind a dock showed a warm cast, see "Colour"
  above.
- Do not poke FIFOCTL/CONFCTL of the chip by hand after the driver init:
  leftover writes caused "tiled" frames until the next reboot.
- The board is on Wi-Fi: a bad overlay means serial console only, hence
  the failsafe.

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `csi_hdmi_in_install_dir` | `/opt/csi_hdmi-in` | scripts, EDID and module sources |
| `csi_hdmi_in_overlay` | `radxa-zero3-tc358743` | overlay name (dts/dtbo) |
| `csi_hdmi_in_overlays` | `[rk3568-i2c2-m1, radxa-zero3-tc358743]` | overlays the bridge needs, added to `overlays=` |
| `csi_hdmi_in_extra_overlays` | `[]` | more overlays to add, e.g. `rk3568-i2c3-m0` |
| `csi_hdmi_in_overlays_dir` | `/boot/dtb/rockchip/overlay` | directory for `.dtbo` |
| `csi_hdmi_in_env_file` | `/boot/armbianEnv.txt` | Armbian u-boot environment |
| `csi_hdmi_in_env_backup` | `<env_file>.bak-hdmi-in` | pre-install copy for the failsafe |
| `csi_hdmi_in_fdtfile` | `rk3566-radxa-zero3` | board detection and base dtb name |
| `csi_hdmi_in_kernel_pattern` | `-vendor-rk35xx$` | regex the kernel release must match |
| `csi_hdmi_in_initcall_blacklist` | `tc35874x_driver_init`, `rkisp_clr_unready_dev`, `rkcif_clr_unready_dev` | initcalls blacklisted via `extraargs=` |
| `csi_hdmi_in_edid_vics` | `34,4` | CEA VICs in the generated EDID; the default reproduces the EDID verified on the board |
| `csi_hdmi_in_packages` | cpp, device-tree-compiler, i2c-tools, python3, v4l-utils | runtime packages |
| `csi_hdmi_in_headers_package` | `linux-headers-vendor-rk35xx` | kernel headers meta package |
| `csi_hdmi_in_build_packages` | bc, bison, build-essential, flex | module build tools |
| `csi_hdmi_in_reboot` | `true` | reboot once after the boot config changed |
| `csi_hdmi_in_failsafe` | `true` | arm the boot config failsafe |
| `csi_hdmi_in_failsafe_delay` | `3min` | failsafe delay after boot |

## Dependencies

None. Add `radxa_i2c3` or `rk3568-i2c3-m0` in `csi_hdmi_in_extra_overlays`
when the PiSugar or another header I2C device shares the board. Run the
role before `pikvm`.
