# wifi_hotspot

[sbc-wifi-hotspot](https://github.com/SozinovD/sbc-wifi-hotspot) image in docker:
connects to known Wi-Fi networks and, when none are around (or there is no
internet), raises an access point with a captive portal to pick a network and
enter the password. Works on any Linux host with a Wi-Fi adapter.

## What it does

- Deploys the service from [templates/docker-compose.yml.j2](templates/docker-compose.yml.j2)
  with `network_mode: host` and `NET_ADMIN`/`NET_RAW` capabilities.
- If NetworkManager is present (checked by its daemon binary: on Armbian
  the board package ships `/etc/NetworkManager/conf.d` without
  NetworkManager), excludes `wifi_hotspot_interface` from its
  control via a drop-in in `/etc/NetworkManager/conf.d/` and restarts it before
  starting the container. The role does not manage netplan: on a host with
  netplan/systemd-networkd (Armbian) comment the `wifis:` entry of the
  interface out yourself and run `sudo netplan apply`, otherwise two
  supplicants fight over the interface.
- Captive portal port: when `wifi_hotspot_portal_port` (80) is free, the
  portal answers on port 80 and phones and laptops open it by themselves
  (captive portal detection). When something else on the host already
  listens on that port (the Web UI of the `pikvm` role, for example), the
  role starts the portal on `wifi_hotspot_portal_port_fallback` (8080)
  instead and leaves port 80 to that service: the clients get that service
  on port 80 (the automatic detection leads there, not to the hotspot page),
  so open the portal by hand at `http://<wifi_hotspot_ap_ip>:8080`. When
  the port becomes free again the portal returns to port 80. List
  `wifi_hotspot` after the role that owns port 80 in `extra_roles`, so the
  check sees it on the first run.
- Known networks are stored in `wifi_hotspot_data_dir`
  (bind-mounted to `/data` in the container).
- Validated on a Radxa Zero 3W (Armbian, AIC8800D80 with the vendor
  `aicwf_sdio` driver, `WIFI_COUNTRY: RU`) next to the `pikvm` Web UI on
  port 80: the AP comes up on channel 6, a client gets an address from
  192.168.4.2-150, the kvmd redirect answers on port 80 and the portal
  on 8080; with the Web UI stopped the portal moves to port 80 and back.

## Variables

Settings in `host_vars/<hostname>.yml`:

```yaml
wifi_hotspot_interface: wlan0
wifi_hotspot_ap_ssid: my-hotspot
wifi_hotspot_ap_passphrase: change-me   # or put it in /etc/ansible-gitops/vars.yml
wifi_hotspot_env:                # any other service variables
  WIFI_COUNTRY: "RU"             # a real ISO 3166 code, see below
  AP_CHANNEL: "6"
  MONITOR_INTERVAL: "30"
```

`WIFI_COUNTRY` has to be set: the service default `00` is rejected by
the hostapd 2.10 of the image (Debian trixie, `Invalid country_code
'00'`), the container then retries every 5 s and never raises the AP.
Check `sudo docker logs wifi-hotspot` after the first deployment.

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
| `wifi_hotspot_portal_port_fallback` | `8080` | portal page port when `wifi_hotspot_portal_port` is taken on the host (then open `http://<wifi_hotspot_ap_ip>:8080` by hand) |
| `wifi_hotspot_data_dir` | `/var/lib/wifi-hotspot` | persistent state (known networks) |
| `wifi_hotspot_env` | `{}` | extra service environment (`AP_IP` and `PORTAL_PORT` come from the variables above) |

## Dependencies

- `docker`

## Removal

List the role in `remove_roles` in `/etc/ansible-gitops/roles.yml` (see root
README "Local roles"). Containers are stopped, `wifi_hotspot_compose_dir` is
removed and the interface is returned to NetworkManager (the
unmanaged-devices conf is deleted and NetworkManager restarted);
`wifi_hotspot_data_dir` is kept.
