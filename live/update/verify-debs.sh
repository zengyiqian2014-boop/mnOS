#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Validate every staged byte against an authenticated index, including rollback
# versions. Do not scan or re-sign an arbitrary set of release attachments.
set -euo pipefail
export LC_ALL=C
index=$(realpath "${1:?verified package list}")
cd "${2:?download directory}"
count=$(jq -er 'length | select(. > 0)' "$index")
[[ $(find . -maxdepth 1 -name '*.deb' -printf x | wc -c) == "$count" ]]
jq -er '.[] | [.filename,.bytes,.sha256] | @tsv' "$index" |
while IFS=$'\t' read -r filename bytes digest; do
    [[ $filename =~ ^mnos-(runtime|auth|full)_[0-9][a-zA-Z0-9.+-]*_(amd64|arm64)[.]deb$ ]]
    [[ -s $filename && -f $filename && ! -L $filename && $(stat -c %s "$filename") == "$bytes" ]]
    [[ $digest =~ ^[0-9a-f]{64}$ ]]
    printf '%s  %s\n' "$digest" "$filename" | sha256sum --check --strict --status
done
