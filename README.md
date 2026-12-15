# ansible-gitops

Self-managed configuration for Linux hosts (Debian, Ubuntu, Raspberry Pi OS,
Armbian; amd64 or arm64) based on `ansible-pull`: each host pulls this repo
on a schedule and applies `local.yml` to itself. No control server required.

## This repository is public

It contains roles and usage examples only: `examples/`, `*.example` files,
role defaults and documentation. Nothing about a real setup belongs here —
no hostnames, IP or MAC addresses, Wi-Fi SSIDs, user names, addresses or
domains of a private infrastructure, its topology, device identifiers
(serial numbers, chat or bot IDs), secrets or parts of them. Examples use
placeholders (`example.com`, `192.0.2.x`, RFC 1918 ranges, `change-me`).
The real configuration lives outside the repository, in three parts:

1. **Roles** — this repository (or your fork): what a role does, its
   defaults, nothing host-specific.
2. **Host configuration** — a separate git repository, private on a public
   forge or on a LAN git server: which hosts exist, which roles each one
   runs, non-secret variables. The device syncs it on every run, see
   [Host configuration repository](#host-configuration-repository).
3. **Secrets** — a secrets store (OpenBao) read on every run, or, during
   migration, `/etc/ansible-gitops/vars.yml` on the device, see
   [Secrets store](#secrets-store).

The settings that point a device at the last two (URLs, keys, the first
credential) live only on the device, in `/etc/ansible-gitops/`.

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
the systemd timer. Device-local files for the first run are passed with
`ROLES_FILE=... VARS_FILE=...` (installed as `/etc/ansible-gitops/roles.yml`
and `vars.yml`, root-only), so the very first run already applies the host
configuration repository and reads the secrets store — see below.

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
- Before the roles run, `local.yml` syncs the
  [host configuration repository](#host-configuration-repository) (when the
  device points at one), loads its `group_vars`/`host_vars`, then the
  device-local `/etc/ansible-gitops/roles.yml` and `vars.yml`, then the
  [secrets store](#secrets-store); the roles listed in `extra_roles` are
  applied in order. `host_vars/` in this repository only holds an example
  (`host_vars/rpi-01.yml.example`); a device can also add roles locally —
  see [Local roles](#local-roles).
- Role defaults (repo, branch, interval): `roles/ansible_pull/defaults/main.yml`,
  can be overridden anywhere above them; the branch can also be set
  per device without a commit — see [Pull branch](#pull-branch).

## Host configuration repository

Which roles a host runs and with which variables is kept in a git
repository of its own — the host configuration repository — separate from
this one. It can be a private repository on a public forge or a repository
on a git server that is only reachable from the LAN; the mechanism is the
same. Every `ansible-pull` run syncs it before the roles are applied, so a
push to that repository is the next configuration change of the host. It
holds no secrets: those come from the secrets store.

Layout — copy [`examples/host-config/`](examples/host-config/) as the
starting point of your repository:

```
group_vars/all.yml        variables for every host
group_vars/<group>.yml    variables for hosts listing <group> in host_groups
host_vars/<hostname>.yml  variables and roles of one host (file name = hostname)
requirements.yml          external roles used by the configuration (optional)
```

`host_vars/<hostname>.yml` is matched by the hostname. Besides any variable
the roles read, it understands:

| Key | Description |
| --- | --- |
| `host_groups` | groups whose `group_vars/<group>.yml` apply to the host, in order |
| `extra_roles` | roles to apply, in order (repo roles, external roles by name) |
| `remove_roles` | roles to remove (`tasks/remove.yml`), removal wins over `extra_roles` |
| `ansible_pull_checkout` | branch of this repository the device pulls |

### Pointing a device at it

Everything is configured on the device only, in `/etc/ansible-gitops/roles.yml`
(root-only, see [Local roles](#local-roles)):

```yaml
# /etc/ansible-gitops/roles.yml
host_config_repo_url: https://git.example.com/me/ansible-hosts.git
host_config_repo_version: main
```

`host_config_repo_version` is a branch, a tag or a commit reachable from a
branch. Access to the repository (pick one):

- anonymous — a repository readable without credentials (e.g. on a LAN git
  server): the URL alone is enough;
- SSH deploy key (as `bootstrap.sh` does for this repo): generate a
  read-only key, add the `.pub` to the forge, put the private key on the
  device as `host_config_ssh_key` (its content; it is stored root-only at
  `host_config_ssh_key_path`), or point `host_config_ssh_key_path` at an
  existing key, e.g. the `ansible-pull` deploy key
  `/etc/ansible-pull/id_ed25519`. Use an `ssh:` URL:
  `git@git.example.com:me/ansible-hosts.git`;
- HTTPS token: `host_config_repo_token` (with `host_config_repo_user`). It
  is stored in a root-only git credential store
  (`host_config_credentials_file`) and never appears in the URL or in the
  logs.

The checkout lives in `/var/lib/ansible-gitops/host-config`, outside the
`ansible-pull` checkout that is reset on every run. All variables are in
[`roles/host_config/README.md`](roles/host_config/README.md).

On a new device the two files are handed to `bootstrap.sh`, which installs
them root-only before the first run:

```yaml
# roles.yml: where the configuration and the secrets come from (SSH key as content)
host_config_repo_url: git@git.example.com:me/ansible-hosts.git
host_config_ssh_key: |
  -----BEGIN OPENSSH PRIVATE KEY-----
  ...
secrets_backend: openbao
secrets_openbao_url: https://openbao.example.com:8200
```

```yaml
# vars.yml: the one secret placed by hand (see "Secrets store")
secrets_openbao_token: "hvs...."
```

```bash
curl -fsSL -o bootstrap.sh https://raw.githubusercontent.com/SozinovD/ansible-gitops/main/bootstrap.sh
ROLES_FILE=./roles.yml VARS_FILE=./vars.yml bash bootstrap.sh
```

An existing device gets the same two files written to
`/etc/ansible-gitops/` by hand; the next `ansible-pull` run picks them up.

### What wins over what

Loaded in this order, a later source overrides an earlier one:

1. role defaults;
2. host configuration repository: `group_vars/all.yml`, then
   `group_vars/<group>.yml` for each group of `host_groups` (a later group
   overrides an earlier one), then `host_vars/<hostname>.yml`;
3. `/etc/ansible-gitops/roles.yml` (every key except `extra_roles`,
   `remove_roles`, `ansible_pull_checkout`; a key that `vars.yml` also
   defines is left to `vars.yml`);
4. `/etc/ansible-gitops/vars.yml`;
5. secrets from the secrets store.

`extra_roles` is merged instead of replaced: the `group_vars` lists (in
group order), then the host file, then `roles.yml`; duplicates are skipped,
so `group_vars/all.yml` can give every host its base roles.
`remove_roles` is read from the host file and from `roles.yml`;
`ansible_pull_checkout` from the host file, overridden by `roles.yml`.

### When the repository is unreachable

The device keeps the previous checkout and warns — the run continues with
the configuration it already has. The very first run (no checkout yet)
fails instead, and the next run retries. A host without a
`host_vars/<hostname>.yml` gets only the group variables, with a warning;
a group listed in `host_groups` without a `group_vars/<group>.yml` file is
skipped with a warning.

## Variables and secrets

Device variables and secrets (bot tokens, API keys) never live in this repo
nor in the host configuration repository. Each device keeps them in
`/etc/ansible-gitops/vars.yml` (root-only, `chmod 600`), which `local.yml`
loads before applying roles — variables there override role defaults, the
host configuration repository and `roles.yml`, only secrets from the secrets
store win over them, and roles read them as ordinary Ansible vars. Secrets
proper should come from the [secrets store](#secrets-store); `vars.yml` is
the place for the one credential that store needs and for devices that have
not moved yet:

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

## Vault through `vault.yml`

Besides the `secrets` role, secrets can come from a HashiCorp Vault KV
engine: `/etc/ansible-gitops/vault.yml` (managed by the TUI) names the
server, the login (`token`, `userpass` or `approle`), the mount and the path
of this host. The keys are read on every run and exposed as variables with
the highest precedence, above the `secrets` role; an unreachable Vault fails
the run before anything is applied. See
[roles/gitops_secrets](roles/gitops_secrets/) and
[`examples/vault.yml.example`](examples/vault.yml.example).

The precedence of a variable, lowest to highest: role defaults →
configuration repositories (main: group, host; the host configuration
repository; then the layered ones) → `roles.yml` → `vars.yml` → the
`secrets` role → Vault. `extra_roles` are collected in that order too,
duplicates skipped: the `group_vars` files of the host groups, the
`host_vars`, the layered repositories, the host configuration repository,
then `/etc/ansible-gitops/roles.yml`.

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

## Secrets store

Secrets come from a secrets store instead of a file on every device. The
`secrets` role runs before every other role on each `ansible-pull` run,
reads the secrets for the host and exposes every key as an ordinary
variable — roles never know where a secret came from. Nothing is written
to disk, every task that touches a secret value runs with `no_log`, and
only key names are reported, never values.

The backend is `secrets_backend`; its address, paths and the first
credential are configured on the device only — settings in
`/etc/ansible-gitops/roles.yml`, the credential in
`/etc/ansible-gitops/vars.yml` (both root-only):

```yaml
# /etc/ansible-gitops/roles.yml
secrets_backend: openbao
secrets_openbao_url: https://openbao.example.com:8200
secrets_openbao_auth_method: token
```

```yaml
# /etc/ansible-gitops/vars.yml
secrets_openbao_token: "hvs...."        # placed by hand, the one secret on the device
```

With OpenBao (or any Vault KV v2 compatible API) a path holds a map of
variable names to values, e.g. `secret/ansible/<hostname>`:

```bash
bao kv put secret/ansible/host-01 portainer_telegram_bot_token="123456:ABC-DEF..." netbird_setup_key="..."
```

Several paths can be read (`secrets_openbao_paths`, default
`ansible/<hostname>`), later ones override earlier ones — one shared path
plus one per host is the usual split. Authentication: a `token` (use a
periodic token or one with a policy limited to the host's paths),
`userpass` or `approle`; the credential for the store is the only secret
placed on the device by hand. When the store cannot be reached, a path is
missing or access is denied, the run fails with the path and the HTTP
status (never a value); `secrets_required: false` turns that into a
warning and applies the configuration without those secrets. All
variables: [`roles/secrets/README.md`](roles/secrets/README.md).

Backends:

- `file` (default) — the secrets live in `/etc/ansible-gitops/vars.yml`,
  which `local.yml` loads. Devices set up before the secrets store keep
  working unchanged; to migrate, move a variable to the store and set
  `secrets_backend: openbao` on the device. A key present in both takes the
  value from the store.
- `openbao` — as described; works with HashiCorp Vault KV v1/v2 as well.
- Any other store is one task file away:
  `roles/secrets/tasks/backends/<name>.yml` sets the fact
  `gitops_secrets` (a dict of variables, `no_log` on every task that
  touches values) and the name goes into `secrets_backends` — that is the
  whole contract for SOPS+age, Infisical, 1Password, GitLab or anything
  else with an API.

Secrets read from the store override every other source, `vars.yml`
included.

## Local roles

A device can extend its role list locally, without a commit to this repo or
to the host configuration repository: list extra roles in
`/etc/ansible-gitops/roles.yml` (root-only, `chmod 600`). `local.yml` loads
it before applying roles and appends them to `extra_roles` from the
`host_vars` files (after the repository lists, duplicates skipped):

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
variable set in both files takes the value from `vars.yml`; keys of
`roles.yml` win over the host configuration repository. Both files are
outside the repo and survive ansible-pull runs untouched. A sample:
[`examples/roles.yml.example`](examples/roles.yml.example).

## External roles

Roles from Ansible Galaxy or a git repository are declared in a
requirements file (format of `ansible-galaxy`) and applied by name, like repo
roles. Three files are read, all optional, missing files are skipped:

- `requirements.yml` in the repo — for roles referenced from `host_vars`;
- `requirements.yml` in the root of the host configuration repository —
  external roles used by that configuration, no commit to this repo needed;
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
the role to `extra_roles` (host configuration repository, public `host_vars`
or `/etc/ansible-gitops/roles.yml`) by its name, its variables go to the
`host_vars` files, `roles.yml` or `vars.yml`:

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

The value overrides the `host_vars` files and the role default and takes
effect on the next `ansible-pull` run (the service unit is re-rendered).
Remove the line to return to `main`. Note that the branch must contain
`local.yml` and the roles it applies — switching to a branch that lacks a
role listed in `extra_roles` fails the run until the branch is switched
back.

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
| [`secrets`](roles/secrets/) | secrets from a secrets store (OpenBao) or the device `vars.yml`, loaded as variables before every other role |
| [`host_config`](roles/host_config/) | syncs the host configuration repository (`group_vars`/`host_vars`, role assignments) and loads it before the roles |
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
| [`pikvm`](roles/pikvm/) | PiKVM (ustreamer + kvmd + Web UI) on the Radxa Zero 3 HDMI-in pipeline, USB OTG HID by default (not together with `radxa_i2c3`), optional H.264 serving (`pikvm_h264_enabled`) for an external encoder role |
| [`mpp_bridge`](roles/mpp_bridge/) | MPP H.264 bridge for PiKVM from the release artifact of pikvm-mpp-bridge: hardware H.264 on Rockchip boards with `/dev/mpp_service`, runs after `pikvm` |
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
examples/host-config/           skeleton of the host configuration repository
host_vars/rpi-01.yml.example   per-device variables and list of roles (example only)
roles/secrets/                  secrets from OpenBao or the device vars.yml, exposed as variables
roles/host_config/              syncs and loads the host configuration repository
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
roles/mpp_bridge/               MPP H.264 bridge for PiKVM from a release artifact, Rockchip boards with /dev/mpp_service
roles/wifi_hotspot/             Wi-Fi fallback hotspot with captive portal in docker
roles/wifi_stability/           watchdog + AIC8800 wifi freeze mitigations
roles/swap/                     swap file on any common Linux filesystem + Armbian zram swap
roles/cron/                     generic cron jobs from device secrets
roles/proxmox_arm/              Proxmox VE (arm64) on top of Raspberry Pi OS / Armbian Trixie
roles/<other>/                  your device roles (users, packages, services)
```
