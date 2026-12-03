#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
source_root=$(cd "$(dirname "$0")/../.." && pwd)
verifier="$source_root/.github/scripts/verify-native-guest-evidence.sh"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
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
    while IFS= read -r record; do
        # Each required test must be present exactly once.
        awk -v record="$record" '$0 != record' "$work/complete" > "$work/missing"
        reject "$arch" "$work/missing"
        { cat "$work/complete"; printf '%s\n' "$record"; } > "$work/duplicate"
        reject "$arch" "$work/duplicate"
        { cat "$work/missing"; printf 'linux-guest# echo "%s"\n' "$record"; } > "$work/echo"
        reject "$arch" "$work/echo"
    done < "$work/complete"
    awk '!/^LINUX PACKAGE PERSISTENCE PASS /' "$work/complete" > "$work/raw-serial"
    printf 'MNOS_CPP_RESULT=42\r\nMNOS_IMPORT_PERSISTENCE_PASS\r\n' >> "$work/raw-serial"
    reject "$arch" "$work/raw-serial"
    other=arm64
    if [ "$arch" = arm64 ]; then other=amd64; fi
    reject "$other" "$work/complete"
done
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
