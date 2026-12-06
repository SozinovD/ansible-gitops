# proxmox_arm

[Proxmox VE 9 for arm64](https://forum.proxmox.com/threads/proxmox-virtual-environment-now-available-for-64-bit-arm-arm64.185527/)
installed on top of Raspberry Pi OS / Armbian Trixie (Debian 13, arm64) with
the official `pve-no-subscription` repository — the Debian install procedure
from the [Proxmox wiki](https://pve.proxmox.com/wiki/Install_Proxmox_VE_on_Debian_13_Trixie),
adapted for arm64 hosts that boot through a device tree and vendor firmware
instead of UEFI (Raspberry Pi, Radxa and other boards).

## What it does

- Requires Debian 13 on arm64 (`Raspbian` 13 or `Armbian`/Debian 13); on other
  hosts the role fails with a message, Proxmox publishes arm64 packages for
  `trixie` only.
- Installs the Proxmox signing key (sha256-checked) and the deb822 apt
  repository `pve-no-subscription`, then `proxmox-ve`, `postfix` (preseeded
  as *Local only* or a relay host), `open-iscsi` and `chrony`; `os-prober`
  is removed.
- Keeps the board kernel: such hosts boot through the device tree and vendor
  firmware (U-Boot, Raspberry Pi firmware), not UEFI/ACPI, so the Proxmox
  kernel is never booted. `proxmox-ve` hard-depends on
  `proxmox-default-kernel`, so that kernel is installed to `/boot` as a
  dependency and simply stays unused — do not remove the board kernel.
  Armbian's `update-initramfs` hook (`/etc/initramfs/post-update.d/99-uboot`)
  re-points `/boot/uInitrd` at every initramfs it generates, so installing
  the Proxmox kernel would make its initramfs the boot one and the board
  would not boot (`Image` = board kernel, `uInitrd` = Proxmox kernel). The
  role re-points `/boot/uInitrd` at the running board kernel and installs a
  guard hook (`zz-proxmox-arm-uinitrd`) that keeps it on the kernel
  `/boot/Image` refers to after any later `update-initramfs` run.
- Makes the hostname resolve to a non-loopback IP **before** the packages are
  installed (`/etc/hosts` entry `proxmox_arm_node_ip` → FQDN + hostname, the
  `127.0.1.1` entry removed; cloud-init, when present, is told to stop managing
  the file) — `pve-cluster` (`pmxcfs`) starts from the package postinst and
  refuses to start without it. Afterwards `pve-cluster` is started and the
  PVE services that failed without it are restarted; a later change of the
  node IP restarts `pveproxy`/`pvedaemon`.
- Disables the `pve-enterprise` (and `ceph`) repositories that `pve-manager`
  adds unless `proxmox_arm_enterprise_repo: true`: without a subscription
  they only produce 401 errors on `apt update`.
- Stops `systemd-timesyncd` when `chrony` is in the package list and the unit
  exists (Armbian ships chrony without it).
- Disables the systemd watchdog (`RuntimeWatchdogSec=0`), Proxmox runs its
  own (`watchdog-mux`).
- Optionally converts networking to `ifupdown2` with a `vmbr0` bridge — see
  below.
- Schedules a reboot one minute after the first installation
  (`shutdown -r +1`, `proxmox_arm_reboot`) so that the running play finishes
  and a bad boot configuration shows up immediately instead of at the next
  power cycle; `ansible.builtin.reboot` cannot be used here because
  ansible-pull runs with the local connection. Cancel with `shutdown -c`.
- Warns when `/dev/kvm` is missing (VMs then run under TCG emulation) and
  when AppArmor is disabled by the board kernel (LXC containers may fail
  to start).

## Network bridge

Proxmox manages `/etc/network/interfaces` through `ifupdown2`; Raspberry
Pi OS and Armbian ship NetworkManager instead. The role converts the host
only when `proxmox_arm_bridge_ports` is set:

1. installs `ifupdown2`, renders `/etc/network/interfaces` with every port
   as `manual` and `vmbr0` as a static bridge carrying the node IP, and
   validates it with `ifquery -a` before touching anything. The `ifupdown2`
   postinst leaves a normalized copy of the pre-bridge config as
   `/etc/network/interfaces.new`, and `pvenetcommit.service` moves it over
   `/etc/network/interfaces` on the next boot, so the role deletes that
   pending file;
2. removes the network manager the image shipped with: purges
   `network-manager` (Raspberry Pi OS — its connection profiles, including
   Wi-Fi ones, are deleted; `raspi-config` does not depend on it and keeps
   working), stops, disables and masks `systemd-networkd` with its socket
   and `systemd-networkd-wait-online` (Armbian — netplan renders networkd
   configs, so the netplan files stay but have no effect and a netplan
   Wi-Fi link goes down), then flushes the addresses they left on the
   bridge ports;
3. writes `proxmox_arm_dns` to `/etc/resolv.conf` as a plain file (replacing
   a `systemd-resolved` or NetworkManager symlink, nothing else rewrites it
   afterwards);
4. enables `networking.service` and applies the configuration with
   `ifreload -a` (whenever the file, the network manager or networkd changed,
   or `vmbr0` does not carry its address yet, e.g. after an interrupted
   run), then checks that `vmbr0` carries `proxmox_arm_bridge_address`.
   A drop-in makes `networking.service` wait at boot until every bridge port
   shows up in `/sys/class/net` (up to `proxmox_arm_bridge_port_wait`
   seconds): on Armbian udev renames the Ethernet port to its final name
   (`eth0` → `end0`) late, while ifupdown2 has no hotplug and a missing port
   would leave the bridge unconfigured.

The IP moves from the port to the bridge during the run, so the host is
briefly unreachable over the network while the role executes. ansible-pull
runs the playbook with `-c local`, so scheduled runs are not affected; a
manual `ansible-playbook` over SSH stops with "unreachable" in the middle
of step 4 — use `-c local` on the device (or the console) for the first run.
A wrong port name is refused before any change (ports are checked against
`/sys/class/net`), and so is a wireless port: a client-mode Wi-Fi link cannot
pass bridged frames, so a Wi-Fi-only node keeps its host networking and gets
no bridge (give VMs network through a routed/NAT setup instead). Leave
`proxmox_arm_bridge_ports` empty to keep host networking as is and create
the bridge later in the web UI.

## Configuration

```yaml
extra_roles:
  - common
  - proxmox_arm

proxmox_arm_bridge_ports: [eth0]
proxmox_arm_bridge_address: 192.168.1.10/24
proxmox_arm_bridge_gateway: 192.168.1.1
proxmox_arm_dns:
  - 192.168.1.1
```

The same address the host has today keeps SSH and the web UI reachable
without DNS changes. `proxmox_arm_node_ip` defaults to the bridge address
(without the bridge: to the address of the default route) — set it
explicitly if the default route goes through a VPN.

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `proxmox_arm_repo_url` | `https://download.proxmox.com/debian/pve` | Proxmox VE apt repository |
| `proxmox_arm_repo_suite` | `trixie` | repository suite |
| `proxmox_arm_repo_components` | `pve-no-subscription` | repository component |
| `proxmox_arm_enterprise_repo` | `false` | keep the `pve-enterprise`/`ceph` repositories `pve-manager` adds enabled (needs a subscription) |
| `proxmox_arm_repo_file` | `/etc/apt/sources.list.d/pve-install-repo.sources` | deb822 repository file |
| `proxmox_arm_keyring_url` | `https://enterprise.proxmox.com/debian/proxmox-archive-keyring-trixie.gpg` | signing key download |
| `proxmox_arm_keyring_file` | `/usr/share/keyrings/proxmox-archive-keyring-trixie.gpg` | signing key path used by `Signed-By` (kept separate from the file owned by the `proxmox-archive-keyring` package) |
| `proxmox_arm_keyring_sha256` | `136673be…6e45` | expected sha256 of the key (from the wiki) |
| `proxmox_arm_packages` | proxmox-ve, postfix, open-iscsi, chrony | packages installed by the role |
| `proxmox_arm_remove_packages` | os-prober | packages removed (scans VM disks for dual-boot entries) |
| `proxmox_arm_postfix_mailer_type` | `Local only` | debconf `postfix/main_mailer_type`: `Local only`, `Satellite system`, `Internet Site`, … |
| `proxmox_arm_postfix_relayhost` | empty | debconf `postfix/relayhost`, used with `Satellite system` |
| `proxmox_arm_node_ip` | bridge address or default-route address | IP the hostname must resolve to |
| `proxmox_arm_bridge_name` | `vmbr0` | bridge name |
| `proxmox_arm_bridge_ports` | `[]` | bridge ports (e.g. `[eth0]`); empty = leave host networking untouched |
| `proxmox_arm_bridge_port_wait` | `30` | seconds `networking.service` waits at boot for each bridge port to appear |
| `proxmox_arm_bridge_address` | empty | bridge address in CIDR notation, required with ports |
| `proxmox_arm_bridge_gateway` | empty | default gateway, required with ports |
| `proxmox_arm_dns` | `[]` | nameservers for `/etc/resolv.conf`, required with ports |
| `proxmox_arm_interfaces_file` | `/etc/network/interfaces` | ifupdown2 configuration file |
| `proxmox_arm_resolv_conf` | `/etc/resolv.conf` | DNS configuration file |
| `proxmox_arm_watchdog_dropin` | `/etc/systemd/system.conf.d/99-no-watchdog.conf` | systemd manager drop-in disabling the watchdog |
| `proxmox_arm_reboot` | `true` | schedule a reboot (`shutdown -r +1`) one minute after the first installation |

## Hardware notes

- RAM: Proxmox services take about 500 MB; 4 GB boards are the practical
  minimum for VMs, 8 GB is comfortable. Keep ≥ 4 GB free on the root
  filesystem for the packages and the unused Proxmox kernel.
- KVM: Raspberry Pi 5 needs `dtparam=kvm=on` in `/boot/firmware/config.txt`
  (the role warns when `/dev/kvm` is missing). Without it VMs run emulated
  (slow), LXC containers are unaffected. Most Rockchip/Allwinner boards
  have no KVM at all.
- VMs boot through UEFI only (AAVMF/OVMF), use arm64 ISOs or cloud images
  (`Debian`, `Ubuntu`, `Fedora`, Alpine …).
- The role is for Lite/server images without a desktop: purging
  `network-manager` on a desktop image removes the network applet.

## Checks

```bash
pveversion
systemctl --failed
journalctl -u pveproxy -u pve-cluster -n 20 --no-pager
ifquery -a
ip -o -4 addr show dev vmbr0
readlink -f /boot/uInitrd
ls -l /dev/kvm
cat /sys/module/apparmor/parameters/enabled
```

Web UI: `https://<node ip>:8006`, realm PAM, user `root` (or the local
user added with `pveum user add <user>@pam && pveum acl modify / --users
<user>@pam --roles Administrator`).

Without a subscription `apt update` prints the `pve-apt-hook` notice about
the enterprise repository; it is informational — the repository itself is
disabled by the role.

## Removal

The role has no `tasks/remove.yml`: Proxmox VE cannot be uninstalled from a
running Debian, and dropping `vmbr0` would take the host off the network.
Listing it in `remove_roles` only stops applying the role (with a warning),
everything stays as configured; to get rid of Proxmox, reflash the OS.

## Dependencies

None. Add it after `common`; it does not need the `docker` role.
