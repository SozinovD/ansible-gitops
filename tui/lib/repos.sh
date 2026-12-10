#!/usr/bin/env bash
# Data layer of the repositories and their credentials (repos.yml, creds/).

# ensure_dirs: root-only directories of the device config
ensure_dirs() {
  [[ -d "$GITOPS_ROOT" ]] || install -d -m 700 "$GITOPS_ROOT"
  [[ -d "$GITOPS_CREDS_DIR" ]] || install -d -m 700 "$GITOPS_CREDS_DIR"
}

# json_obj KEY=VALUE...: JSON object, empty values are skipped
json_obj() {
  python3 -c 'import json,sys; print(json.dumps({k: v for k, v in (a.split("=", 1) for a in sys.argv[1:]) if v != ""}))' "$@"
}

# config_repo_write URL VERSION [CRED]: the main configuration repository
config_repo_write() {
  ensure_dirs
  yaml set "$GITOPS_REPOS_FILE" config_repo "json:$(json_obj "url=$1" "version=${2:-main}" "credential=${3:-}")"
}

# repo_write NAME URL VERSION ALIAS [CRED] [SECRETS]: adds or updates a layered repository
repo_write() {
  ensure_dirs
  yaml set-item "$GITOPS_REPOS_FILE" repos "$(json_obj "name=$1")" "json:$(json_obj "url=$2" "version=${3:-main}" "alias=$4" "credential=${5:-}" "secrets=${6:-}")"
}

# repos_rows: "name<TAB>url<TAB>version<TAB>alias<TAB>credential<TAB>secrets" lines
repos_rows() {
  [[ -r "$GITOPS_REPOS_FILE" ]] || return 0
  yaml rows "$GITOPS_REPOS_FILE" repos name url version alias credential secrets 2>/dev/null
}

# config_repo_field KEY: JSON scalar of the main configuration repository, empty when unset
config_repo_field() {
  [[ -r "$GITOPS_REPOS_FILE" ]] || return 0
  yamlv "$GITOPS_REPOS_FILE" "config_repo.$1"
}

cred_names() {
  [[ -r "$GITOPS_REPOS_FILE" ]] || return 0
  yaml keys "$GITOPS_REPOS_FILE" credentials 2>/dev/null
}

cred_kind() {
  yamlv "$GITOPS_REPOS_FILE" "credentials.$1.kind" | json
}

# cred_write NAME KIND CONTENT...: stores the credential file (root 600) and its entry
cred_write() {
  local name="$1" kind="$2" file
  shift 2
  ensure_dirs
  file="$GITOPS_CREDS_DIR/$name"
  (umask 077 && printf '%s\n' "$@" >"$file")
  yaml set-map "$GITOPS_REPOS_FILE" credentials "$name" "json:{\"kind\": \"$kind\"}"
}

cred_delete() {
  rm -f "$GITOPS_CREDS_DIR/$1"
  yaml del-map "$GITOPS_REPOS_FILE" credentials "$1"
}

# repo_env CRED: prints "VAR=value" lines of the git environment for a credential
repo_env() {
  local kind file helper
  [[ -n "$1" ]] || return 0
  kind="$(cred_kind "$1")"
  file="$GITOPS_CREDS_DIR/$1"
  if [[ "$kind" == ssh ]]; then
    printf 'GIT_SSH_COMMAND=ssh -i %s -o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new\n' "$file"
  elif [[ "$kind" == https ]]; then
    helper="$(mktemp)"
    printf '#!/bin/sh\ncase "$1" in Username*) sed -n 1p %q ;; *) sed -n 2p %q ;; esac\n' "$file" "$file" >"$helper"
    chmod 700 "$helper"
    printf 'GIT_ASKPASS=%s\nGIT_TERMINAL_PROMPT=0\nGITOPS_TMP_ASKPASS=%s\n' "$helper" "$helper"
  fi
}

# repo_test URL CRED: git ls-remote with the credential of the repository
repo_test() {
  local env_line name value out rc=0
  local -A env_vars=()
  while IFS= read -r env_line; do
    name="${env_line%%=*}"
    value="${env_line#*=}"
    env_vars[$name]="$value"
  done < <(repo_env "$2")
  out="$(timeout 40 env -u SSH_ASKPASS "${env_vars[@]}" git ls-remote --heads "$1" 2>&1)" || rc=$?
  [[ -n "${env_vars[GITOPS_TMP_ASKPASS]:-}" ]] && rm -f "${env_vars[GITOPS_TMP_ASKPASS]}"
  [[ $rc -eq 0 ]] && printf 'Доступ есть, ветки:\n%s\n' "$(head -n 15 <<<"$out")" || printf 'Нет доступа (rc=%s):\n%s\n' "$rc" "$out"
  return $rc
}

# repo_suggest_alias URL: alias from the repository name
repo_suggest_alias() {
  local base="${1%%\?*}"
  base="${base%/}"
  base="${base##*/}"
  base="${base%.git}"
  printf '%s' "${base//[^a-z0-9_]/_}" | cut -c1-16
}

# repo_host URL: git host of a URL, for the one-HTTPS-credential-per-host rule
repo_host() {
  local host="${1#*://}"
  host="${host#*@}"
  printf '%s' "${host%%/*}"
}

# cred_host_check URL CRED: one HTTPS credential per git host (the prompts carry only the host)
cred_host_check() {
  local name url _ cred
  [[ "$(cred_kind "$2")" == https ]] || return 0
  while IFS=$'\t' read -r name url _ _ cred _; do
    if [[ "$cred" != "$2" && "$(cred_kind "$cred")" == https && "$(repo_host "$url")" == "$(repo_host "$1")" ]]; then
      die "Git-хост $(repo_host "$1") уже используется репозиторием $name с учётными данными $cred. На один хост — одни HTTPS-учётные данные." || true
      return 1
    fi
  done < <(repos_rows)
  return 0
}

# cred_in_use CRED: repositories (and the main one) that use the credential
cred_in_use() {
  local name url version alias cred secrets
  while IFS=$'\t' read -r name url version alias cred secrets; do
    [[ "$cred" == "$1" ]] && printf '%s ' "$name"
  done < <(repos_rows)
  [[ "$(config_repo_field credential | json)" == "$1" ]] && printf 'config'
}
