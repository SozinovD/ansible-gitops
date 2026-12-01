#!/bin/sh
set -eu
image=$1
shift
awg() {
  docker run -i --rm --entrypoint awg "$image" "$@"
}
for name in "$@"; do
  private_key=$(awg genkey)
  public_key=$(printf '%s\n' "$private_key" | awg pubkey)
  preshared_key=$(awg genpsk)
  printf '%s %s %s %s\n' "$name" "$private_key" "$public_key" "$preshared_key"
done
