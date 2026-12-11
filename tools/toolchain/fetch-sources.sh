#!/bin/sh
# Copyright (C) 2026 MW0MWZ
# SPDX-License-Identifier: GPL-2.0-only
# Fetch the pinned AVR32 tool chain sources into $1 (default ./work/src).
# binutils, GCC and newlib come from the embecosm AVR32 repositories at fixed
# commits; GMP and MPFR are unpacked inside the GCC tree so that GCC builds
# them itself and the host's own (too new) libraries are never used.
set -eu
DEST=${1:-$(dirname "$0")/work/src}
mkdir -p "$DEST"

fetch_git() { # dir repo commit
	[ -d "$DEST/$1/.git" ] && return 0
	git init -q "$DEST/$1"
	git -C "$DEST/$1" fetch -q --depth 1 "https://github.com/embecosm/$2.git" "$3"
	git -C "$DEST/$1" checkout -q FETCH_HEAD
}

fetch_tar() { # name sha256 -> unpacked as $DEST/gcc/<short name>
	short=${1%%-*}
	[ -d "$DEST/gcc/$short" ] && return 0
	file="$DEST/$1.tar.bz2"
	[ -f "$file" ] || curl -fsSL -o "$file" "https://gcc.gnu.org/pub/gcc/infrastructure/$1.tar.bz2"
	echo "$2  $file" | sha256sum -c --quiet -
	tar -xjf "$file" -C "$DEST/gcc"
	mv "$DEST/gcc/$1" "$DEST/gcc/$short"
}

fetch_git binutils avr32-binutils-gdb 3355ce24480637c062a0cf162d077a22e6125470
fetch_git gcc      avr32-gcc          8fb5e440753fc3ad9e0a19eb88d714b1ed6923b3
fetch_git newlib   avr32-newlib       419736f748bb3655dcfb251aec95fe2fbbe522cd
fetch_tar gmp-4.3.2  936162c0312886c21581002b79932829aa048cfaf9937c6265aeaa14f1cd1775
fetch_tar mpfr-2.4.2 c7e75a08a8d49d2082e4caee1591a05d11b9d5627514e678f02d66a124bcf2ba
echo "sources ready in $DEST"
