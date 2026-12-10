#!/usr/bin/env bash
# Role view: card with the variables in effect, add or remove on this host.

source "$(dirname "${BASH_SOURCE[0]}")/ui_role_vars.sh"

# role_state_line NAME: "source<TAB>removing" of a role in the effective list
role_state_line() {
  role_state state | awk -F'\t' -v n="$1" '$1 == n { print $2 "\t" $3; exit }'
}

ui_role_view() {
  local name="$1" dir="$2" choice card source removing rows overridden
  card="$(mktemp)"
  role_state vars "$dir" >"$card.rows"
  python3 "$ROLE_INFO" card "$dir" "$card.rows" >"$card"
  show "$card" "$name" || true
  while true; do
    role_state vars "$dir" >"$card.rows"
    rows=$(( $(wc -l <"$card.rows") ))
    overridden="$(awk -F'\t' '$3 != ""' "$card.rows" | wc -l)"
    IFS=$'\t' read -r source removing < <(role_state_line "$name")
    local items=(card "Карточка роли: переменные по умолчанию и текущие"
      vars "Переменные: переопределено $overridden из $rows")
    if [[ -z "$source" ]]; then
      items+=(add "Добавить роль на этот хост")
    else
      [[ "$removing" == yes ]] || items+=(exclude "Не применять на этом хосте (remove_roles)")
      [[ "$removing" == yes ]] && items+=(include "Снова применять (убрать из remove_roles)")
      [[ "$source" == roles.yml ]] && items+=(drop "Убрать из списка ролей этого хоста")
      items+=(state "Откуда роль: $source")
    fi
    items+=(readme "README роли" back "Назад к поиску")
    choice="$(menu "Роль: $name" "${items[@]}")" || { rm -f "$card" "$card.rows"; return; }
    case "$choice" in
      card)
        python3 "$ROLE_INFO" card "$dir" "$card.rows" >"$card"
        show "$card" "$name" || true
        ;;
      vars) ui_role_vars "$name" "$dir" ;;
      add)
        ensure_dirs
        yaml list-remove "$GITOPS_ROLES_FILE" remove_roles "$name"
        yaml list-add "$GITOPS_ROLES_FILE" extra_roles "$name"
        info "Роль $name добавлена в $GITOPS_ROLES_FILE и будет применена при следующем запуске ansible-pull." || true
        ;;
      exclude)
        confirm "Внести роль $name в remove_roles?
При следующем запуске выполнится tasks/remove.yml роли (если есть), затем роль будет пропущена." \
          && yaml list-add "$GITOPS_ROLES_FILE" remove_roles "$name"
        ;;
      include) yaml list-remove "$GITOPS_ROLES_FILE" remove_roles "$name" ;;
      drop)
        confirm "Убрать роль $name из списка этого хоста? Задачи удаления не выполняются." \
          && yaml list-remove "$GITOPS_ROLES_FILE" extra_roles "$name" \
          && yaml list-remove "$GITOPS_ROLES_FILE" remove_roles "$name"
        ;;
      state)
        info "Роль $name назначена источником «$source».$( [[ "$source" != roles.yml ]] && printf '\n\nИзменить это можно только там; на устройстве роль можно отключить через remove_roles.')" || true
        ;;
      readme) show "$dir/README.md" "README: $name" || true ;;
      back) rm -f "$card" "$card.rows"; return ;;
    esac
  done
}
