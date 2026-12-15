#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Only a prior authenticated catalog or a protected publisher's attested
# receipt supplies the allowed ISO hashes. Release names alone grant no trust.
set -euo pipefail
export LC_ALL=C
work=${1:?private working directory}
repo=zengyiqian2014-boop/mnOS
[[ $GH_REPO == "$repo" && $GITHUB_SHA =~ ^[0-9a-f]{40}$ ]]
gh release download updates-stable --pattern catalog.json.asc --pattern catalog.json --dir "$work"
if gpgv --keyring "$PWD/live/keys/mnos-archive.gpg" --output - < "$work/catalog.json.asc" > "$work/previous.json"; then
    cmp "$work/previous.json" "$work/catalog.json"
else
    # Explicitly approved, one-time baseline during public key rotation.
    baseline=$(jq -er '.previous_catalog_sha256 | strings' .github/runtime-release-request.json)
    [[ $baseline =~ ^[0-9a-f]{64}$ ]]
    (cd "$work" && printf '%s  catalog.json\n' "$baseline" | sha256sum --check --strict --status)
    cp "$work/catalog.json" "$work/previous.json"
fi
jq -ce '[.resources[] | select(.name|endswith(".iso")) | {version,name,bytes,sha256}]' \
    "$work/previous.json" > "$work/known.jsonl"
jq -r '.[] | select(.draft == false and any(.assets[]; .name=="mnos-media.json")) |
    .tag_name | select(test("^v[0-9]+[.][0-9]+-(native|full|lite)-preview[.][0-9]+$"))' \
    "$work/releases.json" > "$work/tags"
while IFS= read -r tag; do
    [[ $tag =~ ^v[0-9]+[.][0-9]+-(native|full|lite)-preview[.][0-9]+$ ]]
    case $tag in
        *-native-*) producer=publish-native-guest.yml ;;
        *) producer=publish-flavor.yml ;;
    esac
    claim="$work/claims/$tag"
    mkdir -p "$claim"
    gh release download "$tag" --pattern mnos-media.json --dir "$claim"
    f="$claim/mnos-media.json"
    [[ -f $f && ! -L $f && $(stat -c %s "$f") -le 65536 ]]
    sha=$(jq -er '.source | strings' "$f")
    [[ $sha =~ ^[0-9a-f]{40}$ ]]
    gh attestation verify "$f" --repo "$repo" --signer-workflow "$repo/.github/workflows/$producer" \
        --source-ref refs/heads/main --source-digest "$sha" --signer-digest "$sha" \
        --deny-self-hosted-runners
    gh api "repos/$repo/compare/$sha...$GITHUB_SHA" --jq .status | grep -Ex 'ahead|identical' >/dev/null
    jq -ce --arg tag "$tag" 'select(.release==$tag and (.media|length)>0 and
        all(.media[]; .version==$tag and (.sha256|test("^[0-9a-f]{64}$")) and
            (.name|test("^[a-zA-Z0-9._+-]+[.]iso$")) and (.bytes|numbers)>0)) |
        [.media[] | {version,name,bytes,sha256}]' "$f" >> "$work/known.jsonl"
done < "$work/tags"
jq -se 'add | unique_by(.version,.name,.bytes,.sha256) |
    if length == (unique_by(.version,.name)|length) then . else error("Published ISO digest conflict") end' \
    "$work/known.jsonl" > "$work/known.json"
