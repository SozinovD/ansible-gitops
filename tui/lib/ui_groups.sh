#!/usr/bin/env bash
# Host groups screen: membership of this host and the roles each group brings.

source "$(dirname "${BASH_SOURCE[0]}")/groups.sh"

ui_groups() {
  local group choice roles in_groups items=()
  while true; do
    mapfile -t in_groups < <(host_groups)
    items=()
    while IFS= read -r group; do
      [[ -n "$group" ]] || continue
      roles="$(group_roles "$group")"
      items+=("$group" "$( printf ' %s ' "${in_groups[@]}" | grep -q " $group " && echo '[в группе]' || echo '[не в группе]') $( [[ -n "$roles" ]] && echo "роли: ${roles:0:50}" || echo 'без group_vars')")
    done < <(known_groups)
    items+=(new "Новая группа" back "Назад")
    choice="$(menu "Группы хоста $HOST_NAME: ${in_groups[*]:-нет}. Enter — включить или выключить группу." "${items[@]}")" || return
    case "$choice" in
      new)
        input group $'Имя новой группы ([A-Za-z0-9_-]).\nРоли группы задаются в group_vars/<группа>.yml репозитория конфигурации.' "" || continue
        [[ "$group" =~ ^[A-Za-z0-9][A-Za-z0-9_-]*$ ]] || { die "Имя: латиница, цифры, _ и -" || true; continue; }
        printf '%s\n' "${in_groups[@]}" | grep -qx "$group" && continue
        mapfile -t in_groups < <(printf '%s\n' "${in_groups[@]}" "$group" | grep . | sort -u)
        ;;
      back) return ;;
      *)
        if printf '%s\n' "${in_groups[@]}" | grep -qx "$choice"; then
          mapfile -t in_groups < <(printf '%s\n' "${in_groups[@]}" | grep -v "^$choice\$")
        else
          [[ -n "$(group_file "$choice")" ]] || confirm "В репозиториях нет group_vars/$choice.yml. Добавить хост в группу $choice?" || continue
          mapfile -t in_groups < <(printf '%s\n' "${in_groups[@]}" "$choice" | grep . | sort -u)
        fi
        ;;
    esac
    inventory_write "${in_groups[@]}"
  done
}
