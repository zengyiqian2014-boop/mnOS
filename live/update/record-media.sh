#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Run after the publisher has validated the original tested bytes.
set -euo pipefail
export LC_ALL=C
tag=${1:?tag}
cd "${2:?directory}"
[[ $tag =~ ^v[0-9]+[.][0-9]+-(native|full|lite)-preview[.][0-9]+$ ]]
[[ $GITHUB_REF == refs/heads/main && $GITHUB_SHA =~ ^[a-f0-9]{40}$ ]]
[[ ! -e mnos-media.json && ! -L mnos-media.json ]]
tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT
for iso in *.iso; do
    [[ -s $iso && -f $iso && ! -L $iso && $iso =~ ^[a-zA-Z0-9._+-]+[.]iso$ ]]
    printf '%s\t%s\t%s\n' "$iso" "$(stat -c %s "$iso")" "$(sha256sum "$iso" | cut -d ' ' -f1)" >> "$tmp"
done
jq -nR --arg version "$tag" --arg sha "$GITHUB_SHA" \
    '{source:$sha,release:$version,media:[inputs | split("\t") |
        {version:$version,name:.[0],bytes:(.[1]|tonumber),sha256:.[2]}]}' < "$tmp" > mnos-media.json
