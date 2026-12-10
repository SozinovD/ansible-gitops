#!/usr/bin/env bash
# Smoke run: walks the menus in a pty against a temp root.
set -uo pipefail

cd "$(dirname "$BASH_SOURCE[0]}")/.."
WORK="$(mktemp -d)"
trap '[[ $BASHPID == $$ ]] && { kill $MOCK 2>/dev/null; rm -rf "$WORK"; }' EXIT
export GITOPS_ROOT="$WORK/etc" GITOPS_STATE="$WORK/state" GITOPS_CHECKOUT="$(cd .. && pwd)"
export TERM=xterm
RUN="python3 tests/tty_run.py --delay 1.0 --timeout 110"
fails=0

# Vault mock: the port goes to $WORK/vault.port, the data to $WORK/vault.json
python3 tests/vault_mock.py 0 "$WORK/vault.json" >"$WORK/vault.port" &
MOCK=$!
for _ in 1 2 3 4 5 6 7 8 9 10; do [[ -s "$WORK/vault.port" ]] && break; sleep 0.5; done
VAULT_URL="http://127.0.0.1:$(cat "$WORK/vault.port")"

# check NAME KEYS PATTERN
check() {
  local out
  out="$($RUN --keys "$2" -- bash gitops-tui)"
  if grep -qE -- "$3" <<<"$out"; then
    echo "ok    $1"
  else
    echo "FAIL  $1 (no '$3')"
    fails=$(( fails + 1 ))
  fi
}

check "main menu lists the screens" "ESC" "Что настроить"
check "open a screen and come back" "DOWN ENTER ESC ESC" "Репозитории. Изменения"

check "roles: empty query lists the catalog" "ENTER WAIT WAIT ENTER" "Mitigate AIC8800"
check "roles: search by name" "ENTER WAIT WAIT caddy ENTER ESC ESC ESC ESC ESC" "Роли по запросу «caddy» \\(4\\)"
check "roles: search in README text" "ENTER WAIT WAIT captive ENTER" "Wi-Fi fallback hotspot"
check "roles: nothing found" "ENTER WAIT WAIT zzzq ENTER ESC ESC ESC ESC ESC" "Ничего не найдено"

check "repos: add a layered repository" "DOWN ENTER WAIT DOWN ENTER WAIT https://example.com/demo.git ENTER WAIT ENTER WAIT ENTER WAIT ENTER WAIT ENTER ESC ESC ESC" "добавлен"
if grep -q "name: demo" "$GITOPS_ROOT/repos.yml" && grep -q "alias: demo" "$GITOPS_ROOT/repos.yml"; then
  echo "ok    repos: repos.yml holds the new repository (mode $(stat -c %a "$GITOPS_ROOT/repos.yml"))"
else
  echo "FAIL  repos: repos.yml has no new repository"
  fails=$(( fails + 1 ))
fi

check "roles: add a role on this host" "ENTER WAIT WAIT caddy ENTER WAIT DOWN ENTER WAIT ESC WAIT DOWN DOWN ENTER WAIT ENTER ESC ESC ESC ESC ESC ESC" "добавлена"
if grep -q "^extra_roles:" "$GITOPS_ROOT/roles.yml" && grep -q "caddy" "$GITOPS_ROOT/roles.yml"; then
  echo "ok    roles: roles.yml lists caddy"
else
  echo "FAIL  roles: roles.yml has no caddy"
  fails=$(( fails + 1 ))
fi
check "roles: override a variable" "ENTER WAIT WAIT caddy ENTER WAIT DOWN ENTER WAIT ESC WAIT DOWN ENTER WAIT DOWN ENTER WAIT WAIT ENTER WAIT $(printf "BS %.0s" {1..12}) admin@example.com ENTER WAIT ESC ESC ESC ESC ESC ESC ESC ESC" "по умолчанию"
if grep -q 'caddy_compose_dir: "admin@example.com"' "$GITOPS_ROOT/roles.yml"; then
  echo "ok    roles: roles.yml holds the overridden variable"
else
  echo "FAIL  roles: roles.yml has no caddy_compose_dir"
  fails=$(( fails + 1 ))
fi

# type TEXT: the text as key tokens
type() { printf '%s' "$1" | sed 's/./& /g'; }

check "secrets: Vault wizard" "DOWN DOWN ENTER WAIT ENTER WAIT $(type "$VAULT_URL") ENTER WAIT DOWN ENTER WAIT $(type alice) ENTER WAIT $(type pw) ENTER WAIT $(type secret) ENTER WAIT ENTER WAIT ENTER WAIT ENTER ESC ESC ESC ESC" "ключей"
if grep -qE "^backend: .vault." "$GITOPS_ROOT/vault.yml" && [[ "$(stat -c %a "$GITOPS_ROOT/vault.yml")" == 600 ]]; then
  echo "ok    secrets: vault.yml selects Vault (mode 600)"
else
  echo "FAIL  secrets: vault.yml has no Vault"
  fails=$(( fails + 1 ))
fi
check "secrets: new key in Vault" "DOWN DOWN ENTER WAIT DOWN ENTER WAIT ENTER WAIT $(type vault_secret) ENTER WAIT $(type s3cr3t) ENTER WAIT ENTER WAIT ESC ESC ESC ESC ESC" "записан в Vault"
got="$(python3 vault.py "$GITOPS_ROOT/vault.yml" get vault_secret 2>&1)"
if [[ "$got" == "s3cr3t" ]]; then
  echo "ok    secrets: Vault holds the key"
else
  echo "FAIL  secrets: Vault has no vault_secret (got: $got)"
  fails=$(( fails + 1 ))
fi

check "groups: a new group with the host" "DOWN DOWN DOWN ENTER WAIT ENTER WAIT $(type kvm) ENTER WAIT ESC ESC ESC" "в группе"
if grep -qx "\[kvm\]" "$GITOPS_ROOT/inventory" && grep -qx "$(hostname)" "$GITOPS_ROOT/inventory"; then
  echo "ok    groups: inventory lists the host under kvm"
else
  echo "FAIL  groups: inventory has no kvm group"
  fails=$(( fails + 1 ))
fi
check "host: status" "DOWN DOWN DOWN DOWN ENTER ENTER ESC ESC ESC ESC" "Корень настройки"

for script in gitops-tui lib/*.sh; do
  bash -n "$script" || fails=$(( fails + 1 ))
done
[[ $fails -eq 0 ]] && echo "smoke: ok" || echo "smoke: $fails failed"
exit $fails
