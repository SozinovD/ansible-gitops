# host_config

Syncs the host configuration repository — a separate git repository that
says which hosts exist, which roles each one runs and with which non-secret
variables — and loads its `group_vars`/`host_vars` before the roles run.
`local.yml` includes it from `pre_tasks`, before `/etc/ansible-gitops/vars.yml`
and the secrets are loaded; without `host_config_repo_url` it does nothing.
Layout of the repository: root README "Host configuration repository" and
[examples/host-config](../../examples/host-config/).

## What it does

- Keeps a checkout in `host_config_dir`, outside the `ansible-pull` checkout
  that is reset on every run. First run: `git init` and the `origin` remote;
  every run: `git fetch --prune origin`, then `git checkout --force --detach`
  of `host_config_repo_version`. A branch is followed on the remote
  (`origin/<branch>`), a tag or a commit is checked out as is; the work tree
  has no local branches, so a branch deleted upstream fails loudly instead
  of silently keeping a stale copy. When `host_config_repo_url` changes, the
  remote is pointed at the new address.
- Access to the repository: anonymous; an SSH key — `host_config_ssh_key`
  written root-only to `host_config_ssh_key_path`, or an existing key at
  that path (e.g. the ansible-pull deploy key `/etc/ansible-pull/id_ed25519`)
  — passed to git as `GIT_SSH_COMMAND` with `host_config_ssh_options`; or
  an HTTPS token (`host_config_repo_token` with `host_config_repo_user`)
  stored in a root-only git credential store (`host_config_credentials_file`),
  never in the URL. Tasks that handle the key or the token run with `no_log`.
- When the repository cannot be fetched or the version does not exist, a
  checkout that already exists is kept with a warning naming the reason and
  the commit; without a checkout the run fails instead and the next run
  retries. A changed commit is reported.
- Loads, with `include_vars`, `group_vars/all.yml`, then
  `group_vars/<group>.yml` of every group in `host_groups` (from
  `host_vars/<hostname>.yml`), then `host_vars/<hostname>.yml`; a later file
  overrides an earlier one. A missing host file or group file only warns.
- Merges `extra_roles` of the group files (in group order), then the host
  file, then the value that existed before (the public `host_vars`); duplicates
  are skipped. Every other key of the files becomes a variable.
- `requirements.yml` in the root of the repository is installed by the
  `external_roles` role (it is listed in `external_roles_requirements`).

Variables loaded here override role defaults; keys of
`/etc/ansible-gitops/roles.yml` (set as facts) override them,
`/etc/ansible-gitops/vars.yml` is loaded afterwards and overrides both, and
secrets from the secrets store override everything.

## Variables

Defaults in [defaults/main.yml](defaults/main.yml):

| Variable | Default | Description |
| --- | --- | --- |
| `host_config_repo_url` | `""` | repository URL (SSH `git@host:path.git`, HTTPS or anonymous); empty = no host configuration repository |
| `host_config_repo_version` | `main` | branch (followed on the remote), tag or commit to check out |
| `host_config_dir` | `/var/lib/ansible-gitops/host-config` | checkout directory |
| `host_config_group_vars_dir` | `{{ host_config_dir }}/group_vars` | `group_vars` directory of the checkout |
| `host_config_host_vars_dir` | `{{ host_config_dir }}/host_vars` | `host_vars` directory of the checkout |
| `host_config_ssh_key` | `""` | private key content for the repository; empty = use the key at `host_config_ssh_key_path` if it exists |
| `host_config_ssh_key_path` | `/etc/ansible-gitops/id_ed25519` | where the key is stored (root 0600) or which existing key to use, e.g. `/etc/ansible-pull/id_ed25519` |
| `host_config_ssh_options` | `-o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new` | ssh options of `GIT_SSH_COMMAND` |
| `host_config_repo_user` | `git` | user name of the HTTPS credential store entry |
| `host_config_repo_token` | `""` | HTTPS token; empty = no credential store entry |
| `host_config_credentials_file` | `/etc/ansible-gitops/git-credentials` | git credential store file (root 0600) |

## Dependencies

None. Needs `git`, installed by `bootstrap.sh` and the `ansible_pull` role.
