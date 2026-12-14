#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Container-owned build trees are read-only to the Actions runner. Rename
# the early Linux boot log in the tar stream, never in the build directory.
set -euo pipefail
if [[ $# != 3 || ( $1 != amd64 && $1 != arm64 ) ]]; then
    echo 'Usage: pack-native-guest-evidence.sh amd64|arm64 BUILD_DIR ARCHIVE.tar.gz' >&2
    exit 2
fi
arch=$1
build=$2
archive=$3
[[ ! -e $archive && ! -L $archive ]]
driver="$build/desktop/guest-validation-$arch.log"
sh "$(dirname "$0")/verify-native-guest-evidence.sh" "$arch" "$driver"
# Older runs have a single capture. Require both for newly built archives.
[[ $(grep -Fxc "FIREFOX CANVAS PASS $arch: two consecutive complete frames" "$driver") == 1 ]] || {
    echo 'Missing or duplicate browser frame result' >&2
    exit 1
}
for frame in "$build/desktop/$arch-linux-guest-firefox"{-first,}.ppm; do
    [[ -f $frame && -s $frame && ! -L $frame ]] || {
        printf 'Missing Firefox capture: %s\n' "$frame" >&2
        exit 1
    }
done
boot="$build/guest-boot.log"
[[ -f $boot && ! -L $boot ]]
[[ $(grep -c '^GUEST BOOT PASS ' "$boot") == 1 ]] || {
    echo 'Missing or duplicate Linux initramfs boot result' >&2
    exit 1
}
(
    cd "$build/desktop"
    evidence=( *.log "$arch"-linux-guest*.ppm "$arch"-support.ppm "$arch"-workspace*.ppm )
    if [[ $arch == amd64 ]]; then evidence+=( linux-lifecycle-final.ppm ); fi
    for name in "${evidence[@]}"; do
        [[ $name != -* && $name != guest-boot*.log && -f $name && ! -L $name ]] || {
            printf 'Invalid or missing desktop evidence: %s\n' "$name" >&2
            exit 1
        }
    done
    tar -czf - --transform="s|^guest-boot[.]log$|guest-boot-$arch.log|" \
        "${evidence[@]}" -C .. guest-boot.log
) > "$archive"
