#!/bin/sh
# Copyright (C) 2026 MW0MWZ
# SPDX-License-Identifier: GPL-2.0-only
# Tidy GitHub Actions: stale caches and old workflow runs.
#
#   GITHUB_REPOSITORY=owner/repo [DRY_RUN=1] .github/scripts/cleanup.sh
#
# Caches: on the default branch, only the newest of each kind (the first
# part of the key: avr32-..., docker.io-...) is kept. Caches on any other
# ref (tags, pull requests) are deleted: no later run can restore them.
# Runs: kept if among the newest KEEP_RUNS, still running, or a release
# (tag) run; otherwise deleted when older than KEEP_DAYS, or when
# cancelled or skipped and over a day old.
# Needs gh, authenticated with actions: write.
set -eu
R=${GITHUB_REPOSITORY:?set GITHUB_REPOSITORY=owner/repo}
KEEP_DAYS=${KEEP_DAYS:-30}
KEEP_RUNS=${KEEP_RUNS:-20}
MAIN=$(gh api "repos/$R" --jq .default_branch)

act() { # what, command...
	what=$1; shift
	if [ "${DRY_RUN:-0}" = 1 ]; then
		echo "would delete $what"
	else
		echo "delete $what"
		"$@" >/dev/null
	fi
}

echo "== caches"
gh cache list -R "$R" -L 100 --json id,key,ref,createdAt \
	--jq 'sort_by(.createdAt) | reverse | .[] | [.id, .ref, .key] | @tsv' |
{
seen=" "
while IFS="$(printf '\t')" read -r id ref key; do
	kind=${key%%-*}
	if [ "$ref" != "refs/heads/$MAIN" ]; then
		act "cache $key ($ref)" gh cache delete -R "$R" "$id"
	else
		case "$seen" in
		*" $kind "*) act "cache $key (older $kind)" gh cache delete -R "$R" "$id" ;;
		*) seen="$seen$kind "; echo "keep cache $key" ;;
		esac
	fi
done
}

echo "== runs"
tags=" $(gh api "repos/$R/tags" --paginate --jq '.[].name' | tr '\n' ' ') "
gh run list -R "$R" -L 500 \
	--json databaseId,headBranch,status,conclusion,createdAt \
	--jq "sort_by(.createdAt) | reverse | to_entries[] | .value as \$r |
		[ \$r.databaseId, \$r.headBranch, \$r.status, (\$r.conclusion // \"\"),
		  .key, ((now - (\$r.createdAt | fromdateiso8601)) / 86400 | floor) ]
		| @tsv" |
while IFS="$(printf '\t')" read -r id branch status conclusion rank age; do
	label="run $id ($branch, ${conclusion:-$status}, ${age}d)"
	case "$tags" in *" $branch "*) continue ;; esac
	[ "$status" = completed ] || continue
	[ "$rank" -lt "$KEEP_RUNS" ] && [ "$conclusion" != cancelled ] &&
		[ "$conclusion" != skipped ] && continue
	if [ "$age" -ge "$KEEP_DAYS" ]; then
		act "$label" gh run delete -R "$R" "$id"
	elif [ "$age" -ge 1 ] &&
	     { [ "$conclusion" = cancelled ] || [ "$conclusion" = skipped ]; }; then
		act "$label" gh run delete -R "$R" "$id"
	fi
done
