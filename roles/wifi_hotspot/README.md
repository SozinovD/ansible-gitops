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
- Captive portal port: phones and laptops only open the portal by themselves
  when it answers on port 80 (`wifi_hotspot_portal_port`). When something
  else on the host already listens on that port (the Web UI of the `pikvm`
  role, for example), the portal is started on
  `wifi_hotspot_portal_port_fallback` (8080) and the unit
  `wifi-hotspot-portal-redirect.service` redirects the TCP connections to
  `wifi_hotspot_ap_ip` port 80 to it (iptables `nat`/`PREROUTING`, so the
  clients still get the portal on port 80). The redirect is limited to the
  AP address: port 80 of the client mode uplink (the LAN address of the
  same interface) is not affected. When the port becomes free again the unit
  is removed and the portal returns to port 80. List `wifi_hotspot` after the
  role that owns port 80 in `extra_roles`, so the check sees it on the first
  run.
- Known networks are stored in `wifi_hotspot_data_dir`
  (bind-mounted to `/data` in the container).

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
| `wifi_hotspot_ap_ip` | `192.168.4.1` | AP address, also the address of the captive portal |
| `wifi_hotspot_portal_port` | `80` | captive portal port (the automatic detection of the clients needs 80) |
| `wifi_hotspot_portal_port_fallback` | `8080` | portal port when `wifi_hotspot_portal_port` is taken on the host; port 80 is then redirected to it |
| `wifi_hotspot_data_dir` | `/var/lib/wifi-hotspot` | persistent state (known networks) |
| `wifi_hotspot_env` | `{}` | extra service environment (`AP_IP` and `PORTAL_PORT` come from the variables above) |

## Dependencies

- `docker` (iptables is installed by the role)

## Removal

List the role in `remove_roles` in `/etc/ansible-gitops/roles.yml` (see root
README "Local roles"). Containers are stopped, `wifi_hotspot_compose_dir` is
removed, the port redirect unit is deleted and the interface is returned to
NetworkManager (the
unmanaged-devices conf is deleted and NetworkManager restarted);
`wifi_hotspot_data_dir` is kept.
