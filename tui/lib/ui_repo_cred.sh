#!/usr/bin/env bash
# Git credentials of the repositories: pick, create, manage.

# cred_pick [CURRENT]: prints the chosen credential name (empty = public repository)
cred_pick() {
  local choice name
  local items=("none" "Без учётных данных (публичный репозиторий)")
  while IFS= read -r name; do
    items+=("$name" "$name ($(cred_kind "$name"))$( [[ "$name" == "${1:-}" ]] && printf ' — текущие')")
  done < <(cred_names)
  items+=("new" "Новые учётные данные…")
  choice="$(menu "Доступ к репозиторию" "${items[@]}")" || return 1
  [[ "$choice" == none ]] && return 0
  if [[ "$choice" == new ]]; then
    cred_create || return 1
  else
    printf '%s\n' "$choice"
  fi
}

# cred_create: prints the name of the new credential
cred_create() {
  local name kind choice user token file tmp
  input name $'Имя учётных данных (латиница, цифры, _ и -),\nнапример github или gitlab-work' "" || return 1
  [[ "$name" =~ ^[a-z0-9][a-z0-9_-]*$ ]] || { die "Имя: латиница, цифры, _ и -" || true; return 1; }
  [[ -z "$(cred_kind "$name")" ]] || { die "Учётные данные $name уже есть" || true; return 1; }
  choice="$(menu "Тип учётных данных для $name" \
    https "HTTPS: имя пользователя и токен" \
    ssh "SSH: закрытый ключ (deploy key)")" || return 1
  case "$choice" in
    https)
      input user "Имя пользователя (для GitHub: x-access-token)" "" || return 1
      secret token "Токен доступа" || return 1
      [[ -n "$user" && -n "$token" ]] || { die "Нужны и пользователь, и токен" || true; return 1; }
      cred_write "$name" https "$user" "$token"
      ;;
    ssh)
      choice="$(menu "Откуда взять закрытый ключ?" \
        gen "Сгенерировать новую пару ключей (открытый ключ нужно добавить на git-сервер)" \
        import "Импортировать существующий ключ из файла")" || return 1
      tmp="$(mktemp -d)"
      if [[ "$choice" == gen ]]; then
        ssh-keygen -q -t ed25519 -N "" -C "ansible-gitops@$HOST_NAME" -f "$tmp/key" || { rm -rf "$tmp"; return 1; }
        file="$tmp/key"
      else
        input file "Путь к закрытому ключу на этом устройстве" "" || { rm -rf "$tmp"; return 1; }
        [[ -r "$file" ]] || { die "Файл $file не читается" || true; rm -rf "$tmp"; return 1; }
      fi
      cred_write "$name" ssh "$(cat "$file")"
      [[ "$choice" == gen ]] && info "Открытый ключ (добавьте его на git-сервер как deploy key):\n\n$(cat "$tmp/key.pub")" || true
      rm -rf "$tmp"
      ;;
  esac
  printf '%s\n' "$name"
}

# ui_creds: list of the credentials
ui_creds() {
  local choice name kind used
  local items=()
  while IFS= read -r name; do
    used="$(cred_in_use "$name")"
    items+=("$name" "$(cred_kind "$name")$( [[ -n "$used" ]] && printf ' — используют: %s' "$used")")
  done < <(cred_names)
  items+=("new" "Новые учётные данные…" "back" "Назад")
  choice="$(menu "Учётные данные (файлы в $GITOPS_CREDS_DIR)" "${items[@]}")" || return
  if [[ "$choice" == new ]]; then
    cred_create || true
    return
  fi
  [[ "$choice" == back ]] && return
  name="$choice"
  kind="$(cred_kind "$name")"
  used="$(cred_in_use "$name")"
  if [[ "$kind" == ssh ]]; then
    info "Открытый ключ $name:\n\n$(ssh-keygen -y -P "" -f "$GITOPS_CREDS_DIR/$name" 2>/dev/null || echo 'не удалось прочитать ключ')"
  else
    info "Учётные данные $name: пользователь $(sed -n 1p "$GITOPS_CREDS_DIR/$name" 2>/dev/null), токен: $(sed -n 2p "$GITOPS_CREDS_DIR/$name" 2>/dev/null | tr -c '\n' '*')"
  fi
  confirm "Удалить учётные данные $name?" && { cred_delete "$name"; info "Учётные данные $name удалены$( [[ -n "$used" ]] && printf ', но репозитории используют их: %s' "$used")." || true; }
}
