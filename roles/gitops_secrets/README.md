# gitops_secrets

Reads the secrets of the host from a HashiCorp Vault KV store (v1 or v2)
and exposes them as variables with the highest precedence. Runs in
`pre_tasks` of `local.yml` after `vars.yml`, so a Vault key overrides
everything except extra vars.

## What it does

- Reads `gitops_secrets_file` (`/etc/ansible-gitops/vault.yml`,
  root-only). Without the file, or with `backend` other than `vault`, the
  role does nothing: the secrets then live in `vars.yml` as before.
- Login: `auth: token` sends `token`; `userpass` and `approle` log in at
  `auth/<auth_mount>/login` (`auth_mount` defaults to the auth name) and use
  the returned client token for the request only.
- Reads `<mount>/<path>` from the KV v2 engine (`/v1/<mount>/data/<path>`,
  data under `.data.data`); a 404 falls back to the KV v1 engine
  (`/v1/<mount>/<path>`). A missing secret is an empty set of variables.
- Prints the key names only; the values are set with `no_log` and never
  appear in the output.
- An unreachable Vault, a refused login or a refused read fails the run
  before any role is applied ("nothing was changed") when `required` is
  true (the default). With `required: false` it is a warning and the roles
  read their secrets as undefined variables.
- `insecure: true` skips the TLS certificate check (a self-signed
  certificate of a lab server).

## Variables

| Variable | Default | Description |
| --- | --- | --- |
| `gitops_secrets_file` | `/etc/ansible-gitops/vault.yml` | store settings, see below |

`vault.yml` (managed by the TUI):

```yaml
backend: vault
url: https://vault.example.com:8200
auth: userpass        # token | userpass | approle
auth_mount: userpass  # optional, defaults to auth
username: ansible-01  # userpass
password: "..."
token: "..."          # token auth
role_id: "..."        # approle
secret_id: "..."
mount: secret         # KV mount
path: ansible/host-01 # secret path
required: true
```

Sample: [`examples/vault.yml.example`](../../examples/vault.yml.example).
