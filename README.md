# ansible-gitops

Self-managed configuration for Linux hosts (Debian, Ubuntu, Raspberry Pi OS,
Armbian; amd64 or arm64) based on `ansible-pull`: each host pulls this repo
on a schedule and applies `local.yml` to itself. No control server required.

## Supported targets

Any Debian-based Linux host on amd64 or arm64: Debian, Ubuntu, Raspberry Pi
OS, Armbian / Radxa official images. Most roles are hardware-independent
(packages, docker services); hardware-specific ones (`pisugar`,
`radxa_i2c3`, `proxmox_arm`) are for the hardware and OS named in their
README — check it before adding them to a host.

## First run

1. Install the OS on the host (on a Pi or a Radxa board flash the image with
   rpi-imager / radxa etcher) and set its hostname, e.g. `rpi-01`. The
   hostname is the host identity used below.
2. If the repo is private: generate a **read-only** deploy key and put the
   private part on the device:

   ```bash
   ssh-keygen -t ed25519 -f id_ed25519 -N ""   # add the .pub as a deploy key in GitHub
   REPO_URL=git@github.com:SozinovD/ansible-gitops.git DEPLOY_KEY=./id_ed25519 ./bootstrap.sh
   ```

3. If the repo is public, it is enough to do:

   ```bash
   curl -fsSL https://raw.githubusercontent.com/SozinovD/ansible-gitops/main/bootstrap.sh | bash
   ```

   (with a private repo, first `git clone` the repo to the device and run
   `./bootstrap.sh` from there, providing SSH access to the key.)

`bootstrap.sh` will install ansible and git, run `local.yml` once, and install
the systemd timer.

## TUI

`gitops-tui` (run on the device: `sudo gitops-tui`) is a whiptail menu over
everything this device keeps in `/etc/ansible-gitops`: add the `gitops_tui`
role to the host and the command appears in PATH. Plain bash plus `whiptail`
(util-linux) and `python3` with PyYAML — no extra packages on weak hosts.

- **Roles** — search by name, description or README text over the roles of
  this repository, the Galaxy roles and the layered repositories. The card
  of a role shows every variable with its default and the value in effect
  and where it comes from; a role is added to the host (`roles.yml`),
  excluded (`remove_roles`) and its variables overridden or reset from the
  same screen.
- **Repositories** — the main configuration repository (`config_repo`:
  where ansible-pull pulls from), layered repositories and their
  credentials (an SSH deploy key, generated or imported, or an HTTPS token);
  access can be checked from the menu.
- **Secrets** — HashiCorp Vault: the wizard stores the connection in
  `vault.yml`, the keys of the host are listed, changed and deleted in the
  menu, and a secret of a role goes to Vault when it is configured, to
  `vars.yml` otherwise.
- **Groups** — the groups of the host; a group brings the `extra_roles` of
  its `group_vars/<group>.yml` in the configuration repository.
- **Host** — the timer state, the last run, a run started now and the
  journal.

Details and the file formats: [tui/README.md](tui/README.md).

## How it works

- `ansible-pull.timer` runs `ansible-pull.service` every 30 minutes
  (OnBootSec=5min, RandomizedDelaySec=5min, Persistent=true — it catches up
  after downtime).
- The service clones the repo into `/var/lib/ansible-pull` and runs
  `local.yml` against itself (inventory: `<hostname>,`).
- Only one run at a time: the service holds an `flock` on
  `/run/lock/ansible-gitops.lock` for the whole run and `bootstrap.sh` takes
  the same lock for its first run, so a timer run that elapses during the
  first run waits instead of applying `local.yml` concurrently.
