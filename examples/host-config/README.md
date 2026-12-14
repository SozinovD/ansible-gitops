# Host configuration repository

Skeleton of a host configuration repository for ansible-gitops: copy this
directory as the starting point of your own repository. The public
ansible-gitops repository ships the roles; this repository says which hosts
exist and which roles and variables each host gets. Secrets do not live
here: they come from the secrets backend (OpenBao) or, during migration,
from `/etc/ansible-gitops/vars.yml` on the device.

## Layout

```
group_vars/all.yml        variables for every host
group_vars/<group>.yml    variables for hosts listing <group> in host_groups
host_vars/<hostname>.yml  variables and roles of one host (file name = hostname)
```

Keys of `host_vars/<hostname>.yml`:

| Key | Description |
| --- | --- |
| `host_groups` | groups whose `group_vars/<group>.yml` apply to the host |
| `extra_roles` | roles to apply, in order (repo roles, external roles by name) |
| `remove_roles` | roles to remove (`tasks/remove.yml`), removal wins over `extra_roles` |
| `ansible_pull_checkout` | branch of ansible-gitops the device pulls |
| anything else | a variable the roles read |

## Loading

On every `ansible-pull` run the device syncs this repository (`git clone` /
`git fetch`, the branch, tag or commit from `host_config_repo_version`) and
loads, in this order: `group_vars/all.yml`, `group_vars/<group>.yml` for
each group of `host_groups`, then `host_vars/<hostname>.yml`. A later file
overrides an earlier one; the device-local `/etc/ansible-gitops/roles.yml`
and `vars.yml` override everything here; secrets from the secrets backend
override both.

`extra_roles` is merged instead of replaced: the `group_vars` list comes
first, the host file appends its own, `/etc/ansible-gitops/roles.yml`
appends last, duplicates are skipped. `remove_roles` is read from the host
file and from `roles.yml`.

`host_vars/host-02.yml` shows a PiKVM board with the Rockchip hardware H.264
encoder: `pikvm` for PiKVM with `pikvm_h264_enabled: true`, then `mpp_bridge`
for the encoder and the download location of its release artifact (the role
default is a placeholder, the device must be able to reach the real one).

A `requirements.yml` in the root declares external roles (Ansible Galaxy or
git) used by this configuration; it is installed like the other
requirements files.

When the repository is unreachable the device keeps the previous checkout
and warns; the very first run (no checkout yet) fails instead. A host
without a `host_vars/<hostname>.yml` gets only the group variables, with a
warning.
