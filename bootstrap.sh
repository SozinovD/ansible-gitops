#!/usr/bin/env bash
set -euo pipefail

REPO_URL="${REPO_URL:-https://github.com/SozinovD/ansible-gitops.git}"
BRANCH="${BRANCH:-main}"
DEPLOY_KEY="${DEPLOY_KEY:-}"
ROLES_FILE="${ROLES_FILE:-}"
VARS_FILE="${VARS_FILE:-}"
WORKDIR="$(mktemp -d)"

SUDO=""
if [ "$(id -u)" -ne 0 ]; then
  SUDO="sudo"
fi

cleanup() {
  $SUDO rm -rf "$WORKDIR"
}
trap cleanup EXIT

$SUDO apt-get update
$SUDO apt-get install -y ansible git python3-apt

if [ -n "$DEPLOY_KEY" ]; then
  $SUDO install -d -m 0700 /etc/ansible-pull
  $SUDO install -m 0600 "$DEPLOY_KEY" /etc/ansible-pull/id_ed25519
  $SUDO GIT_SSH_COMMAND="ssh -i /etc/ansible-pull/id_ed25519 -o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new" \
    git clone --branch "$BRANCH" "$REPO_URL" "$WORKDIR"
else
  git clone --branch "$BRANCH" "$REPO_URL" "$WORKDIR"
fi

if [ -n "$ROLES_FILE" ] || [ -n "$VARS_FILE" ]; then
  $SUDO install -d -m 0700 /etc/ansible-gitops
fi
if [ -n "$ROLES_FILE" ]; then
  $SUDO install -m 0600 "$ROLES_FILE" /etc/ansible-gitops/roles.yml
fi
if [ -n "$VARS_FILE" ]; then
  $SUDO install -m 0600 "$VARS_FILE" /etc/ansible-gitops/vars.yml
fi

cd "$WORKDIR"
LOCK_FILE="$(awk '$1 == "ansible_pull_lock_file:" { print $2 }' roles/ansible_pull/defaults/main.yml)"
$SUDO flock "$LOCK_FILE" ansible-playbook -i "$(hostname)," -c local local.yml
