# AGENTS.md

Guidelines for AI coding agents working in this repo.

## What this repo is

Self-managed configuration for Linux hosts (Debian, Ubuntu, Raspberry Pi OS,
Armbian; amd64 or arm64) based on
`ansible-pull`. Each device pulls this repo on a systemd timer and applies
`local.yml` to itself: inventory is `<hostname>,`. Which roles a device runs
and with which variables comes from a separate host configuration repository
(`group_vars`/`host_vars`, synced by the `host_config` role), secrets from a
secrets store (`secrets` role) or `/etc/ansible-gitops/vars.yml` on the
device; `host_vars/` here only holds an example. There is no control server
and typically no live device attached — changes are validated statically,
real-device behavior is verified by the user after merge.

Communication with the user: concise, in Russian.

## This repository is public

It contains roles and usage examples only: `examples/`, `*.example` files,
role defaults, templates and documentation. Nothing about a real setup
belongs in the working tree (history is not rewritten): no hostnames, IP or
MAC addresses, SSIDs, user names of real hosts, addresses, URLs or domains
of a private infrastructure, its topology, device identifiers (serial
numbers, chat or bot IDs), secrets or fragments of them. Examples use
placeholders — `example.com`, `192.0.2.x` / `198.51.100.x` / `203.0.113.x`,
RFC 1918 ranges, `change-me`, `me`, `host-01` — and the real configuration
lives in three parts:

1. **Roles** — this repository: what a role does, its defaults, nothing
   host-specific.
2. **Host configuration repository** — a separate git repository (private on
   a public forge or on a LAN git server): `group_vars/`, `host_vars/`,
   `requirements.yml`, role assignments. Skeleton:
   `examples/host-config/`. Never vendored into this repo.
3. **Secrets** — OpenBao (or another store behind the `secrets` role) or,
   during migration, `/etc/ansible-gitops/vars.yml` on the device.

Everything that points a device at the last two (URLs, keys, the first
credential) lives on the device, in `/etc/ansible-gitops/roles.yml` and
`vars.yml`. When a change adds an example, use placeholders; when something
in the tree looks like real infrastructure, move it to an example with
placeholders.

## Ansible conventions

- Modules: always FQCN (`ansible.builtin.copy`, not `copy`).
- File modes as quoted strings (`mode: "0644"`), no comments in code.
- Role layout: `defaults/`, `tasks/`, `meta/`, plus `handlers/` and
  `templates/` when needed. Every role ships its own `README.md`
  (description, variables table, dependencies).
- Role variables are prefixed with the role name
  (`wifi_hotspot_ap_ssid`, `pisugar_model`); defaults belong in
  `defaults/main.yml`, never hardcoded in tasks.
- Compose-deploy pattern for services (see `roles/portainer`,
  `roles/hermes_agent`, `roles/wifi_hotspot`):
  1. defaults: `<role>_image`, `<role>_compose_dir`, `<role>_restart_policy`, ...;
  2. `templates/docker-compose.yml.j2` rendered into `<role>_compose_dir`;
  3. `ansible.builtin.command: docker compose --project-directory <dir> up
     --detach --pull always --remove-orphans` with
     `changed_when: (stdout ~ stderr) is search('Created|Recreated|Started')`;
  4. `meta/main.yml`: `dependencies` on `docker` where applicable.
  5. `tasks/remove.yml`: `stat` the compose file, then
     `docker compose --project-directory <dir> down --remove-orphans`
     (`changed_when: (stdout ~ stderr) is search('Removed|Stopping|Stopped')`)
     and `file: state: absent` for the compose dir; keep data volumes and
     data directories. Roles deployed via Portainer API (see
     `roles/portainer_telegram`) remove their stack instead.
- Device variables and secrets never live in this repo nor in the host
  configuration repository. They go to `/etc/ansible-gitops/vars.yml`
  (root-only 600), which `local.yml` loads via `include_vars` before applying
  roles — roles read them as ordinary vars — or to the secrets store, read by
  the `secrets` role before every other role. Keep `examples/vars.yml.example`
  in sync when a role adds a variable.
