# amnezia_client

[AmneziaWG](https://docs.amnezia.org/documentation/amnezia-wg/) (Amnezia VPN)
client in docker: brings up the peer config from `amnezia_client_config` with
the first ready-made image that works on the device.

## What it does

- Deploys the peer config to `confs/<interface>.conf` under
  `amnezia_client_data_dir` (mode 0600); the file name is the tunnel
  interface name. CRLF line endings are normalized and `DNS =` lines are
  dropped by default (`amnezia_client_drop_dns`): inside docker `openresolv`
  cannot take over `/etc/resolv.conf`, and most images tear the tunnel down
  when the config asks for DNS.
- Walks `amnezia_client_images` in order: pulls the image, starts it from
  [templates/docker-compose.yml.j2](templates/docker-compose.yml.j2) with
  `confs/` mounted read-only into the image's `conf_dir` and waits up to
  `amnezia_client_wait` seconds for the interface, recreates the container
  once and waits again if it did not. The first image that pulls and comes up
  wins. An image without a manifest for this CPU, or one
  whose tunnel does not come up, is logged together with the container logs,
  stopped, and the next one is tried; when none works, every error is printed
  and the role fails.
- Restarts the container when the config changes.
- If `/dev/net/tun` is missing, loads the `tun` kernel module and persists it
  in `/etc/modules-load.d/amnezia-client-tun.conf`.
- With `network_mode: host` Docker rejects `sysctls`, so the role puts
  `net.ipv4.conf.all.src_valid_mark = 1` (needed by full-tunnel routing) into
  `/etc/sysctl.d/90-amnezia-client.conf` and applies it; in bridge mode the
  same sysctl is set on the container.

The tunnel is checked by the presence of the interface, not by a handshake: a
server that is temporarily unreachable does not make the role fail.

With the default `bridge` network mode the tunnel exists only inside the
container; other containers can share it with `network_mode: service:amnezia-client`.
With `network_mode: host` the interface appears on the host itself: then
`AllowedIPs = 0.0.0.0/0` routes the whole device through the VPN, `PostUp`
and `PostDown` lines hit the host firewall, and a broken config can cut the
device off from the network, so verify the config in bridge mode first.

## Variables

`amnezia_client_config` is the peer config as emitted by the `amnezia_server`
role (`/var/lib/amnezia-server/peers/<name>.conf`) or by any AmneziaWG
server. It contains the peer private key, so it is a device-local secret: put
it in `/etc/ansible-gitops/secrets.yml` (see repo "Secrets"):

```yaml
amnezia_client_config: |
  [Interface]
  Address = 10.13.13.2/32
  PrivateKey = ...
  [Peer]
  PublicKey = ...
  PresharedKey = ...
  AllowedIPs = 0.0.0.0/0, ::/0
  Endpoint = vpn.example.com:51820
  PersistentKeepalive = 25
```

The role fails early when it is not defined.

| Variable | Default | Description |
| --- | --- | --- |
| `amnezia_client_images` | see below | ready-made images to try, in order |
| `amnezia_client_compose_dir` | `/opt/amnezia-client` | compose project directory |
| `amnezia_client_container_name` | `amnezia-client` | container name |
| `amnezia_client_restart_policy` | `unless-stopped` | container restart policy |
| `amnezia_client_network_mode` | `bridge` | `bridge` keeps the tunnel inside the container, `host` puts it on the host |
| `amnezia_client_interface` | `wg0` | tunnel interface, also the config file name |
| `amnezia_client_data_dir` | `/var/lib/amnezia-client` | `confs/` with the deployed config |
| `amnezia_client_config` | — | peer config (secret, see above) |
| `amnezia_client_drop_dns` | `true` | remove `DNS =` lines from the deployed config |
| `amnezia_client_wait` | `60` | seconds to wait for the tunnel per image |

## Ready-made images

Each entry is `image` plus `conf_dir`, the directory inside the container
where the image picks up `*.conf` files. All default images are userspace
(`amneziawg-go`), no kernel module is required:

| Image | Platforms | `conf_dir` |
| --- | --- | --- |
| `ghcr.io/ayastrebov/docker-amneziawg:latest` | amd64, arm64 | `/config/wg_confs` |
| `vernette/amneziawg:latest` | amd64, arm64 | `/etc/amnezia/amneziawg` |
| `drkivi/amneziawg-for-armv7:latest` | arm/v7 | `/etc/amnezia/amneziawg` |
| `wiktorbgu/amneziawg-mikrotik:latest` | amd64, arm64, arm/v7, arm/v5 | `/etc/amnezia/amneziawg` |

x86_64 and arm64 devices settle on the first image; on 32-bit ARM (armv7l)
the first two have no manifest and the role falls through to the third. To
pin an image, leave a single entry:

```yaml
amnezia_client_images:
  - image: vernette/amneziawg:latest
    conf_dir: /etc/amnezia/amneziawg
```

A full-tunnel config (`AllowedIPs = 0.0.0.0/0`) makes `awg-quick` set
`net.ipv4.conf.all.src_valid_mark`, which cannot be written inside an
unprivileged container. The role presets the sysctl on the container, and
every image above except `wiktorbgu/amneziawg-mikrotik` skips the write when
the value is already set; that image only works as a client with split-tunnel
configs, so with a full-tunnel config the role logs it and moves on. It is
the last entry for that reason.

## Dependencies

- `docker`

## Removal

List the role in `remove_roles` in `/etc/ansible-gitops/roles.yml` (see root
README "Local roles"). Containers are stopped, `amnezia_client_compose_dir`,
`/etc/modules-load.d/amnezia-client-tun.conf` and
`/etc/sysctl.d/90-amnezia-client.conf` are removed;
`amnezia_client_data_dir` with the peer config is kept, delete it by hand.