- Device-specific settings and roles: `host_vars/<hostname>.yml`
  (see `host_vars/rpi-01.yml.example`), add roles for the device to
  `extra_roles`. A device can also add roles locally without touching the
  repo — see [Local roles](#local-roles).
- Role defaults (repo, branch, interval): `roles/ansible_pull/defaults/main.yml`,
  can be overridden in `host_vars/<hostname>.yml`; the branch can also be set
  per device without a commit — see [Pull branch](#pull-branch).

## Variables and secrets

Device variables and secrets (bot tokens, API keys) never live in this repo.
Each device keeps them in `/etc/ansible-gitops/vars.yml` (root-only,
`chmod 600`), which `local.yml` loads before applying roles — variables there
override role defaults, so roles read them as ordinary Ansible vars:

```yaml
# /etc/ansible-gitops/vars.yml
portainer_telegram_bot_token: "123456:ABC-DEF..."
portainer_telegram_api_key: "ptr_..."
portainer_telegram_allowed_chat_ids: "123456789"
```

Create the file once per device (scp or on console):

```bash
sudo install -d -m 700 /etc/ansible-gitops
sudo tee /etc/ansible-gitops/vars.yml >/dev/null <<'EOF'
...
EOF
sudo chmod 600 /etc/ansible-gitops/vars.yml
```

The file is outside the repo and survives ansible-pull runs untouched.
A sample with all variables the roles read from it:
[`examples/vars.yml.example`](examples/vars.yml.example).

Devices set up before the rename keep their variables in
`/etc/ansible-gitops/secrets.yml`: on the first run `local.yml` copies that
file to `vars.yml` and from then on reads only `vars.yml`. While both files
exist the run warns — merge anything missing into `vars.yml` and delete
`secrets.yml`.

## Layered repositories

Besides the repository ansible-pull clones, a device can layer more
repositories on top of it (`/etc/ansible-gitops/repos.yml`, managed by the
TUI): their `group_vars`/`host_vars` override the variables of the main
repository and their roles are applied under an alias, so role names of
different repositories never collide. `config_repo` in the same file points
ansible-pull at another configuration repository (a fork, a private one).
Every repository uses its own credential: an SSH key or an HTTPS token
(one token per git host, the git prompts carry only the host).

```yaml
# /etc/ansible-gitops/repos.yml
config_repo:
  url: https://git.example.com/me/gitops.git
  version: main
  credential: git
repos:
  - name: work
    url: git@git.example.com:me/work-roles.git
    version: main
    credential: sshkey
    alias: work
    secrets: false
credentials:
  git: {kind: https}
  sshkey: {kind: ssh}
```

A layered repository is a role collection (`roles/<role>/tasks/main.yml`,
applied as `work.<role>`), a single role (`tasks/main.yml` at its root), or
a source of variables and secrets only. `secrets: true` marks a repository
whose `host_vars/<hostname>.yml` wins over `vars.yml`. See
[roles/gitops_repos](roles/gitops_repos/) and
[`examples/repos.yml.example`](examples/repos.yml.example).

## Secrets store

Secrets can come from a HashiCorp Vault KV engine instead of (or on top of)
`vars.yml`: `/etc/ansible-gitops/vault.yml` (managed by the TUI) names the
server, the login (`token`, `userpass` or `approle`), the mount and the path
of this host. The keys are read on every run and exposed as variables with
the highest precedence; an unreachable Vault fails the run before anything
is applied. See [roles/gitops_secrets](roles/gitops_secrets/) and
[`examples/vault.yml.example`](examples/vault.yml.example).

The precedence of a variable, lowest to highest: role defaults →
configuration repositories (main: group, host; then the layered ones) →
`roles.yml` → `vars.yml` → Vault. `extra_roles` are collected in that order
too, duplicates skipped: the `group_vars` files of the host groups, the
`host_vars`, the layered repositories, then `/etc/ansible-gitops/roles.yml`.

## Host groups

A host belongs to groups through `/etc/ansible-gitops/inventory` (managed by
the TUI, root-only); ansible-pull then runs with that inventory and the
`group_vars/<group>.yml` of the configuration repository apply to the host:

```
# /etc/ansible-gitops/inventory
[servers]
host-01
[kvm]
host-01
```

Without the file the host is in no group and everything works as before.

## Local roles

A device can extend its role list locally, without a commit to this repo:
list extra roles in `/etc/ansible-gitops/roles.yml` (root-only, `chmod 600`).
`local.yml` loads it before applying roles and appends them to
`extra_roles` from `host_vars` (after the repo list, duplicates skipped):

```yaml
# /etc/ansible-gitops/roles.yml
extra_roles:
  - wifi_hotspot
```

The same file can also remove previously applied roles: list them under
`remove_roles` and `local.yml` runs the role's `tasks/remove.yml` — compose
roles stop their containers and delete the compose directory; data volumes
and data directories are kept and can be cleaned up manually. A role listed
in `remove_roles` is also skipped by the apply step, so removal wins if a
role appears in both lists. Roles that cannot work together (`pikvm` and
`radxa_i2c3` both claim the USB-C controller of the Radxa Zero 3) are
refused by `local.yml` before anything changes. Roles without
`tasks/remove.yml` only produce a warning — their artifacts stay untouched:

```yaml
# /etc/ansible-gitops/roles.yml
remove_roles:
  - portainer
```

Variables for locally added roles can live in the same file or in
`/etc/ansible-gitops/vars.yml` (besides `extra_roles`, `remove_roles` and
`ansible_pull_checkout`, every key of `roles.yml` becomes a variable). A
variable set in both files takes the value from `vars.yml`. Both files are
outside the repo and survive ansible-pull runs untouched. A sample:
[`examples/roles.yml.example`](examples/roles.yml.example).

## External roles

Roles from Ansible Galaxy or a git repository are declared in a
requirements file (format of `ansible-galaxy`) and applied by name, like repo
roles. Two files are read, both optional, missing files are skipped:

- `requirements.yml` in the repo — for roles referenced from
  `host_vars/<hostname>.yml`;
- `/etc/ansible-gitops/requirements.yml` on the device (root-only,
  `chmod 600`) — device-local roles without a commit, like
  [Local roles](#local-roles).

```yaml
# requirements.yml
roles:
  - name: geerlingguy.pip
    version: "2.1.0"
  - name: my_role
    src: https://github.com/me/my_role.git
    version: v1.0.0
```

The `external_roles` role installs them with `ansible-galaxy role install`
into `/var/lib/ansible-gitops/roles` (outside the checkout, which is reset on
every run) before `extra_roles` are applied, and `ansible.cfg` adds that
directory to `roles_path`. The install runs only when a requirements file
changed since the last successful run, so a version bump in the file updates
the roles on the next `ansible-pull`; an unchanged file costs nothing. Add
the role to `extra_roles` (repo or `/etc/ansible-gitops/roles.yml`) by its
name, its variables go to `host_vars`, `roles.yml` or `vars.yml`:

```yaml
# /etc/ansible-gitops/roles.yml
extra_roles:
  - geerlingguy.pip
```

A repo role with the same name wins over the external one. A role dropped
from the requirements file stays on the disk, delete its directory from
`/var/lib/ansible-gitops/roles` to free it; `remove_roles` works for external
roles that ship `tasks/remove.yml`. Git sources are cloned as root: for SSH
URLs root needs access (the `GIT_SSH_COMMAND` of the pull service applies),
for private HTTPS repositories put the token in the URL and keep the
requirements file root-only. A sample:
[`examples/requirements.yml.example`](examples/requirements.yml.example).

## Pull branch

The branch `ansible-pull` tracks is `ansible_pull_checkout` (`main` by
default, see `roles/ansible_pull/defaults/main.yml`). A device can pin it
locally, e.g. to test a feature branch before merging, with the same
`/etc/ansible-gitops/roles.yml`:

```yaml
# /etc/ansible-gitops/roles.yml
ansible_pull_checkout: my-feature-branch
```

The value overrides `host_vars` and the role default and takes effect on the
next `ansible-pull` run (the service unit is re-rendered). Remove the line to
return to `main`. Note that the branch must contain `local.yml` and the roles
it applies — switching to a branch that lacks a role listed in `extra_roles`
fails the run until the branch is switched back.

## Diagnostics

```bash
systemctl status ansible-pull.timer     # timer state
systemctl list-timers ansible-pull.*    # next run
sudo systemctl start ansible-pull.service  # run right now
journalctl -u ansible-pull.service -f   # logs
```

The journal is volatile by default (Armbian keeps it under `/run/log/journal`,
there is no `/var/log/journal`): a deliberate decision to spare the eMMC
and SD cards, so `journalctl` only covers the current boot. Collect the logs
you need before a reboot instead of enabling a persistent journal.

## Versioning and CI

Every push to any branch runs `.github/workflows/ci.yml`: YAML validation,
ansible syntax-check, then a versioned `ansible-gitops-<version>.zip` artifact.

Version scheme (semver):

- commits on `main` — clean `X.Y.Z`: latest `vX.Y.Z` tag plus one patch per
  commit on the first-parent chain of `main` since the tag (PR branch commits
  don't count, so each merged PR bumps the patch by exactly 1;
  `0.0.<commit count>` until the first tag);
- commits on any other branch — `<branch>-<short sha>` (branch name sanitized
  to `[a-zA-Z0-9._-]`, so non-ASCII names fall back to `branch-<sha>`).

Every PR merged into `main` and every commit pushed directly to `main` is
automatically tagged `vX.Y.Z` by `.github/workflows/release.yml` (annotated
tag on the merge/push commit; PR number and title in the message for merges,
commit subject for direct pushes). The tag equals the version the ci job
assigned to the commit, so artifact and tag always match. Push a manual tag
(e.g. `v2.0.0`) to bump major/minor — releases after it continue from there.

## Roles

| Role | Purpose |
| --- | --- |
| [`ansible_pull`](roles/ansible_pull/) | ansible + systemd timer for self-updates |
| [`gitops_tui`](roles/gitops_tui/) | `gitops-tui` in PATH: the whiptail menu over roles, repositories, secrets and host groups |
| [`gitops_repos`](roles/gitops_repos/) | layered configuration and role repositories with credentials and role aliases |
| [`gitops_secrets`](roles/gitops_secrets/) | secrets of the host from HashiCorp Vault KV |
| [`external_roles`](roles/external_roles/) | roles from Ansible Galaxy and git repositories, installed outside the checkout |
| [`common`](roles/common/) | base packages, shell aliases, editor, fail2ban |
| [`docker`](roles/docker/) | Docker Engine + compose plugin, `daemon.json` |
| [`docker_arm_rebuild_local`](roles/docker_arm_rebuild_local/) | local Docker Hub mirror with arm64 rebuilds of amd64-only images |
| [`amnezia_client`](roles/amnezia_client/) | AmneziaWG (Amnezia VPN) client in docker |
| [`authelia`](roles/authelia/) | Authelia SSO portal and forward-auth in docker |
| [`caddy`](roles/caddy/) | Caddy reverse proxy in docker |
| [`netbird`](roles/netbird/) | NetBird client (mesh VPN peer) in docker |
| [`oauth2_proxy`](roles/oauth2_proxy/) | oauth2-proxy in docker, Google SSO for caddy sites |
| [`portainer`](roles/portainer/) | Portainer CE for the local docker |
| [`portainer_telegram`](roles/portainer_telegram/) | portainer-telegram as a Portainer stack |
| [`hermes_agent`](roles/hermes_agent/) | hermes agent in docker |
| [`t3code`](roles/t3code/) | T3 Code server with coding agents on the host |
| [`pisugar`](roles/pisugar/) | PiSugar battery hat, low battery shutdown |
| [`radxa_i2c3`](roles/radxa_i2c3/) | i2c3 on Zero 3 header pins 3/5 (Armbian overlay) |
| [`csi_hdmi_in`](roles/csi_hdmi_in/) | TC358743 HDMI-in CSI adapter on Radxa Zero 3 (Armbian vendor kernel): overlay, patched module, EDID, capture helpers |
| [`pikvm`](roles/pikvm/) | PiKVM (ustreamer + kvmd + Web UI) on the Radxa Zero 3 HDMI-in pipeline, USB OTG HID by default (not together with `radxa_i2c3`) |
| [`wifi_hotspot`](roles/wifi_hotspot/) | Wi-Fi fallback hotspot with captive portal in docker |
| [`wifi_stability`](roles/wifi_stability/) | watchdog + AIC8800 wifi freeze mitigations |
| [`swap`](roles/swap/) | swap file on btrfs, ext4, xfs, f2fs, ... (NOCOW and own subvolume on btrfs) + Armbian zram as the first tier |
| [`cron`](roles/cron/) | generic cron jobs, schedule and command from device secrets |
| [`proxmox_arm`](roles/proxmox_arm/) | Proxmox VE (arm64) on top of Raspberry Pi OS / Armbian Trixie |

Details, variables and dependencies are documented in each role's `README.md`.

## Repo structure

```
local.yml                       entry playbook for ansible-pull
includes/                       task files included from local.yml (layered repository variables)
tui/                            gitops-tui: whiptail menu over the device configuration
ansible.cfg                     roles_path with the directory of external roles
requirements.yml                external roles for host_vars (optional, not in the repo by default)
bootstrap.sh                    initial setup
examples/                       sample /etc/ansible-gitops/vars.yml, roles.yml and requirements.yml
host_vars/<hostname>.yml        per-device variables and list of roles
roles/ansible_pull/             installs ansible, service, and the update timer
roles/gitops_tui/               gitops-tui command in PATH
roles/gitops_repos/             layered repositories, credentials, role aliases
roles/gitops_secrets/           secrets from HashiCorp Vault KV
roles/external_roles/           installs roles from Ansible Galaxy and git repositories
roles/common/                   base packages, shell aliases, editor, fail2ban
roles/docker/                   Docker Engine + compose plugin
roles/docker_arm_rebuild_local/ local registry mirror with arm64 rebuilds of amd64-only images
roles/amnezia_client/           AmneziaWG (Amnezia VPN) client in docker
roles/authelia/                 Authelia SSO portal in docker
roles/caddy/                    Caddy reverse proxy in docker
roles/netbird/                  NetBird client (mesh VPN peer) in docker
roles/oauth2_proxy/             oauth2-proxy, Google SSO for caddy sites
roles/portainer/                Portainer CE (docker backend)
roles/portainer_telegram/       portainer-telegram as a Portainer stack
roles/hermes_agent/             hermes agent in docker
roles/t3code/                   T3 Code server and agents on the host (systemd user service)
roles/pisugar/                  PiSugar battery hat, low battery shutdown
roles/radxa_i2c3/               i2c3 overlay for the Zero 3 40-pin header
roles/csi_hdmi_in/              TC358743 HDMI-in adapter fix for Radxa Zero 3 (overlay, patched module, EDID)
roles/pikvm/                    PiKVM (ustreamer + kvmd + Web UI) on the Zero 3 HDMI-in pipeline
roles/wifi_hotspot/             Wi-Fi fallback hotspot with captive portal in docker
roles/wifi_stability/           watchdog + AIC8800 wifi freeze mitigations
roles/swap/                     swap file on any common Linux filesystem + Armbian zram swap
roles/cron/                     generic cron jobs from device secrets
roles/proxmox_arm/              Proxmox VE (arm64) on top of Raspberry Pi OS / Armbian Trixie
roles/<other>/                  your device roles (users, packages, services)
```
