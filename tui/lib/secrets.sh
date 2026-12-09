#!/usr/bin/env bash


VAULT_KEYS=""
VAULT_KEYS_LOADED=0

VAULT_BACKEND=""
vault_backend() {
  [[ -n "$VAULT_BACKEND" ]] || VAULT_BACKEND="$(yamlv "$GITOPS_VAULT_FILE" backend | json)"
  printf '%s' "$VAULT_BACKEND"
}

vault() {
  python3 "$VAULT" "$GITOPS_VAULT_FILE" "$@"
}

# vault_keys: names stored in Vault, cached for the session
vault_keys() {
  [[ "$(vault_backend)" == vault ]] || return 0
  [[ $VAULT_KEYS_LOADED -eq 1 ]] || { VAULT_KEYS="$(vault list 2>/dev/null)"; VAULT_KEYS_LOADED=1; }
  printf '%s\n' "$VAULT_KEYS"
}

vault_forget() {
  VAULT_KEYS_LOADED=0
  VAULT_BACKEND=""
}

# vault_set KEY VALUE: one secret in Vault
vault_set() {
  local file
  file="$(mktemp)"
  python3 -c 'import sys, yaml; print(yaml.safe_dump({sys.argv[1]: sys.argv[2]}))' "$1" "$2" >"$file"
  vault putmany "$file"
  local rc=$?
  rm -f "$file"
  vault_forget
  return $rc
}

vault_delete() {
  vault delete "$1"
  vault_forget
}

# vault_write KEY VALUE: sets a top-level key of vault.yml (the value is a string)
vault_write() {
  ensure_dirs
  yaml set "$GITOPS_VAULT_FILE" "$1" "json:$(python3 -c 'import json,sys; print(json.dumps(sys.argv[1]))' "$2")"
  vault_forget
}

# vars_keys: names of the variables and secrets kept in vars.yml
vars_keys() {
  yaml top "$GITOPS_VARS" 2>/dev/null | cut -f1
}
