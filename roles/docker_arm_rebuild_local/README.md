# docker_arm_rebuild_local

Local Docker Hub mirror (`registry:3` on `127.0.0.1:5000`) that serves native
`linux/arm64` builds of images upstream publishes for `linux/amd64` only.
For the application nothing changes: it pulls the same image name and tag,
`docker build --pull` included — dockerd asks the mirror first and falls back
to Docker Hub for everything the mirror does not have.

## What it does

- Runs the `docker` role's registry mirror entry: `/etc/docker/daemon.json`
  must list `http://127.0.0.1:5000` in `registry-mirrors` (the `docker` role
  owns that file, this role only checks it).
- Deploys the registry as a compose project (`local-registry`, data in
  `/var/lib/local-registry`), bound to localhost only.
- Renders the image recipes to `/etc/docker-arm-rebuild-local/images.json`
  and a sync script that, per image:
  1. finds the Docker Hub tag that shares the digest of `latest` (upstream CI
     publishes `vX.Y.Z` → `X.Y.Z` + `latest`);
  2. downloads that version's source (`source` URL, `{version}` substituted),
     optionally applies `patch` sed expressions to the context `Dockerfile`;
  3. `docker build --platform linux/arm64`, runs the `test` command in the
     image;
  4. pushes `<version>` and `latest` to the mirror under the upstream name.
  A failed download, build or test never replaces what the mirror already
  serves; images are processed independently.
- `docker-arm-rebuild-local-sync.timer` runs the script daily
  (`Persistent=true`); the role also starts it once when the recipes, script
  or units change, without blocking the ansible-pull run (`--no-block`), and
  waits up to `docker_arm_rebuild_local_sync_wait_timeout` seconds for every
  image to appear in the mirror (a timeout is a warning, the timer retries).
- Applies only on `aarch64`/`arm64` hosts; on other architectures the role
  does nothing.

## Image recipes

Each item of `docker_arm_rebuild_local_images` is a recipe:

| Key | Required | Description |
| --- | --- | --- |
| `image` | yes | Docker Hub `namespace/name`; the mirror serves the rebuilt image under this name |
| `source` | yes | URL of the version's source archive, must contain `{version}` (a GitHub `archive/refs/tags/v{version}.tar.gz` works) |
| `context` | no | build context inside the archive; default: the single top-level directory |
| `patch` | no | list of `sed -E` expressions applied to the context `Dockerfile` before the build (e.g. to swap a hardcoded amd64 download) |
| `test` | no | shell command run inside the built image (`sh -c`); a non-zero exit aborts the publish |

Version discovery relies on upstream's `latest` pointing at a versioned tag
of the same build. When upstream starts publishing `linux/arm64` itself,
the mirror keeps rebuilding the same source — drop the recipe to let the
pulls go to Docker Hub directly.

Only Docker Hub images can be mirrored this way: `registry-mirrors` does
not intercept `ghcr.io`, `quay.io` etc. Each new upstream release is built
on the host (minutes of CPU and RAM); old versions stay in the mirror for
rollback and are not garbage-collected.

## Configuration

Nothing here is a secret, but on a device the role is typically added
locally (root README, "Local roles") — `/etc/ansible-gitops/roles.yml`:

```yaml
extra_roles:
  - docker_arm_rebuild_local

docker_daemon_config:
  registry-mirrors:
    - http://127.0.0.1:5000

docker_arm_rebuild_local_images:
  - image: amneziavpn/amneziawg-go
    source: https://github.com/amnezia-vpn/amneziawg-go/archive/refs/tags/v{version}.tar.gz
    test: awg --version
  - image: namespace/other
    source: https://github.com/other/other/archive/refs/tags/v{version}.tar.gz
    context: build
    patch:
      - s/linux-amd64/linux-arm64/
    test: app --version
```

Variables can also go into `/etc/ansible-gitops/secrets.yml` — the role
has no secrets of its own. `docker_daemon_config` is read by the `docker`
role before this one runs; a change restarts Docker, which restarts every
container on the host.

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `docker_arm_rebuild_local_images` | `[]` | recipes, see above; the role fails on an empty list |
| `docker_arm_rebuild_local_registry_image` | `registry:3` | registry image |
| `docker_arm_rebuild_local_registry_name` | `local-registry` | container name (some apps remove every container and image matching their own name, so do not reuse one) |
| `docker_arm_rebuild_local_registry_host` | `127.0.0.1` | address the registry is bound to |
| `docker_arm_rebuild_local_registry_port` | `5000` | registry port; must match `docker_daemon_config.registry-mirrors` |
| `docker_arm_rebuild_local_registry_data_dir` | `/var/lib/local-registry` | registry storage (bind mount, kept on removal) |
| `docker_arm_rebuild_local_restart_policy` | `unless-stopped` | container restart policy |
| `docker_arm_rebuild_local_compose_dir` | `/opt/<registry_name>` | compose project directory |
| `docker_arm_rebuild_local_mirror_url` | `http://<host>:<port>` | mirror URL checked against `docker_daemon_config` |
| `docker_arm_rebuild_local_state_dir` | `/var/lib/docker-arm-rebuild-local` | per-image version of what the mirror serves |
| `docker_arm_rebuild_local_config` | `/etc/docker-arm-rebuild-local/images.json` | rendered recipes |
| `docker_arm_rebuild_local_script` | `/usr/local/bin/docker-arm-rebuild-local-sync.sh` | sync script |
| `docker_arm_rebuild_local_sync_unit` | `docker-arm-rebuild-local-sync` | base name of the `.service`/`.timer` units |
| `docker_arm_rebuild_local_sync_oncalendar` | `daily` | sync timer schedule |
| `docker_arm_rebuild_local_sync_randomized_delay` | `1h` | sync timer randomized delay |
| `docker_arm_rebuild_local_sync_wait_timeout` | `1800` | how long a role run waits for the initial rebuild |
| `docker_arm_rebuild_local_packages` | curl, jq | packages installed by the role |

## Checks

```bash
systemctl list-timers docker-arm-rebuild-local-sync.*
journalctl -u docker-arm-rebuild-local-sync.service -n 20 --no-pager
curl -s 127.0.0.1:5000/v2/_catalog
docker pull 127.0.0.1:5000/<namespace>/<name>:latest
docker image inspect 127.0.0.1:5000/<namespace>/<name>:latest --format '{{.Architecture}}'
docker rmi 127.0.0.1:5000/<namespace>/<name>:latest
```

A pull by the upstream name goes through the mirror only after Docker was
restarted with the new `daemon.json` (the `docker` role does that).

## Removal

List the role in `remove_roles`: the timer, units, script, recipes, state,
compose project and the registry container are removed; the registry data
directory is kept. `registry-mirrors` stays in `daemon.json` — remove the
entry from `docker_daemon_config` yourself; until then dockerd just falls
back to Docker Hub.

## Dependencies

`docker`.
