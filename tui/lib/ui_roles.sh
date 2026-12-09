#!/usr/bin/env bash
# Roles screen: search over the catalog, then the role view.

# ui_host_roles: the effective role list with its sources
ui_host_roles() {
  local list
  list="$(mktemp)"
  {
    echo "Порядок соответствует порядку применения."
    echo "Источники: репозиторий — host_vars/group_vars основного репозитория,"
    echo "репозиторий <алиас> — наслоенное репозиторий, roles.yml — это устройство."
    echo
    role_state state | awk -F'\t' '{ printf "%-32s %s%s\n", $1, $2, ($3 == "yes" ? "  (отключена через remove_roles)" : "") }'
    printf '\n%.0s' {1..30}
  } >"$list"
  show "$list" "Роли хоста $HOST_NAME"
  rm -f "$list"
}

SOURCE_REPO="репозиторий"
SOURCE_GALAXY="galaxy"

source "$(dirname "${BASH_SOURCE[0]}")/roles.sh"
source "$(dirname "${BASH_SOURCE[0]}")/ui_role_view.sh"

ui_roles() {
  local query="" choice name source dir desc
  local found items
  while true; do
    roles_build
    input query $'Поиск ролей: имя, описание или текст из README.\nПусто — все роли. Enter — список, Esc — назад.' "$query" || return
    found="$(roles_find "$query")"
    items=()
    while IFS=$'\t' read -r name source dir desc; do
      [[ -n "$name" ]] || continue
      [[ "$source" == repo ]] && source="$SOURCE_REPO"
      [[ -n "$desc" ]] || desc="нет описания"
      items+=("$name" "${desc:0:70} [$source]")
    done <<<"$found"
    if [[ ${#items[@]} -eq 0 ]]; then
      die "Ничего не найдено по запросу «$query»" || true
      query=""
      continue
    fi
    items=("_host" "Роли этого хоста: $(role_state state | awk -F'\t' '$3 != "yes"' | wc -l) применяются, $(role_state state | awk -F'\t' '$3 == "yes"' | wc -l) отключено" "${items[@]}")
    choice="$(menu "Роли по запросу «${query:-все}» ($(( ${#items[@]} / 2 - 1 ))). Esc — новый поиск" "${items[@]}")" || return
    if [[ "$choice" == _host ]]; then
      ui_host_roles
      continue
    fi
    ui_role_view "$choice" "$(role_dir "$choice")"
  done
}
