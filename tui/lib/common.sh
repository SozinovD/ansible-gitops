#!/usr/bin/env bash
# Shared paths and helpers of the TUI. GITOPS_* override the device paths
# (a non-default GITOPS_ROOT also drops the root check, for tests).

GITOPS_ROOT="${GITOPS_ROOT:-/etc/ansible-gitops}"
GITOPS_STATE="${GITOPS_STATE:-/var/lib/ansible-gitops}"
GITOPS_CHECKOUT="${GITOPS_CHECKOUT:-/var/lib/ansible-pull}"
GITOPS_REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"  # the tui/ directory

GITOPS_VARS="$GITOPS_ROOT/vars.yml"
GITOPS_ROLES_FILE="$GITOPS_ROOT/roles.yml"
GITOPS_REPOS_FILE="$GITOPS_ROOT/repos.yml"
GITOPS_VAULT_FILE="$GITOPS_ROOT/vault.yml"
GITOPS_INVENTORY="$GITOPS_ROOT/inventory"
GITOPS_CREDS_DIR="$GITOPS_ROOT/creds"
GITOPS_REPOS_DIR="$GITOPS_STATE/repos"
GITOPS_EXT_ROLES_DIR="$GITOPS_STATE/roles"
GITOPS_LOCK="/run/lock/ansible-gitops.lock"

HOST_NAME="$(hostname)"
TITLE="ansible-gitops"
BT="ansible-gitops · $HOST_NAME"

YAML="$GITOPS_REPO_DIR/gitops_yaml.py"
VAULT="$GITOPS_REPO_DIR/vault.py"

# wt ARGS: whiptail with the common buttons
wt() {
  whiptail --title "$TITLE" --backtitle "$BT" --ok-button "OK" --cancel-button "Назад" "$@"
}

# yaml CMD FILE [ARGS]: see gitops_yaml.py
yaml() {
  python3 "$YAML" "$@"
}

# yamlv FILE PATH: JSON of a value, empty when missing
yamlv() {
  yaml get "$1" "$2" 2>/dev/null || true
}

# json [STR]: JSON -> a plain scalar for display (strings unquoted); stdin when no argument
json() {
  python3 -c 'import json,sys; v=json.loads(sys.argv[1] if len(sys.argv)>1 else sys.stdin.read()); print(v if isinstance(v,str) else json.dumps(v, ensure_ascii=False))' "$@" 2>/dev/null
}

# ydump: JSON on stdin -> pretty YAML for display
ydump() {
  python3 "$YAML" toyaml
}

require_root() {
  [[ "$GITOPS_ROOT" != "/etc/ansible-gitops" || "$(id -u)" -eq 0 ]] && return
  wt --msgbox "Запускайте от root: sudo gitops-tui" 8 50
  exit 1
}

require_tools() {
  local missing=() tool
  for tool in "$@"; do
    command -v "$tool" >/dev/null 2>&1 || missing+=("$tool")
  done
  [[ ${#missing[@]} -eq 0 ]] && return
  wt --msgbox "Не найдены программы: ${missing[*]}" 8 60
  exit 1
}

die() {
  wt --msgbox "$1" 12 76
  return 1
}

info() {
  wt --msgbox "$1" 20 76
}

# confirm QUESTION [yes]: 0 = yes
confirm() {
  local flags=()
  [[ "${2:-}" == yes ]] || flags=(--defaultno)
  wt --yesno "$1" 10 76 "${flags[@]}"
}

# input VAR PROMPT [DEFAULT]: 0 = entered
input() {
  local _value
  _value="$(wt --inputbox "$2" 11 76 "${3:-}" 3>&1 1>&2 2>&3)" || return 1
  printf -v "$1" '%s' "$_value"
}

# secret VAR PROMPT: input without echo
secret() {
  local _value
  _value="$(wt --passwordbox "$2" 11 76 3>&1 1>&2 2>&3)" || return 1
  printf -v "$1" '%s' "$_value"
}

# menu TEXT TAG ITEM...: prints the chosen tag (Esc -> rc 1)
menu() {
  local text="$1"
  shift
  local count=$(( $# / 2 ))
  local height=$(( count + 8 ))
  [[ $height -gt 26 ]] && height=26
  wt --menu "$text" "$height" 78 "$count" "$@" 3>&1 1>&2 2>&3
}

# radiolist TEXT TAG ITEM STATUS...: prints the chosen tag
radiolist() {
  local text="$1"
  shift
  local count=$(( $# / 3 ))
  local height=$(( count + 8 ))
  [[ $height -gt 26 ]] && height=26
  wt --radiolist "$text" "$height" 78 "$count" "$@" 3>&1 1>&2 2>&3
}

# checklist TEXT TAG ITEM STATUS...: prints the tags switched on
checklist() {
  local text="$1"
  shift
  local count=$(( $# / 3 ))
  local height=$(( count + 8 ))
  [[ $height -gt 26 ]] && height=26
  wt --checklist "$text" "$height" 78 "$count" "$@" 3>&1 1>&2 2>&3
}

# host_groups: groups of the host in the device inventory, one per line
host_groups() {
  [[ -r "$GITOPS_INVENTORY" ]] || return 0
  awk -v h="$HOST_NAME" '/^\[/ { g=$0; gsub(/[\[\]]/, "", g); next } $1 == h { print g }' "$GITOPS_INVENTORY"
}

# role_state STATE|vars [ROLE_DIR]: effective roles or the variables of a role
role_state() {
  local args=("$1" "$GITOPS_ROOT" "$GITOPS_CHECKOUT" "$GITOPS_REPOS_DIR" "$GITOPS_ROLES_FILE" "$HOST_NAME")
  local group
  while IFS= read -r group; do
    args+=("$group")
  done < <(host_groups)
  [[ $# -gt 1 ]] && args+=(-- "$2")
  GITOPS_VAULT_KEYS="$(vault_keys)" python3 "$GITOPS_REPO_DIR/role_state.py" "${args[@]}"
}

# show FILE [TITLE]: scrollable text
show() {
  wt --scrolltext --textbox "$1" 32 100
}
