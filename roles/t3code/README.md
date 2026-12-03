# t3code

[T3 Code](https://github.com/pingdotgg/t3code) server on the host, running as a
systemd user service: coding agents (Claude Code, Codex, OpenCode, ...) run on
the device and are driven from the desktop, web or mobile app.

## What it does

- Installs the self-contained `t3` CLI from the official release archive
  (`curl https://t3.codes/install.sh`, sha256-verified, no Node.js needed)
  for `t3code_user` — T3 Code must not run as root, so `ansible-pull` (root)
  only prepares the user and runs `t3` through `become_user`.
- Deploys `/usr/local/bin/t3` (`t3code_cli_wrapper`) that runs the CLI as
  `t3code_user` through sudo, so admin shells can use `t3` directly instead
  of `sudo -iu <t3code_user> t3 ...`.
- Enables lingering for the user so its systemd user manager starts at boot,
  then runs `t3 service install` (`~/.config/systemd/user/t3code.service`,
  `Restart=always`).
- Deploys a drop-in for that unit (`t3code.service.d/restart.conf`) that
  writes t3's restart marker before systemd stops the service, so the server
  keeps its T3 Connect tunnel on any restart. `t3 service restart` and
  `t3 update` write the marker themselves; a plain `systemctl --user restart
  t3code.service` does not, the server releases the tunnel on shutdown and
  re-creates it on start (about 30 s offline, clients show an expired
  session and have to reconnect).
- Renders `~/.t3/service.env` (read at service start): `T3CODE_PORT`,
  `T3CODE_HOST` or `T3CODE_LAN` and `t3code_env`. A change restarts the
  service.
- Keeps the version in sync on every run: `t3code_version: latest` runs
  `t3 update --channel <t3code_channel> --yes`, an exact version pins it.
  An update restarts the service, which interrupts running agent turns —
  pin a version if that matters. Downgrading to a version older than the
  one that last ran is refused by `t3` itself once the newer version has
  migrated the database in `~/.t3/userdata`.
- Registers directories from `t3code_projects` with `t3 project add` (the
  apps cannot add projects on a remote host yet).
- Optionally keeps the agents' skills in sync with a git repo on a systemd
  user timer: skills are linked into the agents' global skill directories,
  see "Skills sync".

## Remote access

By default the server listens on localhost only. Reach it from other devices
by binding to a private address (VPN) or the LAN:

- `t3code_host: 100.64.0.5` — listen on that address only (NetBird, Tailscale).
- `t3code_lan: true` — listen on all LAN and tailnet addresses.

Never expose the port to the internet: the interface runs arbitrary commands
as `t3code_user`. Then pair a client with a one-time code printed on the
device:

```bash
t3 pair
```

The `/usr/local/bin/t3` wrapper runs the CLI as `t3code_user`; with
`t3code_cli_wrapper: false` use `sudo -iu t3code t3 pair` instead.

For T3 Connect (relay, no VPN needed) sign in once as the user:

```bash
t3 up --connect --headless
```

Check the setup with `t3 status`. Restart the server with
`t3 service restart` (or the role's handler, which runs the same) — it keeps
the T3 Connect tunnel, so clients reconnect without signing in again.

## Providers

T3 Code needs at least one authenticated agent CLI on the host. Install and
sign in once as `t3code_user` (the server searches its login shell PATH,
`~/.local/bin` is on it), for example:

```bash
sudo -iu t3code
curl -fsSL https://claude.ai/install.sh | bash
claude auth login
```

API keys can go into `t3code_env` (`ANTHROPIC_API_KEY`, `OPENAI_API_KEY`)
from `/etc/ansible-gitops/secrets.yml` instead of an interactive login.
Agents commit as `t3code_user`, set `t3code_git_user_name` /
`t3code_git_user_email`.

## Skills sync

Optional. Keeps the agents' skills in sync with a git repo: a shallow
checkout in `t3code_skills_repo_dir` updated on a systemd user timer
(`t3code-skills-sync.timer`, default hourly) plus one initial sync during
the ansible-pull run. Every skill — a directory with a `SKILL.md` one or
two levels below the repo root (repo-root layout and a `skills/` subdirectory
both work) — is symlinked into each directory of `t3code_skills_link_dirs`:

- `~/.agents/skills` — the Agent Skills standard, read directly by Codex and
  OpenCode;
- `~/.claude/skills` — Claude Code (and OpenCode).

That is where t3 code's `$` skill picker and the agents themselves look for
user-scope skills. A skill with the same name that is not a symlink managed
by the sync is never touched; skills removed from the repo lose their link.

Both variables live in `/etc/ansible-gitops/secrets.yml`:

```yaml
t3code_skills_repo_url: "git@git.example.com:me/agent-skills.git"
t3code_skills_repo_key: "/home/t3code/.ssh/id_ed25519"
```

`t3code_skills_repo_url` is required and enables the sync; leave it empty to
turn the sync off (its artifacts are removed on the next run). The key path
is optional: with an empty `t3code_skills_repo_key` the sync tries without a
key, and if that does not work it fails. The key must exist and be readable
by `t3code_user` (a read-only deploy key is enough). A failed sync is
non-blocking: the initial sync during the ansible-pull run only prints a
warning, the sync service exits non-zero (visible in
`systemctl --user status t3code-skills-sync.service`) and the timer retries
on every tick.

Diagnostics:

```bash
sudo -iu t3code systemctl --user list-timers t3code-skills-sync.*
sudo -iu t3code systemctl --user start t3code-skills-sync.service
sudo -iu t3code journalctl --user -u t3code-skills-sync.service
```

## Variables

```yaml
t3code_host: 100.64.0.5
t3code_version: latest
t3code_projects:
  - /home/t3code/projects/ansible-gitops
t3code_git_user_name: t3code
t3code_git_user_email: me@example.com
```

| Variable | Default | Description |
| --- | --- | --- |
| `t3code_user` | `t3code` | user that runs T3 Code and the agents (created when missing) |
| `t3code_home` | `/home/<t3code_user>` | home of that user (must match an existing user's home) |
| `t3code_shell` | `/bin/bash` | login shell of a newly created user |
| `t3code_base_dir` | `<t3code_home>/.t3` | T3 home (`T3CODE_HOME`): userdata, runtime, `service.env` |
| `t3code_bin_dir` | `<t3code_home>/.local/bin` | where the `t3` launcher goes |
| `t3code_bin` | `<t3code_bin_dir>/t3` | `t3` launcher path |
| `t3code_cli_wrapper` | `true` | deploy `/usr/local/bin/t3` running the CLI as `t3code_user` (needs sudo) for admin shells |
| `t3code_cli_wrapper_path` | `/usr/local/bin/t3` | path of that wrapper |
| `t3code_service_env` | `<t3code_base_dir>/service.env` | rendered service environment file |
| `t3code_service_unit` | `<t3code_home>/.config/systemd/user/t3code.service` | systemd user unit path |
| `t3code_service_dropin_dir` | `<t3code_home>/.config/systemd/user/t3code.service.d` | drop-in directory of that unit |
| `t3code_service_dropin` | `<t3code_service_dropin_dir>/restart.conf` | drop-in that writes t3's restart marker before systemd stops the service (keeps the T3 Connect tunnel) |
| `t3code_version` | `latest` | `latest` (track the channel) or an exact `X.Y.Z` |
| `t3code_channel` | `stable` | release channel for `latest`: `stable` or `nightly` |
| `t3code_install_url` | `https://t3.codes/install.sh` | installer script |
| `t3code_installer` | `/tmp/t3code-install.sh` | local path of the downloaded installer |
| `t3code_install_env` | computed | environment for the installer run (`T3CODE_HOME`, `T3CODE_VERSION`, ...) |
| `t3code_port` | `3773` | server port |
| `t3code_host` | `""` | address to bind; empty = `T3CODE_LAN` |
| `t3code_lan` | `false` | listen on LAN / tailnet addresses when `t3code_host` is empty |
| `t3code_env` | `{}` | extra `service.env` entries, e.g. `T3CODE_CODEX_PROBE_TIMEOUT_MS` |
| `t3code_projects` | `[]` | project directories created (owned by the user) and registered |
| `t3code_git_user_name` | `""` | git `user.name` for the user; both git vars empty = skip |
| `t3code_git_user_email` | `""` | git `user.email` for the user |
| `t3code_skills_repo_url` | `""` | skills repo url; empty disables the sync (secret: secrets.yml) |
| `t3code_skills_repo_key` | `""` | path to the ssh key for the skills repo; empty = try without a key (secret: secrets.yml) |
| `t3code_skills_repo_dir` | `<t3code_base_dir>/skills-repo` | shallow checkout of the skills repo |
| `t3code_skills_script` | `<t3code_base_dir>/skills-sync.sh` | sync script run by the timer |
| `t3code_skills_env_file` | `<t3code_base_dir>/skills-sync.env` | repo url and key path for the script (0600) |
| `t3code_skills_service_unit` | `<t3code_home>/.config/systemd/user/t3code-skills-sync.service` | sync service unit path |
| `t3code_skills_timer_unit` | `<t3code_home>/.config/systemd/user/t3code-skills-sync.timer` | sync timer unit path |
| `t3code_skills_link_dirs` | `~/.agents/skills`, `~/.claude/skills` | where skills are symlinked |
| `t3code_skills_sync_interval` | `1h` | sync period |
| `t3code_skills_sync_on_boot_sec` | `10min` | first sync delay after boot |
| `t3code_skills_sync_randomized_delay` | `5min` | randomized delay of the sync timer |
| `t3code_packages` | git, curl, ca-certificates, sudo, dbus, libpam-systemd | packages installed by the role (logind and the user manager need dbus and PAM) |

## Removal

List the role in `remove_roles` in `/etc/ansible-gitops/roles.yml` (see root
README "Local roles"). `t3 uninstall --yes` removes the service, the launcher
and the downloaded runtimes; the service drop-in, the skills sync timer,
checkout and symlinks and the `/usr/local/bin/t3` wrapper are removed too.
Linger is disabled again. The
user, its home with the projects and `~/.t3/userdata` (threads, settings) are
kept and can be deleted manually.

## Dependencies

None.
