#!/usr/bin/env bash
# Repositories screen: the main configuration repository and the layered ones.

LIB_DIR="$(dirname "${BASH_SOURCE[0]}")"
source "$LIB_DIR/repos.sh"
source "$LIB_DIR/ui_repo_edit.sh"
source "$LIB_DIR/ui_repo_cred.sh"

ui_repos() {
  local choice name url version alias cred secrets items=()
  while true; do
    items=()
    url="$(config_repo_field url | json)"
    items+=(main "Основное: ${url:-репозиторий ansible-pull по умолчанию}")
    while IFS=$'\t' read -r name url version alias cred secrets; do
      [[ -n "$name" ]] || continue
      [[ "$secrets" == true ]] && secrets=" [секреты]" || secrets=""
      items+=("$name" "${alias:-?} ← ${url##*/} (ветка ${version:-main}, доступ: ${cred:-нет})${secrets}")
    done < <(repos_rows)
    items+=(add "Добавить репозиторий с ролями, host_vars или секретами"
      creds "Учётные данные ($(cred_names | wc -l))"
      back "Назад")
    choice="$(menu "Репозитории. Изменения применяются при следующем запуске ansible-pull" "${items[@]}")" || return
    case "$choice" in
      main) ui_repo_main ;;
      add) ui_repo_add ;;
      creds) ui_creds ;;
      back) return ;;
      *) ui_repo_edit "$choice" ;;
    esac
  done
}

# ui_repo_main: the repository ansible-pull tracks
ui_repo_main() {
  local choice url version cred url_new
  while true; do
    url="$(config_repo_field url | json)"
    version="$(config_repo_field version | json)"
    cred="$(config_repo_field credential | json)"
    choice="$(menu "Основное репозиторий конфигурации" \
      url "URL: ${url:-не задан}" \
      version "Ветка или версия: ${version:-main}" \
      credential "Доступ: ${cred:-нет}" \
      test "Проверить доступ" \
      reset "Вернуть репозиторий ansible-pull по умолчанию" \
      back "Назад")" || return
    case "$choice" in
      url)
        input url_new $'URL репозитория конфигурации.\nВ нём должны быть local.yml и все роли из extra_roles:\n(например, форк этого репозитория или приватный репозиторий).' "$url" || continue
        [[ "$url_new" =~ ^(https?://|git@|ssh://) ]] || { die "Некорректный URL" || true; continue; }
        config_repo_write "$url_new" "$version" "$cred"
        ;;
      version)
        input version "Ветка, тег или коммит основного репозитория" "${version:-main}" || continue
        [[ -n "$url" ]] || { die "Сначала задайте URL" || true; continue; }
        config_repo_write "$url" "$version" "$cred"
        ;;
      credential)
        cred="$(cred_pick "$cred")" || continue
        [[ -n "$url" ]] || { die "Сначала задайте URL" || true; continue; }
        config_repo_write "$url" "$version" "$cred"
        ;;
      test)
        [[ -n "$url" ]] || { die "URL не задан" || true; continue; }
        info "$(repo_test "$url" "$cred")" || true
        ;;
      reset)
        confirm "Вернуть репозиторий ansible-pull по умолчанию?" && yaml delete "$GITOPS_REPOS_FILE" config_repo
        ;;
      back) return ;;
    esac
  done
}

# ui_repo_add: a new layered repository
ui_repo_add() {
  local url name alias cred
  input url "URL репозитория (https://… или git@…)" "" || return
  [[ "$url" =~ ^(https?://|git@|ssh://) ]] || { die "Некорректный URL" || true; return; }
  name="$(repo_suggest_alias "$url")"
  input name "Имя репозитория (папка на устройстве), [a-z0-9_-]" "$name" || return
  [[ "$name" =~ ^[a-z0-9][a-z0-9_-]*$ ]] || { die "Имя: латиница, цифры, _ и -" || true; return; }
  [[ "$(repos_rows | cut -f1)" == *"$name"* ]] && { die "Репозиторий $name уже есть" || true; return; }
  input alias $'Алиас — префикс ролей репозитория (роли будут называться <алиас>.<роль>).\n[a-z0-9_], уникальный' "$(repo_suggest_alias "$url")" || return
  alias_check "$alias" || return
  cred="$(cred_pick "")" || return
  cred_host_check "$url" "$cred" || return
  repo_write "$name" "$url" main "$alias" "$cred"
  info "Репозиторий $name добавлен. Его роли появятся в поиске после первого запуска ansible-pull." || true
}
