#!/bin/sh
# Build the patched tc358743 module (this directory holds the full patched source) against
# the running kernel's headers and install it over the distro module (original kept as .orig).
# Patch vs upstream v6.1 (see tc358743.patch):
#  - YUV422 media bus code UYVY8_2X8 instead of UYVY8_1X16, and it is the default (not RGB888):
#    Rockchip's ISP only knows UYVY8_2X8 and rejects the sensor at notifier completion otherwise.
#  - entity function MEDIA_ENT_F_CAM_SENSOR and a V4L2_CID_PIXEL_RATE control:
#    Rockchip's ISP pipeline open requires both on the "sensor" subdev.
set -e
cd "$(dirname "$0")"
[ -f tc358743.c ] && [ -f tc358743_regs.h ] || { echo "patched sources missing"; exit 1; }
grep -q "mbus_fmt_code = MEDIA_BUS_FMT_UYVY8_2X8" tc358743.c
grep -q "MEDIA_ENT_F_CAM_SENSOR" tc358743.c
grep -q "V4L2_CID_LINK_FREQ" tc358743.c
KVER="$(uname -r)"
make -C "/lib/modules/$KVER/build" M="$PWD" modules
if [ "$(id -u)" -eq 0 ]; then
  D="/lib/modules/$KVER/kernel/drivers/media/i2c"
  [ -f "$D/tc358743.ko.orig" ] || cp -a "$D/tc358743.ko" "$D/tc358743.ko.orig"
  install -m 644 tc358743.ko "$D/tc358743.ko"
  depmod -a "$KVER"
  sync
  echo "installed $D/tc358743.ko (original kept as tc358743.ko.orig)"
fi
