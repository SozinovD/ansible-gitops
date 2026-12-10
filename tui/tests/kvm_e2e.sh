#!/usr/bin/env bash
# End-to-end check of the TUI through the PiKVM (the last step of a test run),
# started on the workstation. The PiKVM is asked over its API from here: the
# keys go over its HID to the device it is wired to, the frames come back from
# its streamer and are compared block by block (tests/jpeg_dc.py, no image
# libraries needed). The TUI itself is started on a free virtual terminal of
# that device over ssh and runs there against a temporary root.
# usage: tests/kvm_e2e.sh DEVICE       the tree is synced to ~/gitops-tui on the device first
# env: PIKVM_URL — the Web UI of the PiKVM, e.g. https://kvm-01 (required);
#      PIKVM_USER, PIKVM_PASS — its login, read from /etc/ansible-gitops/vars.yml of the
#      PiKVM host over ssh when not set;
#      SSH_OPTS — options of ssh to both hosts (their users and keys otherwise
#      come from ~/.ssh/config);
#      KVM_OUT — directory for the frames (default ~/gitops-tui-kvm/<time>).
set -euo pipefail

cd "$(dirname "$BASH_SOURCE[0]}")/.."
DEVICE="${1:?usage: tests/kvm_e2e.sh DEVICE}"
PIKVM_URL="${PIKVM_URL:?set PIKVM_URL, the Web UI of the PiKVM}"
PIKVM_HOST="${PIKVM_URL#*://}"; PIKVM_HOST="${PIKVM_HOST%%/*}"
SSH_OPTS="${SSH_OPTS:-}"
OUT="${KVM_OUT:-$HOME/gitops-tui-kvm/$(date +%Y%m%d-%H%M%S)}"
fails=0

ok() { echo "ok    $1"; }
bad() { echo "FAIL  $1"; fails=$(( fails + 1)); }

# host DESTINATION COMMAND...: runs COMMAND on a host over ssh
host() { ssh -o BatchMode=yes -o ConnectTimeout=15 $SSH_OPTS "$1" "${@:2}"; }

if [[ -z "${PIKVM_USER:-}" || -z "${PIKVM_PASS:-}" ]]; then
  creds="$(host "$PIKVM_HOST" "sudo -n grep -E '^pikvm_admin_(user|password):' /etc/ansible-gitops/vars.yml" 2>/dev/null || true)"
  value() { sed -n "s/^$1:[[:space:]]*//p" <<<"$creds" | head -1 | tr -d "\"'"; }
  PIKVM_USER="${PIKVM_USER:-$(value pikvm_admin_user)}"
  PIKVM_PASS="${PIKVM_PASS:-$(value pikvm_admin_password)}"
  PIKVM_USER="${PIKVM_USER:-admin}"
fi
[[ -n "${PIKVM_PASS:-}" ]] || { echo "kvm: no login of the PiKVM Web UI: set PIKVM_USER and PIKVM_PASS or give ssh access to $PIKVM_HOST"; exit 2; }
mkdir -p "$OUT"

api() { curl -sk --max-time 30 -u "$PIKVM_USER:$PIKVM_PASS" "$@"; }
code="$(api -o /dev/null -w '%{http_code}' "$PIKVM_URL/api/info" || true)"
[[ "$code" == 200 ]] || { echo "kvm: the PiKVM API at $PIKVM_URL answered HTTP $code to the login"; exit 2; }
ok "login of the PiKVM API"
export GITOPS_SSH_OPTS="${GITOPS_SSH_OPTS:-$SSH_OPTS}"
bash tests/remote.sh "$DEVICE" --sync >/dev/null

