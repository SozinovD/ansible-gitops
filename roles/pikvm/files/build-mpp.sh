#!/bin/sh
# Builds Rockchip MPP (librockchip-mpp) at a pinned commit and mpp-bridge (the vendored
# sources in $SRC/mpp-bridge) on the board itself. Nothing goes into system library paths:
# MPP is installed under $PREFIX and the bridge binary gets an rpath to $PREFIX/lib.
#
#   PREFIX=... SRC=... COMMIT=<git sha> REPO=... JOBS=2 BIN=... sh build-mpp.sh check|build
#
# check: prints "ok" when the installed files still match the stamp of the last build,
#        "rebuild" otherwise. The stamp is the sha256 of the MPP commit, the bridge and
#        script sources and the checksums of the installed files, so only real changes
#        (new commit, changed source, missing or replaced file) trigger a rebuild.
# build: clones or updates $SRC/mpp to COMMIT, builds and installs it, builds the bridge
#        and installs the binary.
set -eu

PREFIX=${PREFIX:?}
SRC=${SRC:?}
COMMIT=${COMMIT:?}
REPO=${REPO:-https://github.com/rockchip-linux/mpp}
JOBS=${JOBS:-2}
BIN=${BIN:-/usr/local/bin/mpp-bridge}

SCRIPT=$(cd "$(dirname "$0")" && pwd)/$(basename "$0")
MPP_DIR="$SRC/mpp"
BRIDGE_DIR="$SRC/mpp-bridge"
STAMP="$SRC/.mpp-built"
LIBS="$PREFIX/lib/librockchip_mpp.so.0 $PREFIX/lib/librockchip_vpu.so.0"

fingerprint() {
	echo "mpp $COMMIT"
	cat "$SCRIPT" "$BRIDGE_DIR/Makefile" "$BRIDGE_DIR"/src/*
	for f in $LIBS "$BIN"; do
		sha256sum "$f" 2>/dev/null || echo "missing $f"
	done
}

case "${1:-}" in
check)
	want=$(fingerprint | sha256sum | awk '{print $1}')
	have=$(cat "$STAMP" 2>/dev/null || true)
	if [ -n "$have" ] && [ "$want" = "$have" ]; then
		echo ok
	else
		echo rebuild
	fi
	;;
build)
	if [ ! -d "$MPP_DIR/.git" ]; then
		rm -rf "$MPP_DIR"
		git init -q "$MPP_DIR"
		git -C "$MPP_DIR" remote add origin "$REPO"
	fi
	git -C "$MPP_DIR" fetch -q --depth 1 origin "$COMMIT"
	git -C "$MPP_DIR" checkout -q --detach FETCH_HEAD
	cmake -S "$MPP_DIR" -B "$MPP_DIR/build" -DCMAKE_BUILD_TYPE=Release -DBUILD_TEST=OFF -DBUILD_SHARED=ON -DCMAKE_INSTALL_PREFIX="$PREFIX"
	cmake --build "$MPP_DIR/build" -j "$JOBS"
	cmake --install "$MPP_DIR/build"
	make -C "$BRIDGE_DIR" clean >/dev/null 2>&1 || true
	make -C "$BRIDGE_DIR" MPP_PREFIX="$PREFIX" -j "$JOBS"
	install -m 0755 "$BRIDGE_DIR/mpp-bridge" "$BIN"
	fingerprint | sha256sum | awk '{print $1}' > "$STAMP"
	;;
*)
	echo "usage: $0 check|build" >&2
	exit 2
	;;
esac
