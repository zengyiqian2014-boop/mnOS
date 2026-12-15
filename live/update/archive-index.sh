#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Authenticate a flat archive and emit a strictly typed package list.
set -euo pipefail
export LC_ALL=C
input=${1:?archive directory}
keyring=$(realpath "${2:?trusted public keyring}")
approved=${3:-}
[[ -s $keyring && -f $keyring ]]
cd "$input"
[[ -s Packages && -f Packages && ! -L Packages ]]
if [[ -n $approved ]]; then
    # One-time migration. The reviewed SHA-256 supersedes the retired key.
    [[ $approved =~ ^[0-9a-f]{64}$ ]]
    digest=$approved
else
    [[ -s InRelease && -f InRelease && ! -L InRelease ]]
    signed=$(mktemp)
    trap 'rm -f "$signed"' EXIT
    gpgv --keyring "$keyring" --output - InRelease > "$signed"
    digest=$(awk '/^SHA256:$/ {sha=1;next} /^[A-Za-z]/ {sha=0}
        sha && $3=="Packages" {print $1}' "$signed")
    [[ $digest =~ ^[0-9a-f]{64}$ ]]
fi
printf '%s  Packages\n' "$digest" | sha256sum --check --status --strict
awk '
  function emit() {
    if (name != "") printf "%s\t%s\t%s\t%s\t%s\t%s\n",name,version,arch,file,hash,size
    name=version=arch=file=hash=size=""
  }
  /^Package: / {name=$2} /^Version: / {version=$2} /^Architecture: / {arch=$2}
  /^Filename: / {file=$2;sub(/^\.\//,"",file)} /^SHA256: / {hash=$2} /^Size: / {size=$2}
  /^$/ {emit()} END {emit()}
' Packages | jq -enR '
    [inputs | split("\t") | {package:.[0],version:.[1],architecture:.[2],
       filename:.[3],sha256:.[4],bytes:(.[5]|tonumber)}] |
    if (length > 0 and length == (unique_by(.filename)|length) and
        all(.[]; (.package | test("^mnos-(runtime|auth|full)$")) and
            (.version | test("^[0-9][A-Za-z0-9.+~-]*$")) and
            (.architecture == "amd64" or .architecture == "arm64") and
            .filename == (.package + "_" + (.version|gsub("~";".")) + "_" + .architecture + ".deb") and
            (.sha256 | test("^[a-f0-9]{64}$")) and .bytes > 0))
    then . else error("Missing, duplicated or unexpected archive packages") end'
