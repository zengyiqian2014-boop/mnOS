#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Generate unsigned metadata on the runner which has no signing key.
set -euo pipefail
export LC_ALL=C
repo=zengyiqian2014-boop/mnOS
[[ $GITHUB_REPOSITORY == "$repo" && $GITHUB_REF == refs/heads/main &&
    $GITHUB_EVENT_NAME == push && $GITHUB_SHA == "$(git rev-parse HEAD)" ]]
export GH_REPO=$repo
version=$(cat live/VERSION)
[[ $version =~ ^[0-9][a-zA-Z0-9.+~-]*$ ]]
[[ $(jq -er '.version' .github/runtime-release-request.json) == "$version" ]]
mkdir resources
for arch in amd64 arm64; do
    for pkg in mnos-runtime mnos-auth mnos-full; do
        file="incoming/packages-$arch/${pkg}_${version}_$arch.deb"
        [[ -s $file && -f $file && ! -L $file ]]
        gh attestation verify "$file" --repo "$repo" \
          --signer-workflow "$repo/.github/workflows/resources.yml" \
          --source-ref refs/heads/main --source-digest "$GITHUB_SHA" \
          --signer-digest "$GITHUB_SHA" --deny-self-hosted-runners
        [[ $(dpkg-deb -f "$file" Package) == "$pkg" &&
           $(dpkg-deb -f "$file" Architecture) == "$arch" &&
           $(dpkg-deb -f "$file" Version) == "$version" ]]
        # GitHub normalizes the tilde in release asset names.
        cp "$file" "resources/${pkg}_${version//\~/.}_$arch.deb"
    done
done
[[ $(find incoming -type f -printf x) == xxxxxx ]]
prior=$(mktemp -d)
trap 'rm -rf "$prior"' EXIT
gh release download updates-stable --pattern Packages --pattern InRelease --pattern '*.deb' --dir "$prior"
# A rotation needs an independently reviewed digest of the old package index.
# The old signing key by itself cannot authorize distribution after rotation.
bootstrap=$(jq -er '.previous_packages_sha256 // ""' .github/runtime-release-request.json)
bash live/update/archive-index.sh "$prior" live/keys/mnos-archive.gpg "$bootstrap" > "$prior/index.json"
bash live/update/verify-debs.sh "$prior/index.json" "$prior"
previous=$(bash live/update/catalog-version.sh "$prior/index.json" auto)
dpkg --compare-versions "$version" ge "$previous" || { echo 'Refusing a runtime downgrade.' >&2; exit 1; }
for file in "$prior"/*.deb; do
    if [[ -e resources/${file##*/} ]]; then
        cmp "$file" "resources/${file##*/}" || { echo 'Version conflict. Bump live/VERSION.' >&2; exit 1; }
    else
        cp "$file" resources/
    fi
done
bash live/update/repository.sh resources --prepare
printf '%s\n' "$GITHUB_SHA" > resources/SOURCE_COMMIT.txt