- `roles/host_config` syncs the host configuration repository into
  `/var/lib/ansible-gitops/host-config` (outside the ansible-pull checkout)
  and loads its `group_vars`/`host_vars` from `local.yml` pre_tasks;
  `host_config_*` settings live on the device (`roles.yml`, example in
  `examples/roles.yml.example`). Its variables override role defaults,
  `vars.yml` overrides them. The skeleton of such a repository is
  `examples/host-config/` — keep it and root README "Host configuration
  repository" in sync with the role. The repository is never applied on the
  agent's machine: only its loading is tested (see Testing limitations).
- `roles/secrets` exposes every key of the store as a variable with `set_fact`
  (so a store value wins over `vars.yml`), writes nothing to disk and runs
  every task that touches a value with `no_log`; reports name keys, never
  values. A new backend is `tasks/backends/<name>.yml` setting the fact
  `gitops_secrets` (dict) plus the name in `secrets_backends`
  (`vars/main.yml`); `secrets_*` settings live on the device. Failures list
  path and HTTP status only; `secrets_required: false` turns them into a
  warning.
- Roles from Ansible Galaxy or git repositories (external roles) are not
  vendored into `roles/`: they are declared in `requirements.yml` format
  (repo root or `/etc/ansible-gitops/requirements.yml` on the device) and
  installed by `roles/external_roles` into the `roles_path` directory set in
  the root `ansible.cfg`. Keep both paths in sync; a repo role with the same
  name wins over the external one. A `requirements.yml` in the root of the
  host configuration repository is read as well (`external_roles_requirements`).
- Local role list (`/etc/ansible-gitops/roles.yml`, optional on the device) is
  merged into `extra_roles` by a `set_fact` in `local.yml` pre_tasks:
  appended after the `host_vars` list (public `host_vars` plus the lists of
  the host configuration repository, see `roles/host_config`), duplicates
  skipped, order preserved
  (`+` and `| reject('in', ...) | list`; `| difference(...)` and
  `| union(...)` are set based and shuffle the order, and role application
  order matters). The same file's `remove_roles` list is merged the same
  way (host_vars override allowed). For every role in `remove_roles`
  `local.yml` runs `roles/<name>/tasks/remove.yml` via `include_role` (roles
  without that file are skipped with a warning) and excludes them from the
  apply loop — removal wins when a role is in both lists. New roles should
  ship `tasks/remove.yml` when they create host-side artifacts; see the
  compose-deploy pattern above. An `ansible_pull_checkout` key in that file
  overrides the branch the device pulls (set_fact in the same pre_tasks,
  wins over `host_vars` and role defaults). Every other key of `roles.yml`
  becomes a top-level variable unless `vars.yml` already defines it
  (set_fact, so it wins over the host configuration repository).

  A variable defined in both the configuration repository and `roles.yml`
  takes the value from `roles.yml`; `vars.yml` beats both.
- Layered repositories (`/etc/ansible-gitops/repos.yml`, `roles/gitops_repos`,
  variables loaded by `includes/layered_repo.yml`): each repository has an
  `alias`, its roles are linked into the `roles_path` as `<alias>.<role>`;
  one HTTPS credential per git host. Secrets store: `roles/gitops_secrets`
  (`vault.yml`, Vault KV v1/v2), highest variable precedence. Host groups:
  `/etc/ansible-gitops/inventory` sets `ansible_pull_inventory`.
- `tui/` is the whiptail menu over these device files (`tui/README.md`). A
  new device-side file or key needs both sides: the role or `local.yml`
  pre_tasks that read it and the screen in `tui/lib/ui_*.sh` that writes it;
  YAML is edited through `tui/gitops_yaml.py` (top-level keys only).
- Executing tests (the TUI in a pty, load-mode playbooks) never run on the
  workstation or on a production host's real config: `tui/tests/remote.sh`
  copies the tree to a device and runs `tui/tests/smoke.sh` and
  `tui/tests/load_mode.py` in temp dirs (the load-mode harness overrides
  every default of `gitops_repos` and refuses the real paths). The one
  exception, `tui/tests/kvm_e2e.sh`, is started on the workstation and only
  drives: it asks the API of the PiKVM from here and starts the TUI on a
  free virtual terminal of the device over ssh. Locally only
  `bash -n`, the YAML parse and `--syntax-check`.

## Adding a role: checklist

1. `roles/<name>/` with defaults/tasks/meta (+ handlers/templates) following
   the conventions above; `meta/main.yml` galaxy_info: author `SozinovD`,
   license MIT, platforms Debian bookworm + Ubuntu noble.
