#!/usr/bin/env bash
# Smoke run: walks the menus in a pty against a temp root.
set -uo pipefail

cd "$(dirname "$BASH_SOURCE[0]}")/.."
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
export GITOPS_ROOT="$WORK/etc" GITOPS_STATE="$WORK/state" GITOPS_CHECKOUT="$(cd .. && pwd)"
export TERM=xterm
RUN="python3 tests/tty_run.py --delay 1.0"
fails=0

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
check "roles: search by name" "ENTER WAIT WAIT caddy ENTER ESC ESC ESC ESC ESC" "Найдено 4 ролей.{0,30}caddy"
check "roles: search in README text" "ENTER WAIT WAIT captive ENTER" "Wi-Fi fallback hotspot"
check "roles: nothing found" "ENTER WAIT WAIT zzzq ENTER ESC ESC ESC ESC ESC" "Ничего не найдено"

check "repos: add a layered repository" "DOWN ENTER DOWN ENTER WAIT https://example.com/demo.git ENTER WAIT ENTER WAIT ENTER WAIT ENTER WAIT ENTER ESC ESC ESC" "добавлен"
if grep -q "name: demo" "$GITOPS_ROOT/repos.yml" && grep -q "alias: demo" "$GITOPS_ROOT/repos.yml"; then
  echo "ok    repos: repos.yml holds the new repository (mode $(stat -c %a "$GITOPS_ROOT/repos.yml"))"
else
  echo "FAIL  repos: repos.yml has no new repository"
  fails=$(( fails + 1 ))
fi

for script in gitops-tui lib/*.sh; do
  bash -n "$script" || fails=$(( fails + 1 ))
done
[[ $fails -eq 0 ]] && echo "smoke: ok" || echo "smoke: $fails failed"
exit $fails
