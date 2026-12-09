#!/usr/bin/env bash
# Roles screen: search over the catalog, then the role view.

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
    choice="$(menu "Найдено $(( ${#items[@]} / 2 )) ролей по запросу «${query:-все}»" "${items[@]}")" || return
    ui_role_view "$choice" "$(role_dir "$choice")"
  done
}