2. `roles/<name>/README.md` with a variables table.
3. Root `README.md`: add a row to the "Roles" table and a line to
   "Repo structure".
4. Override examples (if any) → `host_vars/rpi-01.yml.example`,
   `examples/roles.yml.example`, `examples/vars.yml.example` — placeholders
   only.
5. Validate (commands below), then follow the git flow.

## Validation

Mirror of `.github/workflows/ci.yml`:

```bash
python3 -m pip install ansible-core pyyaml

# YAML parse of every file (same script as CI)
python3 - <<'PY'
import glob, yaml
files = set()
for pattern in ("*.yml", "*.yaml", "**/*.yml", "**/*.yaml"):
    files.update(glob.glob(pattern, recursive=True))
for f in sorted(files):
    if f.startswith((".git/", ".github/")):
        continue
    list(yaml.safe_load_all(open(f)))
print(f"checked {len(files)} yaml files")
PY

# Syntax-check local.yml plus every role
{
  printf -- "---\n- name: CI syntax check\n  hosts: all\n  become: true\n  roles:\n"
  for d in roles/*/; do printf "    - %s\n" "$(basename "${d}")"; done
} > "${TMPDIR:-/tmp}/gitops-all-roles-$$.yml"
ANSIBLE_ROLES_PATH=roles ansible-playbook --syntax-check -i "localhost," -c local local.yml
ANSIBLE_ROLES_PATH=roles ansible-playbook --syntax-check -i "localhost," -c local "${TMPDIR:-/tmp}/gitops-all-roles-$$.yml"
```

Note: with ansible-core ≥ 2.22 use `-i "localhost," -c local`;
`-i "localhost ansible_connection=local,"` fails with
"hostname contains invalid characters".

## Git and CI

- Default branch `main`. Feature branches in English kebab-case, based off a
  fresh `main`. Commit messages: imperative, one line.
- Commits and pushes to feature branches need no approval; ask before
  creating a PR. Never push to `main` — changes land there through PRs only;
  the user merges PRs on GitHub (`gh` CLI is not used). PR link after push:
  `https://github.com/SozinovD/ansible-gitops/pull/new/<branch>`.
- On the T3 Code host, push with the T3 tool `pull_request_create` (it pushes
  the branch and opens a PR; `draft: true` for a test push). The GitHub token
  stored in T3 covers only the GitHub API; git transport goes over SSH with a
  repo-scoped deploy key (`origin` is `git@github.com:SozinovD/ansible-gitops.git`),
  the token itself never goes to the host.
- After a merge: `git switch main && git pull`, then verify the new tag.
- Versioning is tag-driven, no manual bumps: every PR merged to `main` and
  every direct push to `main` is auto-tagged `vX.Y.Z` by
  `.github/workflows/release.yml` (patch +1 per commit,
  computed from first-parent commit count). `ci.yml` builds a versioned zip
  artifact of the repo; config-only repo — no release artifacts.
- Expect the next tag to be the current top tag + 1 patch; flag if a merge
  or direct push did not produce it.

## Testing limitations

No live target hosts in the loop: no molecule tests. Functional checks are
ad-hoc playbooks in a temp dir — prefer `-i "localhost," -c local`
local-connection runs for anything that must actually execute.

Never run `local.yml`, a role of this repo or a copy of them against the
machine you are working on: the real role lists of a device would be applied
to it (this happened once: `common` and `docker` got installed on the agent
host). An ad-hoc playbook is built from `local.yml` with `/etc/ansible-gitops`
redirected to the temp dir, `become` removed and only these modes:

- **load** — pre_tasks, the `secrets` role and a `debug` report; nothing
  else is applied. Safe with any host configuration repository, including a
  real one.
- **marker** — load plus `extra_roles`, behind an `assert` that every role
  matches `^gitops_test_`; the test roles only write marker files into the
  temp dir. Never point it at a real host configuration repository.

Otherwise limit yourself to `--syntax-check`, `--check` and YAML parsing.
The harness of the `host_config`/`secrets` work (`/tmp/gitops-test/run.sh`,
`make_test_playbook.py`, `openbao_mock.py`) is the reference for this
pattern; it is not part of the repo.
