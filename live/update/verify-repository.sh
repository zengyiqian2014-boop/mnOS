#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# No upload can occur before independent verification with the client keyring.
set -euo pipefail
export LC_ALL=C
keyring=$PWD/live/keys/mnos-archive.gpg
repo=${1:?prepared directory}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
gpgv --keyring "$keyring" "$repo/Release.gpg" "$repo/Release"
gpgv --keyring "$keyring" --output - "$repo/InRelease" > "$tmp/signed"
cmp "$repo/Release" "$tmp/signed"
bash live/update/archive-index.sh "$repo" "$keyring" > "$tmp/index.json"
bash live/update/verify-debs.sh "$tmp/index.json" "$repo"
bash live/update/verify-runtime-keys.sh "$repo"
version=$(cat live/VERSION)
[[ "$(bash live/update/catalog-version.sh "$tmp/index.json" auto)" == "$version" ]]
jq -e --arg version "$version" '[.[] | select(.version == $version)] | length == 6' "$tmp/index.json" >/dev/null
[[ $(cat "$repo/SOURCE_COMMIT.txt") == "$GITHUB_SHA" && $(git rev-parse HEAD) == "$GITHUB_SHA" ]]
(
    cd "$repo"
    gzip -dc Packages.gz | cmp - Packages
    awk '/^SHA256:$/ {sha=1;next} /^[A-Za-z]/ {sha=0} sha && $3=="Packages.gz" {print $1"  Packages.gz"}' Release |
        sha256sum -c --status --strict
    sha256sum ./*.deb | cmp - SHA256SUMS
)
