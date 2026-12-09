#!/usr/bin/env bash
# Debug helper: runs the TUI in a pty with the given keys against a temp root
# and prints the screens it showed (one per line) and the files it wrote.
# usage: capture.sh "KEYS"   (keys as for tty_run.py)
#   TRACE=<regex>  also print the matching xtrace lines of the TUI
set -uo pipefail
cd "$(dirname "$BASH_SOURCE[0]}")/.."
KEYS="$*"
WORK="$(mktemp -d)"
python3 tests/vault_mock.py 0 "$WORK/vault.json" >"$WORK/vault.port" &
sleep 1
export GITOPS_ROOT="$WORK/etc" GITOPS_STATE="$WORK/state" GITOPS_CHECKOUT="$(cd .. && pwd)" TERM=xterm
VAULT_URL="http://127.0.0.1:$(cat "$WORK/vault.port")"
echo "vault mock: $VAULT_URL"
KEYS="${KEYS//VAULTURL/$(printf '%s' "$VAULT_URL" | sed 's/./& /g')}"
if [[ -n "${TRACE:-}" ]]; then
  printf 'exec 9>%s/trace\nBASH_XTRACEFD=9\nset -x\nsource ./gitops-tui\n' "$WORK" >"$WORK/run.sh"
  set -- bash "$WORK/run.sh"
else
  set -- bash gitops-tui
fi
python3 tests/tty_run.py --timeout "${CAPTURE_TIMEOUT:-50}" --delay 1.0 --keys "$KEYS" -- "$@" 2>&1 \
  | python3 -c '
import re, sys
for part in sys.stdin.read().split(" ansible-gitops · ")[1:]:
    print(re.sub(r"\s+", " ", part)[:int(sys.argv[1])])
    print("-----")' "${CAPTURE_WIDTH:-400}"
if [[ -n "${TRACE:-}" ]]; then
  echo "== trace"
  grep -a -E "$TRACE" "$WORK/trace" | cut -c1-220 | tail -n "${TRACE_LINES:-40}"
fi
echo "== files"
find "$WORK" -type f ! -name 'vault.*' ! -name trace ! -name run.sh ! -path "$WORK/state/*" | sort | while IFS= read -r file; do
  echo "-- ${file#"$WORK/"}"
  cat "$file"
done
kill %1 2>/dev/null
rm -rf "$WORK"
