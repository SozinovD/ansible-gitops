# gitops_repos

Layers extra git repositories on top of the one `ansible-pull` clones:
their `group_vars`/`host_vars` override the repository variables, their
roles are applied by an aliased name, and every repository can use its own
credential (SSH key or HTTPS token). The role runs in `pre_tasks` of
`local.yml`, before `roles.yml` and `vars.yml` are read.

## What it does

- Reads `gitops_repos_file` (`/etc/ansible-gitops/repos.yml`, root-only);
  a missing file turns the feature off and existing hosts keep working.
- `config_repo` points `ansible-pull` at another configuration repository
  (`url`, `version`, `credential`): the role sets `ansible_pull_repo_url`,
  `ansible_pull_checkout` and the key path, the service unit is re-rendered
  on the same run. The device still runs this repository's `local.yml`; the
  new one is pulled on the next run.
- `repos` are cloned into `gitops_repos_dir/<name>` (`force: true`, so local
  edits are discarded). A repository that cannot be fetched keeps its
  previous checkout and produces a warning; without a checkout it is left
  out of the run.
- Each repository gets an `alias`: its roles are symlinked from
  `gitops_repos_roles_dir` (the `roles_path` of `ansible.cfg`) as
  `<alias>.<role>`, so names of different repositories never collide. A
  repository with `roles/<role>/tasks/main.yml` is a role collection, a
  repository with `tasks/main.yml` at its root is a single role named after
  the directory. Links of dropped repositories and roles are removed.
- Variables of a repository are loaded from `group_vars/all.yml`, the
  `group_vars/<group>.yml` files of the host groups and
  `host_vars/<hostname>.yml` (`local.yml` does this part, see
  [includes/layered_repo.yml](../../includes/layered_repo.yml)): later files
  win per key and override the main repository. `extra_roles` from all files
  are appended in file order; a role the repository contains itself may be
  written without its alias (`demo` is applied as `work.demo`), other names
  must be written as they resolve (`common`, `work.demo`).
  `secrets: true` marks a repository whose `host_vars/<hostname>.yml` wins
  over `vars.yml` (a private repository that keeps the host's secrets).
- Credentials live in `gitops_repos_creds_dir/<name>` (root-only, written by
  the TUI): an SSH private key, or two lines `user` and `token` for HTTPS.
  SSH keys are passed as `key_file`; for HTTPS the role renders the helper
  `gitops_repos_askpass` that answers `GIT_ASKPASS` prompts by git host, and
  `ansible-pull` gets it through `ansible_pull_git_askpass` (so
  `ansible-galaxy` role installs use the same credentials). One HTTPS
  credential per git host: the prompts carry only the host.

Variables are checked before anything is cloned: unique names and aliases,
a credential per referenced repository, credential files present, one HTTPS
credential per host.

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `gitops_repos_file` | `/etc/ansible-gitops/repos.yml` | repositories, credentials and `config_repo` |
| `gitops_repos_dir` | `/var/lib/ansible-gitops/repos` | checkouts of the layered repositories |
| `gitops_repos_roles_dir` | `/var/lib/ansible-gitops/roles` | directory of the `<alias>.<role>` links (`roles_path`) |
| `gitops_repos_creds_dir` | `/etc/ansible-gitops/creds` | credential files, one per credential name |
| `gitops_repos_askpass` | `/etc/ansible-gitops/git-askpass` | generated `GIT_ASKPASS` helper |
| `gitops_repos_owner` | `root` | owner of the created files |
| `gitops_repos_group` | `root` | group of the created files |
| `gitops_repos_ssh_opts` | `-o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new` | ssh options of the layered clones |

Facts for `local.yml`: `gitops_repos_synced` (name, alias, `secrets`,
`changed` of every synchronized repository), `gitops_repos_failed`,
`gitops_repos_role_owner` (role name → alias).

Sample: [`examples/repos.yml.example`](../../examples/repos.yml.example).
