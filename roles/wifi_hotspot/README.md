# wifi_hotspot

[sbc-wifi-hotspot](https://github.com/SozinovD/sbc-wifi-hotspot) image in docker:
connects to known Wi-Fi networks and, when none are around (or there is no
internet), raises an access point with a captive portal to pick a network and
enter the password. Works on any Linux host with a Wi-Fi adapter.

## What it does

- Deploys the service from [templates/docker-compose.yml.j2](templates/docker-compose.yml.j2)
  with `network_mode: host` and `NET_ADMIN`/`NET_RAW` capabilities.
- If NetworkManager is present, excludes `wifi_hotspot_interface` from its
  control via a drop-in in `/etc/NetworkManager/conf.d/` and restarts it before
  starting the container.
- Known networks are stored in `wifi_hotspot_data_dir`
  (bind-mounted to `/data` in the container).
- On hosts set up before the rename, stops and removes the former
  `sbc-wifi-hotspot` compose project and NetworkManager drop-in; the former
  data directory `/var/lib/sbc-wifi-hotspot` is left in place, known networks
  are entered again through the captive portal.

## Variables

Settings in `host_vars/<hostname>.yml`:

```yaml
wifi_hotspot_interface: wlan0
wifi_hotspot_ap_ssid: my-hotspot
wifi_hotspot_ap_passphrase: change-me   # or put it in /etc/ansible-gitops/vars.yml
wifi_hotspot_env:                # any other service variables
  AP_CHANNEL: "6"
  MONITOR_INTERVAL: "30"
```

| Variable | Default | Description |
| --- | --- | --- |
| `wifi_hotspot_image` | `ghcr.io/sozinovd/sbc-wifi-hotspot:latest` | image |
| `wifi_hotspot_compose_dir` | `/opt/wifi-hotspot` | compose project directory |
| `wifi_hotspot_container_name` | `wifi-hotspot` | container name |
| `wifi_hotspot_restart_policy` | `unless-stopped` | container restart policy |
| `wifi_hotspot_interface` | `wlan0` | managed wireless interface |
| `wifi_hotspot_ap_ssid` | `Hotspot` | hotspot SSID |
| `wifi_hotspot_ap_passphrase` | `hotspot` | hotspot password (device-local: vars.yml) |
| `wifi_hotspot_data_dir` | `/var/lib/wifi-hotspot` | persistent state (known networks) |
| `wifi_hotspot_env` | `{}` | extra service environment |

## Dependencies

- `docker`

## Removal

List the role in `remove_roles` in `/etc/ansible-gitops/roles.yml` (see root
README "Local roles"). Containers are stopped, `wifi_hotspot_compose_dir` is
removed and the interface is returned to NetworkManager (the
unmanaged-devices conf is deleted and NetworkManager restarted);
`wifi_hotspot_data_dir` is kept.
