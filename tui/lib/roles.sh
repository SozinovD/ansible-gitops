#!/usr/bin/env bash
# Role catalog: the main checkout, external roles and the layered repositories.

ROLE_INFO="$GITOPS_REPO_DIR/role_info.py"
CATALOG=""

# layered_aliases: "name<TAB>alias" lines of the layered repositories
layered_aliases() {
  [[ -r "$GITOPS_REPOS_FILE" ]] || return 0
  python3 - "$GITOPS_REPOS_FILE" <<'EOF'
import sys, yaml
try:
    repos = (yaml.safe_load(open(sys.argv[1])) or {}).get("repos") or []
    for repo in repos:
        if isinstance(repo, dict):
            print(f"{repo.get('name', '')}\t{repo.get('alias', '')}")
except (OSError, yaml.YAMLError, AttributeError):
    pass
EOF
}

# roles_build: CATALOG = "name<TAB>source<TAB>dir<TAB>description" lines
roles_build() {
  local specs=("repo==${GITOPS_CHECKOUT}" "galaxy==${GITOPS_EXT_ROLES_DIR}")
  local name alias
  while IFS=$'\t' read -r name alias; do
    [[ -n "$name" && -d "$GITOPS_REPOS_DIR/$name" ]] && specs+=("${alias:+$alias.}${name}=${GITOPS_REPOS_DIR}/${name}")
  done < <(layered_aliases)
  CATALOG="$(python3 "$ROLE_INFO" scan "${specs[@]}" 2>/dev/null)"
}

# roles_find QUERY: catalog lines matching the name, description or README
# (empty = all); an exact name comes first, then names containing the query
roles_find() {
  local query="${1,,}" name source dir desc
  local exact="" named=""
  while IFS=$'\t' read -r name source dir desc; do
    [[ -n "$name" ]] || continue
    if [[ "${name,,}" == "$query" ]]; then
      exact+="$name"$'\t'"$source"$'\t'"$dir"$'\t'"$desc"$'\n'
    elif [[ -z "$query" || "${name,,} ${desc,,}" == *"$query"* ]] || grep -qiF -- "$query" "$dir/README.md" 2>/dev/null; then
      named+="$name"$'\t'"$source"$'\t'"$dir"$'\t'"$desc"$'\n'
    fi
  done <<<"$CATALOG"
  printf '%s%s' "$exact" "$named"
}

# role_dir NAME: directory of the role, empty when unknown
role_dir() {
  awk -F'\t' -v n="$1" '$1 == n { print $3; exit }' <<<"$CATALOG"
}
