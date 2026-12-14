#!/bin/sh
# Builds Rockchip MPP (librockchip-mpp) at a pinned commit, librga (the im2d API of the Rockchip
# 2D engine, shipped prebuilt for aarch64) and mpp-bridge (the vendored sources in $SRC/mpp-bridge)
# on the board itself. Nothing goes into system library paths: MPP and librga are installed under
# $PREFIX and the bridge binary gets an rpath to $PREFIX/lib.
#
#   PREFIX=... SRC=... COMMIT=<git sha> REPO=... JOBS=2 BIN=... sh build-mpp.sh check|build
#   RGA_COMMIT=<git sha> [RGA_REPO=... RGA_LIB_SHA256=sha256:<digest>]
#
# RGA_COMMIT empty: no librga and a bridge that converts on the CPU only.
#
# check: prints "ok" when the installed files still match the stamp of the last build,
#        "rebuild" otherwise. The stamp is the sha256 of the commits, the bridge and script
#        sources and the checksums of the installed files, so only real changes (new commit,
#        changed source, missing or replaced file) trigger a rebuild.
# build: clones or updates $SRC/mpp to COMMIT, builds and installs it, installs librga at
#        RGA_COMMIT when given, builds the bridge and installs the binary.
set -eu

PREFIX=${PREFIX:?}
SRC=${SRC:?}
COMMIT=${COMMIT:?}
REPO=${REPO:-https://github.com/rockchip-linux/mpp}
RGA_COMMIT=${RGA_COMMIT:-}
RGA_REPO=${RGA_REPO:-https://github.com/airockchip/librga}
RGA_LIB_SHA256=${RGA_LIB_SHA256:-sha256:}
JOBS=${JOBS:-2}
BIN=${BIN:-/usr/local/bin/mpp-bridge}

SCRIPT=$(cd "$(dirname "$0")" && pwd)/$(basename "$0")
MPP_DIR="$SRC/mpp"
RGA_DIR="$SRC/librga"
BRIDGE_DIR="$SRC/mpp-bridge"
STAMP="$SRC/.mpp-built"
RGA_LIB="$PREFIX/lib/librga.so"
LIBS="$PREFIX/lib/librockchip_mpp.so.0 $PREFIX/lib/librockchip_vpu.so.0"
if [ -n "$RGA_COMMIT" ]; then
	LIBS="$LIBS $RGA_LIB"
fi

fingerprint() {
	echo "mpp $COMMIT"
	echo "rga $RGA_COMMIT"
	cat "$SCRIPT" "$BRIDGE_DIR/Makefile" "$BRIDGE_DIR"/src/*
	for f in $LIBS "$BIN"; do
		sha256sum "$f" 2>/dev/null || echo "missing $f"
	done
}

checkout() {
	if [ ! -d "$1/.git" ]; then
		rm -rf "$1"
		git init -q "$1"
		git -C "$1" remote add origin "$2"
	fi
	git -C "$1" fetch -q --depth 1 origin "$3"
	git -C "$1" checkout -q --detach FETCH_HEAD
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
	checkout "$MPP_DIR" "$REPO" "$COMMIT"
	cmake -S "$MPP_DIR" -B "$MPP_DIR/build" -DCMAKE_BUILD_TYPE=Release -DBUILD_TEST=OFF -DBUILD_SHARED=ON -DCMAKE_INSTALL_PREFIX="$PREFIX"
	cmake --build "$MPP_DIR/build" -j "$JOBS"
	cmake --install "$MPP_DIR/build"
	if [ -n "$RGA_COMMIT" ]; then
		checkout "$RGA_DIR" "$RGA_REPO" "$RGA_COMMIT"
		if [ -n "${RGA_LIB_SHA256#sha256:}" ]; then
			echo "${RGA_LIB_SHA256#sha256:}  $RGA_DIR/libs/Linux/gcc-aarch64/librga.so" | sha256sum -c - > /dev/null
		fi
		install -m 0755 "$RGA_DIR/libs/Linux/gcc-aarch64/librga.so" "$RGA_LIB"
		mkdir -p "$PREFIX/include/rga"
		install -m 0644 "$RGA_DIR"/include/*.h "$PREFIX/include/rga/"
	else
		rm -f "$RGA_LIB"
		rm -rf "$PREFIX/include/rga"
	fi
	make -C "$BRIDGE_DIR" clean >/dev/null 2>&1 || true
	if [ -n "$RGA_COMMIT" ]; then
		make -C "$BRIDGE_DIR" MPP_PREFIX="$PREFIX" HAVE_RGA=1 -j "$JOBS"
	else
		make -C "$BRIDGE_DIR" MPP_PREFIX="$PREFIX" -j "$JOBS"
	fi
	install -m 0755 "$BRIDGE_DIR/mpp-bridge" "$BIN"
	fingerprint | sha256sum | awk '{print $1}' > "$STAMP"
	;;
*)
	echo "usage: $0 check|build" >&2
	exit 2
	;;
esac
