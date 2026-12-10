# secrets

Loads the secrets of the host from a secrets store before any other role
runs and exposes every key as an ordinary variable: a role reads
`portainer_telegram_bot_token` the same way whether it came from OpenBao or
from the device's `vars.yml`. Runs first in `local.yml`.

## What it does

- Backend `file` (default): nothing is fetched — `local.yml` already loaded
  `/etc/ansible-gitops/vars.yml`. Devices set up before the secrets store
  keep working unchanged.
- Backend `openbao`: reads one or more KV paths from OpenBao (or any HashiCorp
  Vault KV v1/v2 compatible API) with `ansible.builtin.uri` —
  `GET {url}/v1/{mount}/data/{path}` for KV v2, `GET {url}/v1/{mount}/{path}`
  for KV v1 — and merges the maps, a later path overrides an earlier one.
  Authentication: `token` (header `X-Vault-Token`), `userpass` or `approle`
  (login first, the client token of the answer is used). Every key of the
  maps becomes a playbook variable with `set_fact`, so a key present in both
  the store and `vars.yml` takes the value from the store.
- Nothing is written to disk. Every task that touches a value runs with
  `no_log`; only key names are reported.
- When the store is unreachable, a path is missing or access is denied, the
  run fails with the path and the HTTP status (never a value);
  `secrets_required: false` turns that into a warning and applies the
  configuration without the secrets.
- Another store is one task file away: `tasks/backends/<name>.yml` sets the
  fact `gitops_secrets` (a dict of variables, `no_log` on every task that
  touches values) and the name is added to `secrets_backends` in
  [vars/main.yml](vars/main.yml).

## Variables

Defaults in [defaults/main.yml](defaults/main.yml):

| Variable | Default | Description |
| --- | --- | --- |
| `secrets_backend` | `file` | `file` or `openbao` |
| `secrets_required` | `true` | fail when secrets cannot be read; `false` = warn and continue without them |
| `secrets_file` | `/etc/ansible-gitops/vars.yml` | device variables file of the `file` backend, loaded by `local.yml` |
| `secrets_openbao_url` | `""` | address of OpenBao / Vault, e.g. `https://openbao.example.com:8200` |
| `secrets_openbao_auth_method` | `token` | `token`, `userpass` or `approle` |
| `secrets_openbao_auth_mount` | `{{ secrets_openbao_auth_method }}` | auth mount of the login (`userpass`, `approle`) |
| `secrets_openbao_token` | `""` | token for `token` auth — the one credential placed on the device by hand |
| `secrets_openbao_username` | `""` | `userpass` user |
| `secrets_openbao_password` | `""` | `userpass` password |
| `secrets_openbao_role_id` | `""` | `approle` role id |
| `secrets_openbao_secret_id` | `""` | `approle` secret id |
| `secrets_openbao_mount` | `secret` | KV mount |
| `secrets_openbao_kv_version` | `2` | `2` (KV v2) or `1` (KV v1) |
| `secrets_openbao_paths` | `["ansible/{{ inventory_hostname }}"]` | KV paths to read, a later path overrides an earlier one |
| `secrets_openbao_validate_certs` | `true` | verify the TLS certificate |
| `secrets_openbao_ca_cert` | `""` | CA certificate for a private CA (path) |
| `secrets_openbao_timeout` | `10` | HTTP timeout, seconds |

## Dependencies

None.
