#!/usr/bin/env bash
# Runs things on the development device: the working tree (tracked and new
# files, no ignored ones) replaces the copy in ~/gitops-tui there and the
# command runs inside it. Nothing is installed, nothing is written outside
# that directory and the temp dirs the tests create.
# usage: tests/remote.sh [HOST] [COMMAND...]   (default host device-01,
#        default command: smoke test + load mode)
set -euo pipefail

# usage: tests/remote.sh [HOST] COMMAND...      sync and run
#        tests/remote.sh [HOST] --bg COMMAND...  sync, run in the background (log: ~/gitops-tui.log)
#        tests/remote.sh [HOST] --log             tail of the log and the run status
#        tests/remote.sh [HOST] --sh COMMAND...   run in the existing copy, no sync
set -euo pipefail

SSH="ssh -o BatchMode=yes -o ConnectTimeout=15"
HOST="${1:-device-01}"
MODE="${2:-}"
case "$MODE" in
  --log)
    $SSH "$HOST" 'tail -n ${TAIL:-40} ~/gitops-tui.log; echo "status: $(cat ~/gitops-tui.status 2>/dev/null || echo running)"'
    exit 0
    ;;
esac
[[ $# -gt 0 ]] && shift
if [[ "$MODE" == --bg || "$MODE" == --sh ]]; then
  shift
fi
CMD="${*:-cd tui && TERM=xterm bash tests/smoke.sh && cd .. && python3 tui/tests/load_mode.py}"
REMOTE_DIR="gitops-tui"

cd "$(dirname "$BASH_SOURCE[0]}")/../.."
if [[ "$MODE" != --sh ]]; then
  $SSH "$HOST" "rm -rf ~/$REMOTE_DIR && mkdir -p ~/$REMOTE_DIR"
  git ls-files -co --exclude-standard -z | tar --null -T - -czf - \
    | $SSH "$HOST" "tar -xzf - -C ~/$REMOTE_DIR"
fi
if [[ "$MODE" == --bg ]]; then
  $SSH "$HOST" "cd ~/$REMOTE_DIR && rm -f ~/gitops-tui.status && (nohup bash -c '($CMD); echo \"rc=\$?\" > ~/gitops-tui.status' > ~/gitops-tui.log 2>&1 &)"
  echo "started on $HOST, log: tests/remote.sh $HOST --log"
else
  $SSH "$HOST" "bash -c 'cd ~/$REMOTE_DIR && ($CMD)'"
fi
