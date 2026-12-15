#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Test the original installed kernel using only keyboard input and QEMU frames.
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
ulimit -c 0
unset MNOS_TEST_LITE MNOS_TEST_LINUX_GUEST
export MNOS_TEST_TCG=1
for tool in cc c++ zbarimg qemu-system-x86_64 qemu-system-aarch64; do
    command -v "$tool" >/dev/null
done
mkdir -p build
cc -std=c11 -O2 -Iinclude -c src/text.c -o build/gui-text.o
cc -std=c11 -O1 -Iinclude -c assets/font.c -o build/gui-font.o
c++ -std=c++17 -O2 -Wall -Wextra -Werror -Iinclude tests/graphical_auth.cpp \
    build/gui-text.o build/gui-font.o -lcrypto -o build/graphical-auth
for arch in amd64 arm64; do
    build/graphical-auth "$arch" "build/desktop/mnOS-0.4-desktop-installer-$arch.iso"
done