# the streamer captures only for a connected client: a WebSocket session stays open
PIKVM_PORT=443
[[ "$PIKVM_URL" == http://* ]] && PIKVM_PORT=80
export PIKVM_USER PIKVM_PASS
python3 tests/kvm_ws.py "$PIKVM_HOST" "$PIKVM_PORT" >"$OUT/ws.log" 2>&1 &
WS_PID=$!
WORK=""
cleanup() {
  kill "$WS_PID" 2>/dev/null || true
  [[ -n "$WORK" ]] || return 0
  host "$DEVICE" "sudo -n fuser -k 'tty${vt[0]}' >/dev/null 2>&1; sudo -n chvt $PREV_VT >/dev/null 2>&1; rm -rf '$WORK'" >/dev/null 2>&1 || true
}
trap cleanup EXIT

# snapshot NAME [QUIET]: a frame of the streamer, checked to be a JPEG
snapshot() {
  local code
  code="$(api -o "$OUT/$1.jpg" -w '%{http_code}' "$PIKVM_URL/api/streamer/snapshot?preview=true&preview_max_width=1280&preview_max_height=720&preview_quality=90" || true)"
  [[ "$code" == 200 && "$(head -c 2 "$OUT/$1.jpg" | od -An -tx1 | tr -d ' ')" == ffd8 ]] && return 0
  [[ -n "${2:-}" ]] || echo "snapshot $1: HTTP $code, $(head -c 120 "$OUT/$1.jpg")"
  return 1
}

# key NAME [NAME...]: press and release of keys, the names are the code values of
# KeyboardEvent (Escape, Enter, ArrowDown)
key() {
  local name
  for name in "$@"; do
    api -X POST "$PIKVM_URL/api/hid/events/send_key?key=$name&state=true" >/dev/null
    api -X POST "$PIKVM_URL/api/hid/events/send_key?key=$name&state=false" >/dev/null
    sleep 0.5
  done
}

# above "mean_diff=.. changed=SHARE blocks=.." MIN: the share of the luma blocks that differ is above MIN
above() { python3 -c 'import sys; sys.exit(0 if float(sys.argv[1].split("changed=")[1].split()[0]) >= float(sys.argv[2]) else 1)' "$1" "$2"; }

# changed A B MIN: share of the luma blocks that differ, must be above MIN
changed() {
  local out
  out="$(python3 tests/jpeg_dc.py "$OUT/$1.jpg" "$OUT/$2.jpg")" || { bad "frames $1 and $2: $out"; return; }
  if above "$out" "$3"; then
    ok "$1 -> $2 differs ($out)"
  else
    bad "$1 -> $2 is the same picture ($out)"
  fi
}

# the decoder proves itself on two stored frames first
self="$(python3 tests/jpeg_dc.py tests/fixtures/frame_a.jpg tests/fixtures/frame_b.jpg)" || { echo "kvm: decoder check failed: $self"; exit 2; }
same="$(python3 tests/jpeg_dc.py tests/fixtures/frame_a.jpg tests/fixtures/frame_a.jpg)"
if [[ "$same" == *"mean_diff=0.0 changed=0.000"* ]] && above "$self" 0.3; then ok "frame decoder self-check ($self)"; else bad "frame decoder self-check ($self / $same)"; fi

# the TUI on a free virtual terminal of the device. Its output wakes the HDMI
# link of the PiKVM (a blanked desktop sends no signal), so the first frame is
# polled after the switch.
mapfile -t vt < <(host "$DEVICE" 'for n in 1 2 3 4 5 6; do sudo -n fuser "/dev/tty$n" >/dev/null 2>&1 || { echo "$n"; break; }; done; sudo -n fgconsole 2>/dev/null || echo 1') || true
[[ -n "${vt[0]:-}" ]] || { echo "kvm: no free virtual terminal on $DEVICE"; exit 2; }
PREV_VT="${vt[1]:-1}"
WORK="$(host "$DEVICE" mktemp -d)"
host "$DEVICE" 'bash -s' -- "${vt[0]}" "$WORK" <<'REMOTE'
set -e
mkdir -p "$2"
cd "$HOME/gitops-tui/tui"
setsid nohup sudo -n openvt -c "$1" -s -- sudo -n -u "$(id -un)" env HOME="$HOME" TERM=linux LANG=C.UTF-8 \
  GITOPS_ROOT="$2/etc" GITOPS_STATE="$2/state" GITOPS_CHECKOUT="$HOME/gitops-tui" \
  bash "$HOME/gitops-tui/tui/gitops-tui" >/dev/null 2>&1 </dev/null &
REMOTE

for _ in $(seq 1 20); do sleep 2; snapshot 01-main quiet && break; done \
  || { bad "no frame of the TUI on $DEVICE through the PiKVM (HID and streamer must be enabled)"; echo "kvm: $fails failed"; exit "$fails"; }
ok "the TUI is on the screen of $DEVICE"
key ArrowDown ArrowDown Enter
sleep 1
snapshot 02-secrets
changed 01-main 02-secrets 0.004
key Escape
sleep 1
snapshot 03-menu
changed 02-secrets 03-menu 0.004
out="$(python3 tests/jpeg_dc.py "$OUT/01-main.jpg" "$OUT/03-menu.jpg")"
if above "$out" 0.02; then bad "Esc does not return to the main menu ($out)"; else ok "Esc returns to the main menu ($out)"; fi
key Escape
closed=no
for _ in 1 2 3 4 5 6; do sleep 1; host "$DEVICE" "sudo -n fuser '/dev/tty${vt[0]}'" >/dev/null 2>&1 || { closed=yes; break; }; done
if [[ "$closed" == yes ]]; then ok "Esc on the main menu closes the TUI"; else bad "the TUI is still running on $DEVICE"; fi
echo "kvm: $([ $fails -eq 0 ] && echo ok || echo "$fails failed"), frames: $OUT"
exit "$fails"
