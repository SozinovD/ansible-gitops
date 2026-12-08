# external_roles

Installs roles from Ansible Galaxy and git repositories so `local.yml` can
apply them like repo roles: listed in `extra_roles` by name, resolved through
`roles_path` ([ansible.cfg](../../ansible.cfg) in the repo root).

## What it does

- Reads the requirements files listed in `external_roles_requirements`
  (missing files are skipped): `requirements.yml` in the repo, the
  device-local `/etc/ansible-gitops/requirements.yml` and
  `requirements.yml` in the root of the host configuration repository
  (see the `host_config` role).
- Installs them with `ansible-galaxy role install --force` into
  `external_roles_dir`, outside the `ansible-pull` checkout, which is reset
  on every run. A requirements file is processed only when its content
  changed since the last successful install (a copy is kept in
  `external_roles_state_dir`), so an unchanged list costs no network and a
  version bump reinstalls the roles of that file.
- If `ansible-galaxy` fails, the state directory is removed so the next run
  retries the install.
- Roles dropped from a requirements file stay on the disk; delete the
  directory from `external_roles_dir` to free it.

The role runs before `extra_roles` are applied, so a role can be used in
`host_vars` on the same run it is declared. A repo role with the same name
wins over the external one.

## Variables

Defaults in [defaults/main.yml](defaults/main.yml):

| Variable | Default | Description |
| --- | --- | --- |
| `external_roles_dir` | `/var/lib/ansible-gitops/roles` | where the roles are installed; must match `roles_path` in `ansible.cfg` |
| `external_roles_state_dir` | `/var/lib/ansible-gitops/requirements` | copies of the applied requirements files |
| `external_roles_requirements` | `{{ playbook_dir }}/requirements.yml`, `/etc/ansible-gitops/requirements.yml`, `{{ host_config_dir }}/requirements.yml` | requirements files to install, in `ansible-galaxy` format |

## Dependencies

None. Needs `ansible-galaxy` and `git`, installed by the `ansible_pull` role.
