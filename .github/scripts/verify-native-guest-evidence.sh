#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# These are host test-driver records. Guest output belongs to desktop-*-1.log;
# accepting its echoed shell commands here would not establish a passed test.
set -eu
if [ "$#" != 2 ]; then
    echo 'Usage: verify-native-guest-evidence.sh amd64|arm64 DRIVER_LOG' >&2
    exit 2
fi
arch=$1
log=$2
case "$arch" in amd64|arm64) ;; *) echo 'Unknown host architecture.' >&2; exit 2 ;; esac
test -s "$log"
for label in \
    'NATIVE LINUX GUEST PASS' \
    'LINUX APPLICATIONS PASS' \
    'LINUX TOOLKIT PASS' \
    'LINUX DESKTOP ID LAUNCH PASS' \
    'LINUX APPLICATION CENTER PAINT PASS' \
    'LINUX PACKAGE BRIDGE PASS' \
    'LINUX PACKAGE PERSISTENCE PASS' \
    'DESKTOP PASS'
do
    if ! awk -v marker="$label $arch" '
        $0 == marker || index($0, marker ": ") == 1 { count++ }
        END { exit count != 1 }
    ' "$log"; then
        printf 'Missing or duplicate host validation record: %s %s\n' "$label" "$arch" >&2
        exit 1
    fi
done
