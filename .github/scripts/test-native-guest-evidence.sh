#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
source_root=$(cd "$(dirname "$0")/../.." && pwd)
verifier="$source_root/.github/scripts/verify-native-guest-evidence.sh"
packer="$source_root/.github/scripts/pack-native-guest-evidence.sh"
work=$(mktemp -d)
trap 'chmod -R u+w "$work" && rm -rf "$work"' EXIT
mkdir "$work/combined"
reject() {
    if sh "$verifier" "$1" "$2" > "$work/result" 2>&1; then
        printf 'Unexpectedly accepted invalid evidence: %s\n' "$2" >&2
        exit 1
    fi
}
for arch in amd64 arm64; do
    cat > "$work/complete" <<EOF
LINUX APPLICATION CENTER PAINT PASS $arch
LINUX DESKTOP ID LAUNCH PASS $arch
LINUX APPLICATIONS PASS $arch: actual GUI rendered
LINUX TOOLKIT PASS $arch: actual tools executed
LINUX PACKAGE BRIDGE PASS $arch: actual package installed and opened
LINUX PACKAGE PERSISTENCE PASS $arch
NATIVE LINUX GUEST PASS $arch: actual guest rebooted
DESKTOP PASS $arch: installed system rebooted
EOF
    sh "$verifier" "$arch" "$work/complete"
    mapfile -t records < "$work/complete"
    for record in "${records[@]}"; do
        # Each required test must be present exactly once.
        awk -v record="$record" '$0 != record' "$work/complete" > "$work/missing"
        reject "$arch" "$work/missing"
        { cat "$work/complete"; printf '%s\n' "$record"; } > "$work/duplicate"
        reject "$arch" "$work/duplicate"
        { cat "$work/missing"; printf 'linux-guest# echo "%s"\n' "$record"; } > "$work/echo"
        reject "$arch" "$work/echo"
    done
    awk '!/^LINUX PACKAGE PERSISTENCE PASS /' "$work/complete" > "$work/raw-serial"
    printf 'MNOS_CPP_RESULT=42\r\nMNOS_IMPORT_PERSISTENCE_PASS\r\n' >> "$work/raw-serial"
    reject "$arch" "$work/raw-serial"
    other=arm64
    if [ "$arch" = arm64 ]; then other=amd64; fi
    reject "$other" "$work/complete"

    # Reproduce the Actions runner reading Docker outputs without write access.
    build="$work/$arch"
    log="$build/guest-boot.log"
    mkdir -p "$build/desktop"
    printf 'GUEST BOOT PASS test fixture %s\n' "$arch" > "$log"
    for shot in linux-guest-gui linux-guest-firefox-first linux-guest-firefox support workspace-files; do
        printf '%s\n' "$shot" > "$build/desktop/$arch-$shot.ppm"
    done
    if [[ $arch == amd64 ]]; then printf 'lifecycle\n' > "$build/desktop/linux-lifecycle-final.ppm"; fi
    driver="$build/desktop/guest-validation-$arch.log"
    canvas="FIREFOX CANVAS PASS $arch: two consecutive complete frames"
    for count in 0 2; do
        cp "$work/complete" "$driver"
        if [[ $count == 2 ]]; then printf '%s\n' "$canvas" "$canvas" >> "$driver"; fi
        if bash "$packer" "$arch" "$build" "$work/$arch-bad-count-$count.tar.gz" >"$work/result" 2>&1; then
            echo "Accepted $count canvas markers" >&2
            exit 1
        fi
        grep -Fxq 'Missing or duplicate browser frame result' "$work/result"
    done
    { cat "$work/complete"; printf '%s\n' "$canvas"; } > "$driver"
    for name in "$arch-linux-guest-firefox"{-first,}.ppm; do
        frame="$build/desktop/$name"
        mv "$frame" "$work/saved"
        for condition in missing empty; do
            if [[ $condition == empty ]]; then : > "$frame"; fi
            if bash "$packer" "$arch" "$build" "$work/$arch-$name-$condition.tar.gz" >"$work/result" 2>&1; then
                echo "Accepted $condition Firefox frame" >&2
                exit 1
            fi
            grep -Fxq "Missing Firefox capture: $frame" "$work/result"
        done
        mv "$work/saved" "$frame"
    done
    chmod 555 "$build" "$build/desktop"
    bash "$packer" "$arch" "$build" "$work/$arch.tar.gz"
    chmod 755 "$build" "$build/desktop"
    [[ ! -e $build/desktop/guest-boot-$arch.log ]]
    tar -xzf "$work/$arch.tar.gz" -C "$work/combined"
    for name in "$arch-linux-guest-firefox"{-first,}.ppm; do
        cmp "$build/desktop/$name" "$work/combined/$name"
    done
    cmp "$log" "$work/combined/guest-boot-$arch.log"
    sh "$verifier" "$arch" "$work/combined/guest-validation-$arch.log"
    for bad in missing duplicate; do
        if [[ $bad == missing ]]; then
            printf 'Incomplete boot\n' > "$log"
        else
            printf 'GUEST BOOT PASS duplicate\n%.0s' 1 2 > "$log"
        fi
        if bash "$packer" "$arch" "$build" "$work/$bad.tar.gz" > "$work/result" 2>&1; then
            echo "Accepted $bad Linux boot result" >&2
            exit 1
        fi
    done
done
for arch in amd64 arm64; do
    grep -Fxq "GUEST BOOT PASS test fixture $arch" "$work/combined/guest-boot-$arch.log"
done
printf 'PASS: read-only builds packaged with separate verified AMD64 and ARM64 boot logs.\n'
printf 'PASS: both browser captures and one stable canvas result required per architecture.\n'
reject unknown "$work/complete"

# Optional replay of the original failing AMD64 artifact. Never modify its
# evidence: the old driver lacked a summary record even though serial output
# proves the guest check succeeded. Only a disposable fixture gets the record
# that the corrected driver now emits after both checks.
if [ "$#" = 1 ]; then
    driver="$1/guest-validation-amd64.log"
    serial="$1/desktop-amd64-1.log"
    reject amd64 "$driver"
    awk '
        { sub(/\r$/, "") }
        previous == "MNOS_CPP_RESULT=42" && $0 == "MNOS_IMPORT_PERSISTENCE_PASS" { found=1 }
        { previous=$0 }
        END { exit !found }
    ' "$serial"
    { cat "$driver"; printf 'LINUX PACKAGE PERSISTENCE PASS amd64\n'; } > "$work/corrected-format"
    sh "$verifier" amd64 "$work/corrected-format"
    printf 'PASS: replayed original AMD64 artifact; preserved original logs unchanged.\n'
elif [ "$#" != 0 ]; then
    echo 'Usage: test-native-guest-evidence.sh [ORIGINAL_AMD64_ARTIFACT_DESKTOP_DIRECTORY]' >&2
    exit 2
fi
printf 'PASS: both architectures require every unique host validation record; serial output and echoed commands do not pass.\n'
