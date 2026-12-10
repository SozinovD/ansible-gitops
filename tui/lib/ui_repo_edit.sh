#!/usr/bin/env bash
# Edit a layered repository: url, version, alias, credential, secrets.

ui_repo_edit() {
  local name="$1" url version alias cred secrets choice value kind
  while true; do
    url="$(repo_get "$name" url)"
    version="$(repo_get "$name" version)"
    alias="$(repo_get "$name" alias)"
    cred="$(repo_get "$name" credential)"
    secrets="$(repo_get "$name" secrets)"
    choice="$(menu "Репозиторий $name" \
      url "URL: $url" \
      version "Ветка, тег или коммит: ${version:-main}" \
      alias "Алиас ролей: ${alias:-?}" \
      credential "Доступ: ${cred:-нет}" \
      secrets "Секреты репозитория (host_vars поверх vars.yml): $([[ "$secrets" == true ]] && echo да || echo нет)" \
      test "Проверить доступ" \
      remove "Удалить из списка" \
      back "Назад")" || return
    case "$choice" in
      url)
        input value "URL репозитория" "$url" || continue
        [[ "$value" =~ ^(https?://|git@|ssh://) ]] || { die "Некорректный URL" || true; continue; }
        repo_write "$name" "$value" "$version" "$alias" "$cred" "$([[ "$secrets" == true ]] && echo true)"
        ;;
      version)
        input value "Ветка, тег или коммит" "${version:-main}" || continue
        repo_write "$name" "$url" "$value" "$alias" "$cred" "$([[ "$secrets" == true ]] && echo true)"
        ;;
      alias)
        input value $'Алиас — префикс ролей репозитория (<алиас>.<роль>), [a-z0-9_]' "$alias" || continue
        alias_check "$value" "$name" || continue
        repo_write "$name" "$url" "$version" "$value" "$cred" "$([[ "$secrets" == true ]] && echo true)"
        ;;
      credential)
        value="$(cred_pick "$cred")" || continue
        cred_host_check "$url" "$value" || continue
        repo_write "$name" "$url" "$version" "$alias" "$value" "$([[ "$secrets" == true ]] && echo true)"
        ;;
      secrets)
        [[ "$secrets" == true ]] && value="" || value="true"
        repo_write "$name" "$url" "$version" "$alias" "$cred" "$value"
        ;;
      test)
        info "$(repo_test "$url" "$cred")" || true
        ;;
      remove)
        confirm "Удалить репозиторий $name из списка?
Выгрузка останется в $GITOPS_REPOS_DIR, роли вида $alias.* перестанут применяться." \
          && yaml del-item "$GITOPS_REPOS_FILE" repos "$(json_obj "name=$name")"
        [[ "$(yamlv "$GITOPS_REPOS_FILE" "repos" | grep -c "\"name\": \"$name\"")" -eq 0 ]] && return
        ;;
      back) return ;;
    esac
  done
}

# repo_get NAME KEY: plain value of a field of a layered repository ("" when unset)
repo_get() {
  yamlv "$GITOPS_REPOS_FILE" "repos" | python3 -c '
import json, sys
rows = json.load(sys.stdin) or []
print(next((str(r.get(k, "")) for r in rows if isinstance(r, dict) and r.get("name") == sys.argv[1]), ""))' "$1" "$2"
}

# alias_check ALIAS [NAME]: the alias is valid and not taken by another repository
alias_check() {
  [[ "$1" =~ ^[a-z0-9][a-z0-9_]*$ ]] || { die "Алиас: латиница, цифры и _, с буквы или цифры" || true; return 1; }
  local name _ alias
  while IFS=$'\t' read -r name _ _ alias _ _; do
    if [[ "$alias" == "$1" && "$name" != "${2:-}" ]]; then
      die "Алиас $1 уже используется репозиторием $name" || true
      return 1
    fi
  done < <(repos_rows)
  return 0
}
