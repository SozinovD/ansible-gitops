#!/usr/bin/env bash
# Smoke run: walks the menus in a pty against a temp root.
set -uo pipefail

cd "$(dirname "$BASH_SOURCE[0]}")/.."
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
export GITOPS_ROOT="$WORK/etc" GITOPS_STATE="$WORK/state" GITOPS_CHECKOUT="$WORK/checkout"
export TERM=xterm
RUN="python3 tests/tty_run.py --delay 0.5"
fails=0

# check NAME KEYS PATTERN
check() {
  local out
  out="$($RUN --keys "$2" -- bash gitops-tui)"
  if grep -q -- "$3" <<<"$out"; then
    echo "ok    $1"
  else
    echo "FAIL  $1 (no '$3')"
    fails=$(( fails + 1 ))
  fi
}

check "main menu lists the screens" "ESC" "Что настроить"
check "open a screen and come back" "DOWN ENTER ESC ESC" "разработке"
check "open roles" "ENTER ESC ESC" "разработке"

for script in gitops-tui lib/*.sh; do
  bash -n "$script" || fails=$(( fails + 1 ))
done
[[ $fails -eq 0 ]] && echo "smoke: ok" || echo "smoke: $fails failed"
exit $fails
