#!/usr/bin/env bash
# Variables of a role: current values by source, override in roles.yml, vars.yml or Vault.

source "$(dirname "${BASH_SOURCE[0]}")/secrets.sh"

# var_show JSON SECRET: value for display
var_show() {
  [[ -n "$2" ]] && { printf '*****'; return; }
  [[ "$1" == null ]] && { printf '—'; return; }
  json "$1"
}

# var_prefill JSON: text for the input box; strings are shown as they are
var_prefill() {
  python3 -c 'import json,sys; v=json.loads(sys.argv[1]); print(v if isinstance(v,str) else "" if v is None else json.dumps(v))' "$1"
}

# var_simple JSON: yes when the value fits one input line
var_simple() {
  python3 -c 'import json,sys; v=json.loads(sys.argv[1]); print("no" if isinstance(v,(dict,list)) or (isinstance(v,str) and "\n" in v) else "yes")' "$1"
}

# var_edit FILE KEY CURRENT DEFAULT: one variable, scalar in a box, the rest in $EDITOR
var_edit() {
  local file="$1" key="$2" current="$3" default="$4" value tmp editor
  value="$default"
  [[ -z "$current" || "$current" == null ]] || value="$current"
  if [[ "$(var_simple "$value")" == yes ]]; then
    input tmp "Значение $key (пусто — сбросить к умолчанию)" "$(var_prefill "$value")" || return
    if [[ -z "$tmp" ]]; then
      yaml delete "$file" "$key"
    elif [[ "$(var_prefill "$value")" != "$(python3 -c 'import json,sys; print(json.dumps(sys.argv[1]))' "$tmp")" ]]; then
      yaml set "$file" "$key" "json:$(python3 -c 'import json,sys; print(json.dumps(sys.argv[1]))' "$tmp")"
    else
      yaml sety "$file" "$key" "$tmp"
    fi
    return
  fi
  editor="${VISUAL:-${EDITOR:-vi}}"
  tmp="$(mktemp)"
  python3 -c 'import json,sys,yaml; print(yaml.safe_dump({sys.argv[1]: json.loads(sys.argv[2])}, sort_keys=False, default_flow_style=False), end="")' "$key" "$value" >"$tmp"
  clear
  "$editor" "$tmp" </dev/tty >/dev/tty 2>&1 || true
  value="$(python3 -c 'import json,sys,yaml; print(json.dumps((yaml.safe_load(open(sys.argv[1])) or {}).get(sys.argv[2])))' "$tmp" "$key" 2>/dev/null)" || { rm -f "$tmp"; die "Файл не разобрался как YAML, ничего не изменено" || true; return; }
  rm -f "$tmp"
  [[ "$value" != null ]] && yaml set "$file" "$key" "json:$value" || yaml delete "$file" "$key"
}

# ui_role_var NAME ROW: one variable of a role
ui_role_var() {
  local role="$1" row="$2" choice
  local name default source value flag text
  IFS=$'\t' read -r name default source value flag text <<<"$row"
  local stores=(plain "Значение (roles.yml): $(var_show "$(yamlv "$GITOPS_ROLES_FILE" "$name")" "")")
  local in_vault=""
  if [[ -n "$flag" ]]; then
    if [[ "$(vault_backend)" == vault ]]; then
      grep -qx "$name" < <(vault_keys) && in_vault=1
      stores+=(secret "Секрет (Vault): $( [[ -n "$in_vault" ]] && echo '***** задан' || echo 'не задан')")
    else
      stores+=(secret "Секрет (vars.yml): $(var_show "$(yamlv "$GITOPS_VARS" "$name")" "$flag")")
    fi
  fi
  while true; do
    choice="$(menu "${text:-Переменная $name роли $role}" "${stores[@]}" \
      default "По умолчанию: $(var_show "$default" "")" \
      reset "Сбросить: удалить переопределение" back "Назад")" || return
    case "$choice" in
      plain)
        ensure_dirs
        var_edit "$GITOPS_ROLES_FILE" "$name" "$(yamlv "$GITOPS_ROLES_FILE" "$name")" "$default" || true
        ;;
      secret)
        if [[ "$(vault_backend)" == vault ]]; then
          var_edit_vault "$name" "$default" || true
        else
          ensure_dirs
          var_edit "$GITOPS_VARS" "$name" "$(yamlv "$GITOPS_VARS" "$name")" "$default" || true
        fi
        ;;
      reset)
        yaml delete "$GITOPS_ROLES_FILE" "$name"
        yaml delete "$GITOPS_VARS" "$name"
        [[ "$(vault_backend)" == vault ]] && grep -qx "$name" < <(vault_keys) && vault_delete "$name"
        return
        ;;
      back) return ;;
    esac
  done
}

# ui_role_vars NAME DIR: the variables of a role with their current values
ui_role_vars() {
  local role="$1" dir="$2" choice
  local name default source value flag text items=()
  while true; do
    items=()
    while IFS=$'\t' read -r name default source value flag text; do
      [[ -n "$name" ]] || continue
      if [[ -n "$source" ]]; then
        items+=("$name" "$name = $(var_show "$value" "$flag") [$source]")
      else
        items+=("$name" "$name: по умолчанию = $(var_show "$default" "")")
      fi
    done < <(role_state vars "$dir")
    items+=(back "Назад")
    choice="$(menu "Переменные роли $role (наберите имя — список перейдёт к нему)" "${items[@]}")" || return
    [[ "$choice" == back ]] && return
    ui_role_var "$role" "$(role_state vars "$dir" | awk -F'\t' -v n="$choice" '$1 == n')"
  done
}
