# gitops-tui

Menu over the device-side configuration of ansible-gitops, run on the device
as root: `sudo gitops-tui`. Plain `bash` with `whiptail` (util-linux) and
`python3` with PyYAML — both are already there wherever ansible is; the
`gitops_tui` role links the command into PATH.

Everything the TUI writes lives in `/etc/ansible-gitops` (root, 0600) and is
applied by `local.yml` on the next ansible-pull run; the menu only edits
files and talks to git and Vault, it never runs the playbook itself.

## Screens

| Screen | What it does | Files |
| --- | --- | --- |
| Роли | search by name, description or README text over the roles of the repository, the Galaxy roles and the layered repositories; role card with defaults and values in effect; add on this host, exclude, override or reset variables | `roles.yml`, `vars.yml`, `vault.yml` |
| Репозитории | the main configuration repository, layered repositories and their credentials (SSH key generated or imported, HTTPS token); access check with `git ls-remote` | `repos.yml`, `creds/<name>` |
| Хранилище секретов | Vault wizard, connection test, keys of the host (list, add, change, delete) kept in Vault; without Vault the keys are kept in `vars.yml` | `vault.yml`, Vault |
| Группы хоста | groups of the host, the roles each group brings | `inventory` |
| Хост | timer state, last run, a run started now, journal, the role list with sources | — |

Search and lists: start typing in a whiptail list to jump to the entry.
Esc goes back one level.

## Files of a device

| File | Written by | Read by |
| --- | --- | --- |
| `roles.yml` | Роли (`extra_roles`, `remove_roles`, variable overrides) | `local.yml` |
| `vars.yml` | Роли (secrets, when Vault is not configured) | `local.yml` |
| `repos.yml`, `creds/<name>` | Репозитории | `gitops_repos`, `local.yml` |
| `vault.yml` | Хранилище секретов | `gitops_secrets` |
| `inventory` | Группы хоста | ansible-pull (`ansible_pull_inventory`) |

The device paths can be moved with the environment variables
`GITOPS_ROOT`, `GITOPS_STATE` and `GITOPS_CHECKOUT` (tests run the TUI
against a temporary directory this way; a non-default `GITOPS_ROOT` also
drops the root check).

## Layout

```
gitops-tui          entry point: checks, the main menu
lib/common.sh       paths, whiptail wrappers, YAML wrappers
lib/roles.sh        role catalog (repository, Galaxy, layered repositories)
lib/repos.sh        repos.yml and credentials, git access check
lib/secrets.sh      Vault and vars.yml data layer
lib/groups.sh       inventory and group_vars
lib/ui_*.sh         one file per screen
gitops_yaml.py      edits top-level keys of a YAML file, the rest of the text is kept
role_info.py        role metadata: card, catalog scan
role_state.py       roles and variables in effect, with their sources
vault.py            Vault KV v1/v2 client (standard library only)
tests/              the test suite, see below
```

## Tests

Executing tests never run on a workstation: they go to a device (over ssh,
in a temporary copy under `$HOME`), see `tests/remote.sh`. The one started
on the workstation, `tests/kvm_e2e.sh`, only drives: the API of the PiKVM
is asked from here, the TUI runs on the device. Static checks are local:
`bash -n` and the YAML parse.

```
bash tui/tests/remote.sh device-01 --bg               # sync the tree, smoke + load mode in the background
bash tui/tests/remote.sh device-01 --log              # log tail and status
PIKVM_URL=https://kvm-01 bash tui/tests/kvm_e2e.sh device-01   # sync the tree, the KVM step from the workstation
```

`device-01` and `kvm-01` stand for ssh destinations: the user and the key
of each host come from `~/.ssh/config` or from `GITOPS_SSH_OPTS`
(`remote.sh`) and `SSH_OPTS` (`kvm_e2e.sh`).

1. `tests/smoke.sh` — walks the menus in a pty (`tests/tty_run.py`) against
   a temporary root: search, add a role, override a variable, add a
   repository, the Vault wizard and a key, a host group.
2. `tests/load_mode.py` — runs the `pre_tasks` of `local.yml` with every
   device path overridden into a temp dir and checks the role list, the
   variable precedence, the layered repositories (with a local git server
   asking for Basic auth), the alias links and Vault (`tests/vault_mock.py`).
   Nothing is applied.
3. `tests/kvm_e2e.sh DEVICE` — the last step, started on the workstation:
   the PiKVM (the KVM of the device, `PIKVM_URL`) is driven over its API
   from here, the TUI is started on a free virtual terminal of the device
   over ssh, the keys go over the HID of the PiKVM and the frames of its
   streamer are compared block by block with `tests/jpeg_dc.py`
   (`tests/kvm_ws.py` keeps a WebSocket session open: the streamer captures
   only for a connected client). The login of the PiKVM Web UI comes from
   `PIKVM_USER` and `PIKVM_PASS` or, without them, from
   `/etc/ansible-gitops/vars.yml` of the PiKVM host over ssh
   (`pikvm_admin_user`, `pikvm_admin_password`).
