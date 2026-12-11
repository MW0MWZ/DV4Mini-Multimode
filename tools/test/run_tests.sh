#!/bin/sh
# Copyright (C) 2026 MW0MWZ
# SPDX-License-Identifier: GPL-2.0-only
# Run dv4flash against the simulated stick.
# usage: run_tests.sh STOCK_FW2 WORKDIR dv4flash-command...
#   paths must be absolute: the tests run inside WORKDIR
#   e.g. run_tests.sh firmware.fw2 /tmp/t $PWD/tools/build/dv4flash-linux-x86_64
HERE="$(cd "$(dirname "$0")" && pwd)"
IMG="$(realpath "$1")"; W="$2"; shift 2
mkdir -p "$W"; cd "$W" || exit 1
fail=0
run() { # name phases expect-exit args...
	n=$1; ph=$2; want=$3; shift 3
	rm -f dev "res.$n"
	python3 "$HERE/sim_stick.py" "$W/dev" "$IMG" "$ph" "res.$n" & sp=$!
	i=0
	while [ ! -e dev ]; do        # the simulator is up within 10 s or never
		i=$((i + 1))
		[ $i -gt 100 ] && { echo "FAIL $n: simulator did not start"; kill $sp 2>/dev/null; fail=1; return; }
		sleep 0.1
	done
	timeout 120 "$@" > "out.$n" 2>&1; rc=$?
	kill $sp 2>/dev/null; wait $sp 2>/dev/null
	if [ $rc -ne "$want" ] || grep -q FAIL "res.$n"; then
		echo "FAIL $n (exit $rc)"; tr '\r' '\n' < "out.$n" | grep -v '^page'; cat "res.$n"; fail=1
	else
		echo "ok   $n: $(grep -E 'contents match|stick:' "res.$n" "out.$n" | tail -1 | cut -d: -f2-)"
	fi
}
run flash-from-stock    stock,boot,stockidle 0 "$@" -d "$W/dev" -y flash "$IMG"
run flash-from-boot     boot,stockidle       0 "$@" -d "$W/dev" -y flash "$IMG"
run flash-quiet-boot    bootq,stockidle      0 "$@" -d "$W/dev" -y flash "$IMG"
run identify            stockidle            0 "$@" -d "$W/dev" identify
rm -f rec.txt
run backup              stockidle            0 "$@" -d "$W/dev" backup rec.txt
head -c 49143 /dev/zero > big.bin; : > empty.bin
for f in big.bin:refused empty.bin:empty; do
	out=$("$@" -d /dev/null -y flash "${f%%:*}" 2>&1); rc=$?
	if [ $rc -eq 1 ] && echo "$out" | grep -q "${f#*:}"; then echo "ok   refused ${f%%:*}"
	else echo "FAIL refuse ${f%%:*} (exit $rc): $out"; fail=1; fi
done
exit $fail
