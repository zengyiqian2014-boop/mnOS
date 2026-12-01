#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# GitHub release assets must be below 2 GiB. Preserve every source byte and
# the original hash when a corresponding-source archive needs multiple parts.
set -euo pipefail
export LC_ALL=C
cd -- "${1:?Usage: split-release-sources.sh RELEASE_DIRECTORY [CHUNK_BYTES]}"
limit=${2:-1992294400}
[[ "$limit" =~ ^[1-9][0-9]*$ ]] && ((limit < 2147483648)) || { echo 'Invalid source chunk size' >&2;exit 2; }
shopt -s nullglob
archives=(*.tar)
test "${#archives[@]}" -gt 0
for archive in "${archives[@]}"; do
    parts=("$archive".part-*)
    test "${#parts[@]}" = 0 || { echo "Source parts already exist: $archive" >&2;exit 1; }
done
sha256sum -- "${archives[@]}" > SOURCE-ARCHIVES.sha256
cat > SOURCE-ARCHIVES.md <<'EOF'
# Corresponding source archives

The full original archives are recorded in `SOURCE-ARCHIVES.sha256`.
`SHA256SUMS` records each downloadable file, including individual parts.
Archives above GitHub's per-file size limit are split without compression or
omitted content. Download every numbered part to the same directory, verify
`sha256sum -c SHA256SUMS`, then join each split archive in numeric order:

```sh
cat debian-corresponding-sources.tar.part-* > debian-corresponding-sources.tar
sha256sum -c SOURCE-ARCHIVES.sha256
mkdir debian-sources
tar -xf debian-corresponding-sources.tar -C debian-sources
(cd debian-sources && sha256sum -c SHA256SUMS)
```

The extracted directory's own manifest covers the Debian source packages.
If a different archive is
split, substitute its filename in the `cat` command. Unsplit `.tar` files are
ready to extract. The installer ISOs do not require these source archives.
EOF
for archive in "${archives[@]}"; do
    if (($(stat -c %s -- "$archive") > limit)); then
        expected=$(sha256sum -- "$archive");expected=${expected%% *}
        split --bytes="$limit" --numeric-suffixes=0 --suffix-length=4 -- "$archive" "$archive.part-"
        actual=$(cat -- "$archive".part-* | sha256sum);actual=${actual%% *}
        test "$expected" = "$actual"
        rm -- "$archive"
    fi
done
