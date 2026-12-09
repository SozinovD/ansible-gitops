#!/usr/bin/env bash
# Role view: card with variables, README pager.

ui_role_view() {
  local name="$1" dir="$2" choice card
  card="$(mktemp)"
  python3 "$ROLE_INFO" card "$dir" >"$card"
  show "$card" "$name" || true
  while true; do
    choice="$(menu "Роль: $name" \
      card "Карточка роли: переменные и значения по умолчанию" \
      readme "README роли" \
      back "Назад к поиску")" || return
    case "$choice" in
      card) show "$card" "$name" || true ;;
      readme) show "$dir/README.md" "README: $name" || true ;;

      back) rm -f "$card"; return ;;
    esac
  done
}
