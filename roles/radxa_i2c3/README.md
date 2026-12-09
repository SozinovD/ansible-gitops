# radxa_i2c3

Enables the i2c3 controller on the 40-pin header (pins 3/5, the Raspberry Pi
I2C position) of Radxa Zero 3W / 3E running Armbian, via the
`rk3568-i2c3-m0` device tree overlay.

## Why

On Armbian vendor kernels the Zero 3 device tree routes i2c3 to the m1 pin
group, where the onboard fusb302 USB-C controller sits. Any device attached
to header pins 3/5 (PiSugar 3, sensors, RTCs) is therefore invisible on the
bus until the overlay moves i2c3 to the m0 group:

- without the overlay: `/dev/i2c-3` works, but only fusb302 (0x22) answers;
- with the overlay: pins 3/5 carry i2c3, PiSugar answers at 0x57.

Side effect: the overlay only reroutes the i2c3 pins to the header, the
fusb302 USB-C controller stays declared on i2c3 at 0x22 but is no longer
reachable, so USB-C role detection stops working (power input and the
USB-C 2 host port are not affected). This makes the role incompatible with
`pikvm`, whose HID gadget uses the USB-C OTG port: `local.yml` refuses to
run when both roles are in `extra_roles` in any order, before anything is
changed, so keep only the one you need. The check does not depend on
`pikvm_hid_enabled`: HID can be switched on later with one line in
`roles.yml`, so the pair is refused even while HID is off. For new I2C
devices prefer pins
27/28 (i2c4, `rk3568-i2c4-m0` overlay) which has no such conflict.

## What it does

- Detects Radxa Zero 3 on Armbian by the `fdtfile` entry in
  `/boot/armbianEnv.txt`; silently skips other boards.
- Verifies the overlay file exists in `/boot/dtb/rockchip/overlay/`.
- Rewrites the `overlays=` line as a space separated list: the overlay is
  added, other entries (space or comma separated) are preserved as is, so
  the line stays compatible with `csi_hdmi_in`, which manages the same
  line.
- Reboots the device once when the line changes
  (disable with `radxa_i2c3_reboot: false`).

Run it before `pisugar` on Radxa Zero 3 hosts.

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `radxa_i2c3_overlay` | `rk3568-i2c3-m0` | overlay appended to `overlays=` |
| `radxa_i2c3_overlay_dir` | `/boot/dtb/rockchip/overlay` | directory with `.dtbo` files |
| `radxa_i2c3_env_file` | `/boot/armbianEnv.txt` | Armbian u-boot environment file |
| `radxa_i2c3_reboot` | `true` | reboot once after changing the overlays line |

## Dependencies

None.
