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
# Runs: a run for a tag that still exists is kept, and so is one that is
# still going. Of the rest the newest KEEP_RUNS are kept, and those are
# deleted once they pass KEEP_DAYS; everything past KEEP_RUNS goes
# whatever its age, as does anything cancelled or skipped over a day old.
# A run for a ref that has gone — a deleted tag or a merged branch — is
# deleted outright, so stale runs cannot spend the KEEP_RUNS budget.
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
refs=" $(gh api "repos/$R/branches" --paginate --jq '.[].name' | tr '\n' ' ') "
gh run list -R "$R" -L 500 \
	--json databaseId,headBranch,status,conclusion,createdAt \
	--jq 'sort_by(.createdAt) | reverse | .[] |
		[ .databaseId, .headBranch, .status, (.conclusion // ""),
		  ((now - (.createdAt | fromdateiso8601)) / 86400 | floor) ]
		| @tsv' |
{
kept=0
while IFS="$(printf '\t')" read -r id branch status conclusion age; do
	label="run $id ($branch, ${conclusion:-$status}, ${age}d)"
	# A release run is kept for as long as its tag is there.
	case "$tags" in *" $branch "*) echo "keep $label (release)"; continue ;; esac
	[ "$status" = completed ] || continue
	# Nothing points at this run's ref any more: a tag that has been
	# deleted, or a branch that has been merged away.
	case "$refs" in
	*" $branch "*) ;;
	*) act "$label, ref gone" gh run delete -R "$R" "$id"; continue ;;
	esac
	if [ "$age" -ge 1 ] &&
	   { [ "$conclusion" = cancelled ] || [ "$conclusion" = skipped ]; }; then
		act "$label" gh run delete -R "$R" "$id"
	elif [ "$kept" -lt "$KEEP_RUNS" ] && [ "$age" -lt "$KEEP_DAYS" ]; then
		# The budget counts only the runs that could have been deleted,
		# so a row of release runs cannot use it up.
		kept=$((kept + 1))
		echo "keep $label"
	else
		act "$label" gh run delete -R "$R" "$id"
	fi
done
}
