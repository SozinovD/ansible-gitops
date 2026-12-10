# AGENTS.md

Guidelines for AI coding agents working in this repo.

## What this repo is

Self-managed configuration for Linux hosts (Debian, Ubuntu, Raspberry Pi OS,
Armbian; amd64 or arm64) based on
`ansible-pull`. Each device pulls this repo on a systemd timer and applies
`local.yml` to itself: inventory is `<hostname>,`, per-device variables live in
`host_vars/<hostname>.yml`. There is no control server and typically no live
device attached — changes are validated statically, real-device behavior is
verified by the user after merge.

Communication with the user: concise, in Russian.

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
- Device variables and secrets never live in this repo. They go to
  `/etc/ansible-gitops/vars.yml` (root-only 600), which `local.yml` loads via
  `include_vars` before applying roles — roles read them as ordinary vars.
  Keep `examples/vars.yml.example` in sync when a role adds a variable.
- Roles from Ansible Galaxy or git repositories (external roles) are not
  vendored into `roles/`: they are declared in `requirements.yml` format
  (repo root or `/etc/ansible-gitops/requirements.yml` on the device) and
  installed by `roles/external_roles` into the `roles_path` directory set in
  the root `ansible.cfg`. Keep both paths in sync; a repo role with the same
  name wins over the external one.
- Local role list (`/etc/ansible-gitops/roles.yml`, optional on the device) is
  merged into `extra_roles` by a `set_fact` in `local.yml` pre_tasks:
  appended after the `host_vars` list, duplicates skipped, order preserved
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
  becomes a top-level variable unless `vars.yml` already defines it.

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
4. Override examples (if any) → `host_vars/rpi-01.yml.example`.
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
ad-hoc playbooks in a temp dir (see `local.yml` pre_tasks for the
include_vars/set_fact merge test pattern) — prefer `-i "localhost," -c local`
local-connection runs for anything that must actually execute.
