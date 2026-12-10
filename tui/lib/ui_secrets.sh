#!/usr/bin/env bash
# Secrets screen: the Vault store of the host and the keys it holds.

source "$(dirname "${BASH_SOURCE[0]}")/secrets.sh"

ui_secrets() {
  local choice url backend items=()
  while true; do
    backend="$(vault_backend)"
    url="$(yamlv "$GITOPS_VAULT_FILE" url | json)"
    if [[ "$backend" == vault ]]; then
      items=(test "Подключение: Vault $url" keys "Ключи хоста в Vault ($(vault_keys | grep -c .))"
        setup "Изменить настройки Vault" plain "Отключить Vault: секреты только в vars.yml")
    else
      items=(setup "Настроить HashiCorp Vault…")
    fi
    items+=(file "Ключи в vars.yml на устройстве ($(vars_keys | grep -c .))" back "Назад")
    choice="$(menu "Хранилище секретов: $( [[ "$backend" == vault ]] && echo Vault || echo 'vars.yml без шифрования')" "${items[@]}")" || return
    case "$choice" in
      setup) vault_setup ;;
      test)
        [[ -n "$(vault test 2>&1)" ]] && info "$(vault test 2>&1)" || true
        vault_forget
        ;;
      keys) vault_keys_screen ;;
      file) ui_vars_keys ;;
      plain)
        confirm "Отключить Vault? Переменные из Vault перестанут читаться, записи в нём останутся." \
          && vault_write backend none
        ;;
      back) return ;;
    esac
  done
}

# vault_setup: the wizard over vault.yml
vault_setup() {
  local url auth value mount path
  url="$(yamlv "$GITOPS_VAULT_FILE" url | json)"
  input url "Адрес Vault, например https://vault.example.com:8200" "$url" || return
  [[ "$url" =~ ^https?:// ]] || { die "Адрес должен начинаться с http:// или https://" || true; return; }
  auth="$(menu "Способ входа в Vault" \
    token "Токен (у устройства есть постоянный токен)" \
    userpass "Имя пользователя и пароль" \
    approle "AppRole (role_id и secret_id)" \
    back "Назад")" || return
  [[ "$auth" != back ]] || return
  case "$auth" in
    token)
      secret value "Токен Vault" || return
      [[ -n "$value" ]] || return
      vault_write token "$value"
      ;;
    userpass)
      input value "Имя пользователя" "$(yamlv "$GITOPS_VAULT_FILE" username | json)" || return
      vault_write username "$value"
      secret value "Пароль" || return
      [[ -n "$value" ]] || return
      vault_write password "$value"
      ;;
    approle)
      secret value "role_id" || return
      vault_write role_id "$value"
      secret value "secret_id" || return
      [[ -n "$value" ]] || return
      vault_write secret_id "$value"
      ;;
  esac
  input mount $'Точка монтирования хранилища ключ-значение\n(по умолчанию в Vault — secret)' "$(yamlv "$GITOPS_VAULT_FILE" mount | json)" || return
  [[ -n "$mount" ]] || mount=secret
  input path $'Путь секрета внутри хранилища, ключи этого хоста.\nПо умолчанию ansible/<хост>' "${path:-ansible/$HOST_NAME}" || return
  [[ -n "$path" ]] || path="ansible/$HOST_NAME"
  vault_write url "$url"
  vault_write auth "$auth"
  vault_write mount "$mount"
  vault_write path "$path"
  vault_write backend vault
  info "$(vault test 2>&1)

Файл $GITOPS_VAULT_FILE, права 600. При недоступном Vault запуск ansible-pull
завершается ошибкой, ничего не меняя (required: true)." || true
  vault_forget
}

# vault_keys_screen: the keys of the host in Vault
vault_keys_screen() {
  local choice name value keys
  while true; do
    keys="$(vault_keys)"
    local items=() text
    while IFS= read -r name; do
      [[ -n "$name" ]] && items+=("$name" "$name")
    done <<<"$keys"
    items+=(new "Новый ключ…" back "Назад")
    choice="$(menu "Ключи хоста в Vault ($(yamlv "$GITOPS_VAULT_FILE" mount | json)/$(yamlv "$GITOPS_VAULT_FILE" path | json))" "${items[@]}")" || return
    case "$choice" in
      new)
        input name "Имя ключа — имя переменной роли, например wifi_hotspot_ap_passphrase" "" || continue
        [[ "$name" =~ ^[A-Za-z0-9_]+$ ]] || { die "Имя: латиница, цифры и _" || true; continue; }
        secret value "Значение ключа $name" || continue
        vault_set "$name" "$value" && info "Ключ $name записан в Vault." || true
        ;;
      back) return ;;
      *)
        ui_vault_key "$choice"
        ;;
    esac
  done
}

# ui_vault_key NAME: one key of Vault
ui_vault_key() {
  local name="$1" choice value
  choice="$(menu "Ключ $name" show "Показать значение" change "Изменить значение" delete "Удалить ключ" back "Назад")" || return
  case "$choice" in
    show)
      value="$(vault get "$name" 2>&1)" && info "$name = $value" || info "$value"
      ;;
    change)
      secret value "Новое значение ключа $name" || return
      vault_set "$name" "$value" && info "Ключ $name обновлён." || true
      ;;
    delete)
      confirm "Удалить ключ $name из Vault?" && vault_delete "$name"
      ;;
  esac
}

# ui_vars_keys: the variables and secrets kept in vars.yml
ui_vars_keys() {
  local list name choice
  list="$(mktemp)"
  vars_keys | sort >"$list"
  printf '\nФайл %s (root 600). Значения меняются в карточке роли:\nРоли -> роль -> Переменные -> секрет.' "$GITOPS_VARS" >>"$list"
  show "$list" "Ключи в vars.yml"
  rm -f "$list"
}
