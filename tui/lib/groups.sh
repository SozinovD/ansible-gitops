#!/usr/bin/env bash
# Data layer of the host groups: the device inventory and the group_vars of
# the configuration repositories.

# group_vars_dirs: group_vars directories of the main and the layered repositories
group_vars_dirs() {
  [[ -d "$GITOPS_CHECKOUT/group_vars" ]] && echo "$GITOPS_CHECKOUT/group_vars"
  local name
  while IFS= read -r name; do
    [[ -d "$GITOPS_REPOS_DIR/$name/group_vars" ]] && echo "$GITOPS_REPOS_DIR/$name/group_vars"
  done < <(layered_aliases | cut -f1)
}

# known_groups: groups with group_vars or already in the inventory, one per line
known_groups() {
  local dir
  {
    while IFS= read -r dir; do
      find "$dir" -mindepth 1 -maxdepth 1 ! -name 'all.yml' -printf '%f\n' 2>/dev/null
    done < <(group_vars_dirs)
    inventory_groups
  } | sed -e 's/\.ya\?ml$//' | grep -vx all | sort -u
}

# inventory_groups: groups of the inventory file
inventory_groups() {
  [[ -r "$GITOPS_INVENTORY" ]] || return 0
  awk '/^\[/ { g=$0; gsub(/[\[\]]/, "", g); print g }' "$GITOPS_INVENTORY"
}

# group_file GROUP: the first group_vars file of the group (main repository, then layered)
group_file() {
  local dir file
  while IFS= read -r dir; do
    for file in "$dir/$1.yml" "$dir/$1.yaml" "$dir/$1/main.yml"; do
      [[ -r "$file" ]] && { echo "$file"; return 0; }
    done
  done < <(group_vars_dirs)
  return 1
}

# group_roles GROUP: extra_roles of the group, space separated
group_roles() {
  local file
  file="$(group_file "$1")" || return 0
  python3 -c 'import sys, yaml; print(" ".join((yaml.safe_load(open(sys.argv[1])) or {}).get("extra_roles") or []))' "$file" 2>/dev/null
}

# group_members GROUP: hosts listed under the group in the inventory
group_members() {
  [[ -r "$GITOPS_INVENTORY" ]] || return 0
  awk -v g="$1" '/^\[/ { cur=$0; gsub(/[\[\]]/, "", cur); next } cur == g && NF && $1 !~ /^[#;]/ { print $1 }' "$GITOPS_INVENTORY"
}

# inventory_write GROUPS...: the host under its groups; no group removes the file
inventory_write() {
  local file group
  if [[ $# -eq 0 ]]; then
    rm -f "$GITOPS_INVENTORY"
    return 0
  fi
  ensure_dirs
  file="$(mktemp)"
  echo "# Managed by gitops-tui: groups of $HOST_NAME" >"$file"
  for group in "$@"; do
    { echo "[$group]"; echo "$HOST_NAME"; } >>"$file"
  done
  (umask 077 && cat "$file" >"$GITOPS_INVENTORY")
  rm -f "$file"
}
