#!/usr/bin/env bash
# End-to-end check of the TUI through the PiKVM (the last step of a test run).
# The TUI runs on a free virtual terminal of this device, the keys go over the
# HID of the PiKVM and the frames come back from its streamer; the frames are
# compared block by block (tests/jpeg_dc.py, no image libraries needed).
# env: PIKVM_URL (https://kvm-01), PIKVM_USER, PIKVM_PASS — login of the PiKVM Web UI;
#      KVM_OUT — directory for the frames (default ~/gitops-tui-kvm/<time>).
set -euo pipefail

cd "$(dirname "$BASH_SOURCE[0]}")/.."
OUT="${KVM_OUT:-$HOME/gitops-tui-kvm/$(date +%Y%m%d-%H%M%S)}"
PIKVM_URL="${PIKVM_URL:-https://kvm-01}"
fails=0

ok() { echo "ok    $1"; }
bad() { echo "FAIL  $1"; fails=$(( fails + 1 )); }

[[ -n "${PIKVM_USER:-}" && -n "${PIKVM_PASS:-}" ]] || { echo "kvm: set PIKVM_USER and PIKVM_PASS (login of the PiKVM Web UI)"; exit 2; }
sudo -n true 2>/dev/null || { echo "kvm: needs passwordless sudo for openvt/chvt"; exit 2; }
mkdir -p "$OUT"

api() { curl -sk --max-time 20 -u "$PIKVM_USER:$PIKVM_PASS" "$@"; }

# snapshot NAME: a frame of the streamer, checked to be a JPEG
snapshot() {
  local code
  code="$(api -o "$OUT/$1.jpg" -w '%{http_code}' "$PIKVM_URL/api/streamer/snapshot")"
  [[ "$code" == 200 && "$(head -c 2 "$OUT/$1.jpg" | od -An -tx1 | tr -d ' ')" == ffd8 ]] || { echo "snapshot $1: HTTP $code, $(head -c 120 "$OUT/$1.jpg")"; return 1; }
}

# key CODE [CODE...]: press and release of Linux EV_KEY codes (1 Esc, 28 Enter, 103 Up, 108 Down)
key() {
  local code events=""
  for code in "$@"; do
    events+="${events:+,}{\"event_type\":\"key_down\",\"key\":{\"code\":$code,\"type\":\"EV_KEY\"}},{\"event_type\":\"key_up\",\"key\":{\"code\":$code,\"type\":\"EV_KEY\"}}"
  done
  api -X POST -H 'Content-Type: application/json' -d "[$events]" "$PIKVM_URL/api/hid/events" >/dev/null
  sleep 0.5
}

# changed A B MIN: share of the luma blocks that differ, must be above MIN
changed() {
  local out
  out="$(python3 tests/jpeg_dc.py "$OUT/$1.jpg" "$OUT/$2.jpg")" || { bad "frames $1 and $2: $out"; return; }
  if python3 -c 'import sys; sys.exit(0 if float(sys.argv[1].split("changed=")[1].split()[0]) >= float(sys.argv[2]) else 1)' "$out" "$3"; then
    ok "$1 -> $2 differs ($out)"
  else
    bad "$1 -> $2 is the same picture ($out)"
  fi
}

# the decoder proves itself on two stored frames first
self="$(python3 tests/jpeg_dc.py tests/fixtures/frame_a.jpg tests/fixtures/frame_b.jpg)" || { echo "kvm: decoder check failed: $self"; exit 2; }
same="$(python3 tests/jpeg_dc.py tests/fixtures/frame_a.jpg tests/fixtures/frame_a.jpg)"
if [[ "$same" == *"mean_diff=0.0 changed=0.000"* && "${self#*changed=}" != 0.* ]]; then ok "frame decoder self-check ($self)"; else bad "frame decoder self-check ($self / $same)"; fi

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
key 108 108 28
sleep 1
snapshot 03-secrets
changed 02-main 03-secrets 0.004
key 1 1 1 1
sleep 2
snapshot 04-after
changed 03-secrets 04-after 0.004
changed 01-before 04-after 0.0001 && true
echo "kvm: $([ $fails -eq 0 ] && echo ok || echo "$fails failed"), frames: $OUT"
exit "$fails"
