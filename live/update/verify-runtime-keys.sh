#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Run after provenance/digest checks. Do not install packages or run scripts.
set -euo pipefail
export LC_ALL=C
keyring=live/keys/mnos-archive.gpg
[[ -s $keyring && -f $keyring && ! -L $keyring ]]
for deb in "${1:?verified package directory}"/mnos-runtime_*.deb; do
    [[ -s $deb && -f $deb && ! -L $deb ]]
    if ! dpkg-deb --fsys-tarfile "$deb" |
            tar -xOf - ./usr/share/keyrings/mnos-archive.gpg | cmp -s - "$keyring"; then
        echo "Missing or different archive key in ${deb##*/}. Refusing to authorize this rollback." >&2
        exit 1
    fi
done
