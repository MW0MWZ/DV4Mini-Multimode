#!/bin/sh
# Copyright (C) 2026 MW0MWZ
# SPDX-License-Identifier: GPL-2.0-only
# Build dv4flash (and, on Linux, the dev tool mmdvmprobe) as static binaries.
#
#   tools/build.sh                                for this machine
#   CC=x86_64-w64-mingw32-gcc tools/build.sh      Windows, cross-compiled
#   CC=<any cross gcc> tools/build.sh             another target
#
# Output: tools/build/dv4flash-<os>-<arch>[.exe], named from the compiler's
# target. Built on a musl system (Alpine), the binaries are fully static and
# run on any Linux distribution, glibc or musl. Release binaries are built
# that way in CI (.github/workflows/release.yml).
#
# VERSION sets the version dv4flash reports (default: git describe).
set -eu
cd "$(dirname "$0")"
CC=${CC:-cc}
VERSION=${VERSION:-$(git describe --tags --always --dirty 2>/dev/null || echo dev)}

triple=$($CC -dumpmachine)
case $triple in
	*mingw*)   os=windows ;;
	*linux*)   os=linux ;;
	*)         echo "unsupported target: $triple" >&2; exit 1 ;;
esac
case $triple in
	x86_64*)   arch=x86_64 ;;
	aarch64*)  arch=aarch64 ;;
	arm*hf)    arch=armhf ;;
	i?86*)     arch=x86 ;;
	*)         echo "unsupported target: $triple" >&2; exit 1 ;;
esac

F="-std=c99 -O2 -Wall -Wextra -Werror -static -DTOOL_VERSION=\"$VERSION\""
mkdir -p build
if [ $os = windows ]; then
	out=build/dv4flash-windows-$arch.exe
	$CC $F -o "$out" dv4flash/dv4flash.c dv4flash/os_win32.c -lsetupapi -ladvapi32
	${CC%gcc}strip "$out" 2>/dev/null || strip "$out"
	ls -l "$out"
else
	out=build/dv4flash-linux-$arch
	$CC $F -o "$out" dv4flash/dv4flash.c dv4flash/os_posix.c
	$CC $F -o build/mmdvmprobe-linux-$arch dev/mmdvmprobe.c
	strip "$out" build/mmdvmprobe-linux-$arch 2>/dev/null || true
	ls -l "$out" build/mmdvmprobe-linux-$arch
fi
