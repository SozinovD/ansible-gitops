#!/usr/bin/env bash
# End-to-end check of the TUI through the PiKVM (the last step of a test run).
# The TUI runs on a free virtual terminal of this device, the keys go over the
# HID of the PiKVM and the frames come back from its streamer; the frames are
# compared block by block (tests/jpeg_dc.py, no image libraries needed).
# env: PIKVM_URL (https://kvm-01, its host must be resolved on the device), PIKVM_USER, PIKVM_PASS —
#      login of the PiKVM Web UI; KVM_OUT — directory for the frames (default ~/gitops-tui-kvm/<time>).
set -euo pipefail

cd "$(dirname "$BASH_SOURCE[0]}")/.."
OUT="${KVM_OUT:-$HOME/gitops-tui-kvm/$(date +%Y%m%d-%H%M%S)}"
PIKVM_URL="${PIKVM_URL:-https://kvm-01}"
fails=0

ok() { echo "ok    $1"; }
bad() { echo "FAIL  $1"; fails=$(( fails + 1 )); }

[[ -n "${PIKVM_USER:-}" && -n "${PIKVM_PASS:-}" ]] || { echo "kvm: set PIKVM_USER and PIKVM_PASS (login of the PiKVM Web UI)"; exit 2; }
sudo -n true 2>/dev/null || { echo "kvm: needs passwordless sudo for openvt/chvt"; exit 2; }
PIKVM_HOST="${PIKVM_URL#*://}"; PIKVM_HOST="${PIKVM_HOST%%/*}"
[[ "$PIKVM_HOST" =~ ^[0-9.]+$ ]] || getent hosts "$PIKVM_HOST" >/dev/null || { echo "kvm: $PIKVM_HOST is not resolved on this device, set PIKVM_URL with its IP address"; exit 2; }
mkdir -p "$OUT"

api() { curl -sk --max-time 20 -u "$PIKVM_USER:$PIKVM_PASS" "$@"; }

# snapshot NAME: a frame of the streamer, checked to be a JPEG
snapshot() {
  local code
  code="$(api -o "$OUT/$1.jpg" -w '%{http_code}' "$PIKVM_URL/api/streamer/snapshot")"
  [[ "$code" == 200 && "$(head -c 2 "$OUT/$1.jpg" | od -An -tx1 | tr -d ' ')" == ffd8 ]] || { echo "snapshot $1: HTTP $code, $(head -c 120 "$OUT/$1.jpg")"; return 1; }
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

VT="$(for n in 4 5 6 7 3; do sudo -n fuser "tty$n" >/dev/null 2>&1 || { echo "$n"; break; }; done)"
[[ -n "$VT" ]] || { echo "kvm: no free virtual terminal"; exit 2; }
PREV_VT="$(sudo -n fgconsole || echo 1)"
WORK="$(mktemp -d)"
TUI_PID=""
cleanup() {
  [[ -n "$TUI_PID" ]] && sudo -n kill "$TUI_PID" 2>/dev/null
  sudo -n chvt "$PREV_VT" 2>/dev/null
  rm -rf "$WORK"
}
trap cleanup EXIT

snapshot 01-before || { bad "no frame from the PiKVM at $PIKVM_URL (login of the Web UI, HID and streamer must be enabled)"; echo "kvm: $fails failed"; exit "$fails"; }
sudo -n openvt -c "$VT" -s -- sudo -u "$USER" env HOME="$HOME" TERM=linux LANG=C.UTF-8 \
  GITOPS_ROOT="$WORK/etc" GITOPS_STATE="$WORK/state" GITOPS_CHECKOUT="$PWD/.." \
  bash "$PWD/gitops-tui" >/dev/null 2>&1 &
TUI_PID=$!
sleep 5
snapshot 02-main || bad "no frame with the TUI"
changed 01-before 02-main 0.015
key ArrowDown ArrowDown Enter
sleep 1
snapshot 03-secrets
changed 02-main 03-secrets 0.004
key Escape Escape Escape Escape
sleep 2
snapshot 04-after
changed 03-secrets 04-after 0.004
changed 01-before 04-after 0.0001 && true
echo "kvm: $([ $fails -eq 0 ] && echo ok || echo "$fails failed"), frames: $OUT"
exit "$fails"
