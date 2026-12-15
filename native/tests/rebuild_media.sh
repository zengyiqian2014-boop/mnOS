#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Require the complete standalone ISO to survive a clean out-of-tree rebuild.
# The matching .iso files produced earlier in desktop_ci.sh remain untouched.
set -euo pipefail
cd -- "$(dirname "$0")/.."
work=$(mktemp -d /tmp/mnos-rebuild.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
rsync -a --exclude='/build/' --exclude='/.git/' ./ "$work/src/"
for epoch in -1 315532799 4354819200 invalid; do
    if SOURCE_DATE_EPOCH=$epoch sh "$work/src/installer/build.sh" > "$work/error.log" 2>&1; then
        echo "unexpected acceptance of media time $epoch" >&2
        exit 1
    fi
    grep -q SOURCE_DATE_EPOCH "$work/error.log"
done
if ! TZ=Asia/Shanghai ARCHES='amd64 arm64' FLAVOR=full GUEST=0 \
    sh "$work/src/installer/build.sh" >"$work/rebuild.log" 2>&1; then
    tail -60 "$work/rebuild.log" >&2
    exit 1
fi
for arch in amd64 arm64; do
    media="build/desktop/mnOS-0.4-desktop-installer-$arch.iso"
    cmp "$media" "$work/src/$media"
    sha256sum "$media"
    echo "NATIVE REBUILD PASS $arch identical standalone media in a fresh source directory"
done
