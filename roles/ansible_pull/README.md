# ansible_pull

Installs ansible and the systemd service + timer that keep the device in sync
with this repo via `ansible-pull` (the self-management core of ansible-gitops).
This is the only role `local.yml` applies unconditionally.

## What it does

- Installs `ansible` and `git` via the system package manager.
- Installs `ansible-pull.service` / `ansible-pull.timer` from the
  [template](templates/) and enables the timer
  (every `ansible_pull_interval`, catch-up after downtime).
- Optionally installs a read-only deploy key for private repos: the content
  (`ansible_pull_deploy_key`) is written to `ansible_pull_key_path`, both must
  be set; nothing is created without them.
- Serializes playbook runs: the service takes an `flock` on
  `ansible_pull_lock_file` before running `ansible-pull`, and `bootstrap.sh`
  takes the same lock for its first run, so the first run and a timer run
  that elapse at the same time (the timer fires right after boot) never
  apply `local.yml` concurrently; the second one waits.

## Variables

Defaults in [defaults/main.yml](defaults/main.yml):

| Variable | Default | Description |
| --- | --- | --- |
| `ansible_pull_repo_url` | `https://github.com/SozinovD/ansible-gitops.git` | repo to pull |
| `ansible_pull_checkout` | `main` | branch to track |
| `ansible_pull_playbook` | `local.yml` | playbook to apply |
| `ansible_pull_inventory` | `"{{ ansible_facts['hostname'] }},"` | inventory (the device itself) |
| `ansible_pull_workdir` | `/var/lib/ansible-pull` | checkout directory |
| `ansible_pull_interval` | `30min` | timer interval |
| `ansible_pull_on_boot_sec` | `5min` | first run after boot |
| `ansible_pull_randomized_delay` | `5min` | jitter |
| `ansible_pull_only_changed` | `false` | run the playbook only when the repo changed |
| `ansible_pull_clean` | `true` | `-C` flag for ansible-pull |
| `ansible_pull_deploy_key` | `""` | private deploy key content; empty = skip |
| `ansible_pull_key_path` | `""` | where to store it, required with the key (e.g. `/etc/ansible-pull/id_ed25519`, where `bootstrap.sh` puts it) |
| `ansible_pull_lock_file` | `/run/lock/ansible-gitops.lock` | `flock` file held for the whole run, shared with `bootstrap.sh` |

`ansible_pull_checkout` can also be pinned per device without a commit, in
`/etc/ansible-gitops/roles.yml` — see root README "Pull branch".

The service runs `ansible-playbook` from the checkout directory, so the
root `ansible.cfg` of the repo applies to the run (`roles_path` with the
directory of external roles, see root README "External roles").

## Dependencies

None.
