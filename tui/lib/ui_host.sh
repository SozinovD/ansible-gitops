#!/usr/bin/env bash
# Host screen: state of ansible-pull, a run started now, the journal.

ui_host() {
  local choice on_device
  on_device=no
  [[ "$GITOPS_ROOT" == /etc/ansible-gitops ]] && on_device=yes
  while true; do
    choice="$(menu "Хост $HOST_NAME" \
      status "Статус: timer и последний запуск" \
      roles "Роли хоста и их источники" \
      files "Файлы настройки устройства" \
      $( [[ "$on_device" == yes ]] && printf '%s ' run "Применить сейчас (запуск ansible-pull)" log "Журнал ansible-pull" ) \
      back "Назад")" || return
    case "$choice" in
      status) ui_host_status ;;
      roles) ui_host_roles ;;
      files) ui_host_files ;;
      run)
        confirm "Запустить ansible-pull сейчас? Текущая сессия TUI не мешает: запуск идёт под flock." yes \
          && systemctl start --no-block ansible-pull.service \
          && info "ansible-pull запущен в фоне. Журнал: Хост -> Журнал ansible-pull." || true
        ;;
      log) show <(journalctl -u ansible-pull.service -n 300 --no-pager 2>&1) "Журнал ansible-pull" || true ;;
      back) return ;;
    esac
  done
}

ui_host_status() {
  local text
  text="$(mktemp)"
  {
    if [[ "$GITOPS_ROOT" == /etc/ansible-gitops ]]; then
      echo "timer: $(systemctl is-active ansible-pull.timer 2>&1), enabled: $(systemctl is-enabled ansible-pull.timer 2>&1)"
      systemctl show ansible-pull.service -p Result -p ExecMainStatus -p ExecMainExitTimestamp 2>&1
      echo
      systemctl list-timers ansible-pull.timer --no-pager --all 2>&1 | head -n 3
      echo
      echo "следующий запуск: $(systemctl show ansible-pull.timer -p NextElapseUSecRealtime 2>&1 | cut -d= -f2)"
    else
      echo "Статус systemd показывается только на устройстве (GITOPS_ROOT=$GITOPS_ROOT)."
    fi
    echo
    echo "Корень настройки: $GITOPS_ROOT"
    echo "Выгрузка ansible-pull: $GITOPS_CHECKOUT"
    echo "Наслоенные репозитории: $GITOPS_REPOS_DIR"
    echo
    echo "Роли хоста:"
    role_state state | awk -F'\t' '{ printf "  %-32s %s%s\n", $1, $2, ($3 == "yes" ? "  (отключена)" : "") }'
  } >"$text"
  printf '\n%.0s' {1..12} >>"$text"
  show "$text" "Статус хоста $HOST_NAME"
  rm -f "$text"
}

ui_host_files() {
  local file list
  list="$(mktemp)"
  for file in "$GITOPS_ROOT"/*; do
    [[ -e "$file" ]] && printf '%-14s %s строк, права %s\n' "$(basename "$file")" "$( [[ -d "$file" ]] && echo каталог || wc -l <"$file")" "$(stat -c %a "$file")"
  done >"$list"
  printf '\nФайлы в %s (root 600). Значения меняются экранами TUI.\n' "$GITOPS_ROOT" >>"$list"
  show "$list" "Файлы настройки устройства"
  rm -f "$list"
}
