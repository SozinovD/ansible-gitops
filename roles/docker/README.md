# docker

Docker Engine + docker compose plugin from the official Docker apt repository.

## What it does

- Adds Docker's apt repo for the detected distro
  (Debian, Ubuntu, Raspbian/Raspberry Pi OS) and architecture
  (arm64 / armhf / amd64).
- Installs `docker-ce`, `docker-ce-cli`, `containerd.io`,
  `docker-buildx-plugin`, `docker-compose-plugin`.
- Restarts `docker.socket` when the packages change, so the daemon
  gets a fresh socket (needed when Ubuntu's `docker.io` is replaced
  by `docker-ce`).
- Enables and starts the service.
- Renders `/etc/docker/daemon.json` from `docker_daemon_config` when it is
  not empty (the file is owned by the role: every key must be listed there);
  a change restarts `docker`, which restarts all containers on the host —
  the restart runs before dependent roles. An empty `docker_daemon_config`
  leaves an existing `daemon.json` untouched.
- Adds users from `docker_users` to the `docker` group
  (they need to re-login for it to take effect).

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `docker_users` | `[]` | users to add to the `docker` group |
| `docker_daemon_config` | `{}` | `/etc/docker/daemon.json` contents, e.g. `registry-mirrors`, `log-opts`; empty = file not managed |
| `docker_apt_dist` | auto | apt distribution name |
| `docker_apt_arch` | auto | apt architecture name |

## Dependencies

None. Base for `portainer`, `hermes_agent`, `wifi_hotspot`, `netbird`,
`docker_arm_rebuild_local`.
