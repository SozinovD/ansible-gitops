#!/usr/bin/env bash
# Runs things on the development device: the working tree (tracked and new
# files, no ignored ones) replaces the copy in ~/gitops-tui there and the
# command runs inside it. Nothing is installed, nothing is written outside
# that directory and the temp dirs the tests create.
# usage: tests/remote.sh HOST                  sync and run smoke + load mode
#        tests/remote.sh HOST COMMAND...       sync and run
#        tests/remote.sh HOST --bg COMMAND...  sync, run in the background (log: ~/gitops-tui.log)
#        tests/remote.sh HOST --log [N]        last N lines of the log (default 40) and the status
#        tests/remote.sh HOST --sh COMMAND...  run in the existing copy, no sync
#        tests/remote.sh HOST --sync          only copy the working tree
# HOST is an ssh destination; its user and key come from ~/.ssh/config or
# from GITOPS_SSH_OPTS (options of ssh). The last step, tests/kvm_e2e.sh, is
# started on the workstation, not from here.
set -euo pipefail

SSH=(ssh -o BatchMode=yes -o ConnectTimeout=15 ${GITOPS_SSH_OPTS:-})
HOST="${1:?usage: tests/remote.sh HOST [--bg|--log|--sh|--sync] COMMAND...}"
MODE="${2:-}"
case "$MODE" in
  --sync)
    ;;
  --log)
    "${SSH[@]}" "$HOST" 'tail -n ${TAIL:-40} ~/gitops-tui.log | grep -a -v "^ *$"; echo "status: $(cat ~/gitops-tui.status 2>/dev/null || echo running)"'
    exit 0
    ;;
esac
[[ $# -gt 0 ]] && shift
[[ "$MODE" == --bg || "$MODE" == --sh || "$MODE" == --sync ]] && shift
# the device run: pty smoke, then load mode (the KVM step follows from the workstation)
CMD="${*:-cd tui && TERM=xterm bash tests/smoke.sh; cd .. && python3 tui/tests/load_mode.py}"
REMOTE_DIR="gitops-tui"

cd "$(dirname "$BASH_SOURCE[0]}")/../.."
# one run at a time: the sync replaces the directory the run works in
if "${SSH[@]}" "$HOST" 'test -e ~/gitops-tui.pid && kill -0 "$(cat ~/gitops-tui.pid)" 2>/dev/null'; then
  echo "a run is in progress on $HOST, wait for it: tests/remote.sh $HOST --log"
  exit 1
fi
if [[ "$MODE" != --sh ]]; then
  "${SSH[@]}" "$HOST" "rm -rf ~/$REMOTE_DIR && mkdir -p ~/$REMOTE_DIR"
  git ls-files -co --exclude-standard -z | tar --null -T - -czf - \
    | "${SSH[@]}" "$HOST" "tar -xzf - -C ~/$REMOTE_DIR"
fi
if [[ "$MODE" == --sync ]]; then
  echo "synced to $HOST:~/$REMOTE_DIR"
elif [[ "$MODE" == --bg ]]; then
  "${SSH[@]}" "$HOST" "cd ~/$REMOTE_DIR && rm -f ~/gitops-tui.status && (nohup bash -c '($CMD); echo \"rc=\$?\" > ~/gitops-tui.status' > ~/gitops-tui.log 2>&1 & echo \$! > ~/gitops-tui.pid)"
  echo "started on $HOST, log: tests/remote.sh $HOST --log"
else
  "${SSH[@]}" "$HOST" "bash -c 'cd ~/$REMOTE_DIR && ($CMD)'"
fi
