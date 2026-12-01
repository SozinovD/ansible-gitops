# amnezia_server

[AmneziaWG](https://docs.amnezia.org/documentation/amnezia-wg/) (Amnezia VPN)
server in docker: the role generates the server and peer configs itself and
runs them with the first ready-made image that works on the device.

## What it does

- Generates a server key pair, a key pair and a preshared key per peer and a
  random AmneziaWG 2.0 parameter set on the first run, and keeps everything in
  `amnezia_server_data_dir/state.yml`, so configs handed out to peers keep
  working across runs. Keys are generated with `awg` from the pulled image.
- Renders `confs/wg0.conf` (NAT included) and one client config per peer in
  `peers/<name>.conf` from [templates/wg0.conf.j2](templates/wg0.conf.j2) and
  [templates/peer.conf.j2](templates/peer.conf.j2); the file name is the
  tunnel interface name.
- Walks `amnezia_server_images` in order: pulls the image, starts it from
  [templates/docker-compose.yml.j2](templates/docker-compose.yml.j2) with
  `confs/` mounted read-only into the image's `conf_dir` and waits up to
  `amnezia_server_wait` seconds for the interface, recreates the container
  once and waits again if it did not. The first image that pulls and comes up
  wins. An image without a manifest for this CPU, or one
  whose tunnel does not come up, is logged together with the container logs,
  stopped, and the next one is tried; when none works, every error is printed
  and the role fails.
- Restarts the container when `wg0.conf` changes (a peer was added or
  removed).
- If `/dev/net/tun` is missing, loads the `tun` kernel module and persists it
  in `/etc/modules-load.d/amnezia-server-tun.conf`.
- With `network_mode: host` Docker rejects `sysctls`, so the role puts
  `net.ipv4.ip_forward = 1` into `/etc/sysctl.d/90-amnezia-server.conf` and
  applies it; in bridge mode forwarding is enabled on the container instead.

Hand a peer its config with `sudo cat /var/lib/amnezia-server/peers/<name>.conf`:
import the file into the AmneziaVPN app or `awg-quick`, or print a QR code for
mobile apps with `qrencode -t ansiutf8 < <name>.conf`.

## Variables

Settings in `host_vars/<hostname>.yml`:

```yaml
amnezia_server_peers: [phone, laptop]     # at least one alphanumeric name
amnezia_server_endpoint: vpn.example.com  # what peers connect to; auto = public IP
```

| Variable | Default | Description |
| --- | --- | --- |
| `amnezia_server_images` | see below | ready-made images to try, in order |
| `amnezia_server_compose_dir` | `/opt/amnezia-server` | compose project directory |
| `amnezia_server_container_name` | `amnezia-server` | container name |
| `amnezia_server_restart_policy` | `unless-stopped` | container restart policy |
| `amnezia_server_network_mode` | `bridge` | `bridge` publishes `amnezia_server_port`; `host` listens on the host directly |
| `amnezia_server_interface` | `wg0` | tunnel interface, also the config file name |
| `amnezia_server_data_dir` | `/var/lib/amnezia-server` | `state.yml`, `confs/` and `peers/` |
| `amnezia_server_peers` | `[]` | peer names, the role fails when the list is empty |
| `amnezia_server_subnet` | `10.13.13.0` | VPN subnet (.1 = server, .2+ = peers) |
| `amnezia_server_port` | `51820` | UDP port |
| `amnezia_server_endpoint` | `auto` | server address in peer configs, `auto` = public IPv4 of the device |
| `amnezia_server_allowed_ips` | `0.0.0.0/0, ::/0` | traffic peers route into the tunnel |
| `amnezia_server_peer_dns` | `1.1.1.1` | `DNS` in peer configs, empty = no line |
| `amnezia_server_mtu` | `1280` | tunnel MTU in server and peer configs, empty = awg-quick default |
| `amnezia_server_keepalive` | `25` | `PersistentKeepalive` seconds, empty = no line |
| `amnezia_server_post_up` | FORWARD and MASQUERADE rules | `PostUp` of the server config |
| `amnezia_server_post_down` | the same rules removed | `PostDown` of the server config |
| `amnezia_server_awg` | `{}` | explicit obfuscation parameters (`Jc`, `S1`-`S4`, `H1`-`H4`, `I1`, ...) instead of random ones |
| `amnezia_server_wait` | `60` | seconds to wait for the tunnel per image |

Appending a peer name gives it the next free tunnel address and new keys;
removing a name deletes its config and keys and drops it from the server,
while the other peers keep their addresses. Obfuscation parameters and keys
are drawn once: `amnezia_server_awg` only matters on the first run, or after
`state.yml` is deleted.

The default `PostUp` masquerades the VPN subnet out of any interface except
the tunnel, which works in both network modes; with `network_mode: host` the
rules land in the host firewall and `ports` is not needed.

## Ready-made images

Each entry is `image` plus `conf_dir`, the directory inside the container
where the image picks up `*.conf` files. All default images are userspace
(`amneziawg-go`), no kernel module is required:

| Image | Platforms | `conf_dir` |
| --- | --- | --- |
| `ghcr.io/ayastrebov/docker-amneziawg:latest` | amd64, arm64 | `/config/wg_confs` |
| `vernette/amneziawg:latest` | amd64, arm64 | `/etc/amnezia/amneziawg` |
| `wiktorbgu/amneziawg-mikrotik:latest` | amd64, arm64, arm/v7, arm/v5 | `/etc/amnezia/amneziawg` |
| `drkivi/amneziawg-for-armv7:latest` | arm/v7 | `/etc/amnezia/amneziawg` |

x86_64 and arm64 devices settle on the first image; on 32-bit ARM (armv7l)
the first two have no manifest and the role falls through to the third. To
pin an image, leave a single entry:

```yaml
amnezia_server_images:
  - image: vernette/amneziawg:latest
    conf_dir: /etc/amnezia/amneziawg
```

## Dependencies

- `docker`

## Removal

List the role in `remove_roles` in `/etc/ansible-gitops/roles.yml` (see root
README "Local roles"). Containers are stopped, `amnezia_server_compose_dir`,
`/etc/modules-load.d/amnezia-server-tun.conf` and
`/etc/sysctl.d/90-amnezia-server.conf` are removed;
`amnezia_server_data_dir` with the keys and configs is kept, delete it to
start over with new keys.
