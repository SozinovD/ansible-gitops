# gitops_tui

Puts `gitops-tui` into PATH: a whiptail menu over the device-side
configuration of this repository, run on the device as root
(`sudo gitops-tui`). Needs nothing beyond `bash`, `whiptail` (util-linux),
`git` and `python3` with PyYAML — all present wherever ansible is.

## What it does

- Links `/usr/local/bin/gitops-tui` to [tui/gitops-tui](../../tui/gitops-tui)
  in the ansible-pull checkout, so the TUI is always the version of the
  pulled branch.
- Screens: roles (search over the repository, the external and the layered
  roles, add or exclude on this host, override variables), repositories
  (the main configuration repository, layered ones and their credentials),
  secrets store (Vault), host groups, host status.
- Everything the TUI writes lives in `/etc/ansible-gitops` (root 0600):
  `roles.yml`, `vars.yml`, `repos.yml`, `secrets.yml`, `inventory`,
  `creds/`. The playbook applies them on the next ansible-pull run; see the
  root README.

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `gitops_tui_source` | `/var/lib/ansible-pull/tui` | the `tui` directory of the checkout |
| `gitops_tui_target` | `/usr/local/bin/gitops-tui` | the command in PATH |
