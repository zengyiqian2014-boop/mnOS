#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
root=$(cd -- "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/release" "$work/source" "$work/extracted"
printf 'complete corresponding source\n' > "$work/source/code.c"
tar -C "$work/source" -cf "$work/release/debian-corresponding-sources.tar" .
printf small > "$work/release/other.tar"
bash "$root/guest/split-release-sources.sh" "$work/release" 1024
test ! -e "$work/release/debian-corresponding-sources.tar"
test -e "$work/release/other.tar"
cat "$work/release/debian-corresponding-sources.tar".part-* > "$work/release/debian-corresponding-sources.tar"
(cd "$work/release" && sha256sum -c SOURCE-ARCHIVES.sha256)
tar -C "$work/extracted" -xf "$work/release/debian-corresponding-sources.tar"
cmp "$work/source/code.c" "$work/extracted/code.c"
# Existing parts must never be overwritten by a retry with different inputs.
if bash "$root/guest/split-release-sources.sh" "$work/release" 1024;then exit 1;fi
if bash "$root/guest/split-release-sources.sh" "$work/release" 0;then exit 1;fi
printf 'PASS corresponding source parts: full archive hash, extraction, small archives and overwrite rejection\n'
