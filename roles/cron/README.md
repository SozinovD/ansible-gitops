# cron

Generic cron jobs on the host: schedule and command are taken from the
device secrets, so the role itself carries no job definitions.

## What it does

- Installs the `cron` package.
- Renders `cron_jobs` into a single file, `cron_jobs_file`
  (`/etc/cron.d/ansible-gitops`, root `0600`), one line per job:
  `<schedule> <user> <command>`. The file sets `SHELL=/bin/sh` and the
  full system `PATH`, so commands like `docker` or `/usr/local/bin` scripts
  are found. Cron picks the file up on the next minute, no restart needed.
- Jobs removed from `cron_jobs` disappear from the file; an empty list
  leaves only the header.

Jobs live in `/etc/ansible-gitops/vars.yml` (see root README "Variables and secrets"):

```yaml
cron_jobs:
  - schedule: "30 3 * * *"
    command: "/usr/local/bin/backup.sh >> /var/log/backup.log 2>&1"
  - schedule: "@reboot"
    command: "sleep 60 && /usr/local/bin/report.sh --token {{ my_token }}"
    user: pi
```

The whole job list is treated as secret: commands often carry tokens or
credentials, so the role runs its tasks with `no_log` and writes the cron
file readable by root only.

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `cron_jobs` | `[]` | list of jobs, each with `schedule`, `command` and an optional `user` |
| `cron_jobs_user` | `root` | user the command runs as when a job has no `user` |
| `cron_jobs_file` | `/etc/cron.d/ansible-gitops` | cron.d file rendered by the role |
| `cron_package` | `cron` | package providing the cron daemon |

`schedule` is a standard crontab expression: five fields
(minute, hour, day of month, month, day of week) or a `@special` keyword
(`@reboot`, `@daily`, `@hourly`, ...). `%` in `command` is cron's newline
(the first `%` starts stdin), as in any crontab.

## Removal

List the role in `remove_roles` in `/etc/ansible-gitops/roles.yml` (see root
README "Local roles"): the cron.d file is deleted, so all jobs stop. The
`cron` package stays installed.

## Dependencies

None.
