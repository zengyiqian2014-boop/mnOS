#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build and boot only disposable images. No network interface or fixed disk.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if [[ -z ${GEN_INIT_CPIO:-} ]]; then
    curl --fail --silent --show-error --retry 3 --proto '=https' \
        https://raw.githubusercontent.com/gregkh/linux/v6.12.121/usr/gen_init_cpio.c \
        -o "$tmp/gen_init_cpio.c"
    echo "d2739ec497d95331ba2f516bcf21bb156d9823ab1a5188fc13c8a5a444eebc5f  $tmp/gen_init_cpio.c" | sha256sum --check --strict
    cc -O2 "$tmp/gen_init_cpio.c" -o "$tmp/gen_init_cpio"
    export GEN_INIT_CPIO="$tmp/gen_init_cpio"
fi
sh tests/test-console-auth.sh
sh tests/test-build-mountpoints.sh
cc -O2 -g -Wall -Wextra -Werror -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 \
    -fsanitize=address,undefined tests/test_desktop.c -o "$tmp/desktop"
"$tmp/desktop"
c++ -std=c++17 -Wall -Wextra -Werror -O2 tests/legacy-console.cpp -o "$tmp/console"
for mode in tty1 ttyS0 tty1-desktop; do
    console=${mode%-desktop}
    desktop=0
    [[ "$mode" != tty1-desktop ]] || desktop=1
    SETUP_CONSOLE="$console" WITH_DESKTOP="$desktop" DEFAULT_DESKTOP="$desktop" \
        OUT="$tmp/test.iso" sh build.sh
    timeout 240 "$tmp/console" "$tmp/test.iso" "$mode"
done
