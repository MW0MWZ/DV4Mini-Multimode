#!/bin/sh
# Copyright (C) 2026 MW0MWZ
# SPDX-License-Identifier: GPL-2.0-only
# Build the AVR32 GNU tool chain (binutils 2.23.1, GCC 4.4.7, newlib 1.16)
# natively from source.
#
#   tools/toolchain/build-toolchain.sh [PREFIX]    default PREFIX: /opt/avr32
#
# Needs a host C/C++ compiler, make, bison, flex, m4, git and curl, plus
# about 3 GB of free space. Sources and build trees go in tools/toolchain/work.
# Then put PREFIX/bin on your PATH (or set AVR32_PREFIX) for firmware/build.sh.
#
# STATIC=1 links the tool chain statically (needs the host's static C
# library). The assembler's output depends on the C library it runs against,
# so a dynamic tool chain can give slightly different, equally valid images
# on different systems; the release images come from a static one built on
# Debian 9.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
PREFIX=${1:-/opt/avr32}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
WORK=${WORK:-$HERE/work}
SRC=$WORK/src
B=$WORK/build
TARGET=avr32
export PATH="$PREFIX/bin:$PATH"

# Old sources on a current host: compile as gnu89 (GCC 14 otherwise rejects
# the old-style C in the configure tests of GMP and others), keep gnu89
# inline semantics and common symbols, don't stop on warnings, and skip the
# documentation (current texinfo rejects the old .texi files).
export CC="${CC:-cc} -std=gnu89"
export CC_FOR_BUILD="$CC"
HOSTFLAGS="-O2 -g0 -fgnu89-inline -fcommon -Wno-error"
HOSTCXXFLAGS="-O2 -g0 -fcommon -Wno-error -std=gnu++98"
MK="MAKEINFO=true"
HOSTLD=""
BULD=""
if [ "${STATIC:-0}" = 1 ]; then
	HOSTLD="-static"
	BULD="--static"    # binutils links through libtool, which drops -static
fi

log() { echo "== $(date +%T) $*"; }
run() { # logfile command...
	l=$1; shift
	if ! "$@" > "$l" 2>&1; then
		echo "FAILED: $*  (last lines of $l:)" >&2
		tail -n 30 "$l" >&2
		exit 1
	fi
}

mkdir -p "$PREFIX" 2>/dev/null || true
[ -w "$PREFIX" ] || { echo "$PREFIX is not writable: create it (sudo mkdir -p $PREFIX && sudo chown \$USER $PREFIX) or pass another PREFIX" >&2; exit 1; }

"$HERE/fetch-sources.sh" "$SRC"
# Fresh build trees (only our own sub-directories of $B are touched).
for d in binutils gcc1 newlib gcc2; do
	rm -rf "${B:?}/$d"
	mkdir -p "$B/$d"
done

log binutils
cd "$B/binutils"
run configure.log "$SRC/binutils/configure" --target=$TARGET --prefix="$PREFIX" \
	--disable-nls --disable-werror --disable-gdb --disable-sim --disable-gold \
	CFLAGS="$HOSTFLAGS" LDFLAGS="$BULD" $MK
run make.log make -j"$JOBS" $MK all-binutils all-gas all-ld
run install.log make $MK install-binutils install-gas install-ld

log "gcc stage 1 (C only, no libc)"
cd "$B/gcc1"
run configure.log "$SRC/gcc/configure" --target=$TARGET --prefix="$PREFIX" \
	--disable-nls --enable-languages=c --without-headers --with-newlib \
	--disable-libssp --disable-shared --disable-threads --disable-libmudflap \
	--disable-libgomp CFLAGS="$HOSTFLAGS" CXXFLAGS="$HOSTCXXFLAGS" LDFLAGS="$HOSTLD" $MK
run make.log make -j"$JOBS" $MK all-gcc all-target-libgcc
run install.log make $MK install-gcc install-target-libgcc

log newlib
cd "$B/newlib"
run configure.log "$SRC/newlib/configure" --target=$TARGET --prefix="$PREFIX" \
	--disable-nls --disable-newlib-supplied-syscalls --enable-newlib-reent-small \
	--disable-newlib-io-float CFLAGS="$HOSTFLAGS" \
	CFLAGS_FOR_TARGET="-Os -ffunction-sections -fdata-sections" $MK
run make.log make -j"$JOBS" $MK
run install.log make $MK install

log "gcc stage 2 (C, C++)"
cd "$B/gcc2"
run configure.log "$SRC/gcc/configure" --target=$TARGET --prefix="$PREFIX" \
	--disable-nls --enable-languages=c,c++ --with-newlib --disable-libssp \
	--disable-shared --disable-threads --disable-libmudflap --disable-libgomp \
	--disable-libstdcxx-pch CFLAGS="$HOSTFLAGS" CXXFLAGS="$HOSTCXXFLAGS" LDFLAGS="$HOSTLD" $MK
run make.log make -j"$JOBS" $MK
run install.log make $MK install

log done
"$PREFIX/bin/avr32-gcc" --version | head -1
echo "add $PREFIX/bin to PATH, or export AVR32_PREFIX=$PREFIX"
