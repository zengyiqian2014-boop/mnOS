#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Split already-tested media for short-lived Actions downloads. Never sign,
# upload to Releases, or change an ISO. Keep the full evidence archive intact.
set -euo pipefail
[[ $# -eq 3 ]] || exit 2
kind=$1
arch=$2
source_dir=$3
[[ $arch == amd64 || $arch == arm64 ]] || exit 2
case $kind in
    full) image="mnOS-native-standalone-$arch.iso" ;;
    lite) image="mnOS-native-lite-$arch.iso" ;;
    apps) image="mnOS-native-linux-apps-preview-$arch.iso" ;;
    *) exit 2 ;;
esac
[[ $GITHUB_SHA =~ ^[a-f0-9]{40}$ && $GITHUB_RUN_ID =~ ^[1-9][0-9]*$ ]]
[[ $(cat "$source_dir/SOURCE_COMMIT.txt") == "$GITHUB_SHA" ]]
out="ci-images/$kind-$arch"
mkdir -p ci-images
mkdir "$out"
# Check the original manifest entry rather than blessing a copied file.
(
    cd "$source_dir"
    awk -v f="$image" '$2 == f {print; n++} END {exit n != 1}' SHA256SUMS |
        sha256sum --check --strict -
    test -s "$image"
)
cp "$source_dir/$image" "$source_dir/SOURCE_COMMIT.txt" "$out/"
cp LICENSE native/RELEASE.md "$out/"
if [[ $kind == apps ]]; then
    cp "$source_dir"/{DEBIAN-PACKAGES.tsv,GUEST_BUILD.md,mnos-native-source.tar.gz} "$out/"
    printf 'Corresponding sources: native-linux-guest-release\n' > "$out/BUILD.txt"
else
    cp "$source_dir/native-source.tar.gz" "$out/"
    printf 'Standalone native desktop (%s). Linux guest not included.\n' "$kind" > "$out/BUILD.txt"
fi
printf 'CI preview only. Validation and sources: https://github.com/%s/actions/runs/%s\n' \
    "$GITHUB_REPOSITORY" "$GITHUB_RUN_ID" >> "$out/BUILD.txt"
(cd "$out" && sha256sum -- * > SHA256SUMS && sha256sum --check --strict SHA256SUMS)
