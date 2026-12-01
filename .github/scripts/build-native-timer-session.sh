#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# This ISO contains a synthetic CPU load, not Linux. Never publish it.
set -eu
cd "$(dirname "$0")/../../native"
ARCHES=amd64 GUEST=0 sh installer/build.sh
riscv64-linux-gnu-gcc -nostdlib -nostartfiles -static \
    -march=rv64imafd_zicsr -mabi=lp64d \
    -Wl,--no-relax,--build-id=none,-Ttext=0x80200000,-e,_start \
    ../.github/scripts/native-timer-load.S -o build/timer-load.elf
riscv64-linux-gnu-objcopy -O binary -j .text build/timer-load.elf build/timer-load.bin
test "$(grep -cx '\.byte 1,2,3,4,5,6,7,8' tests/linux_guest_image.S)" = 1
sed 's/^\.byte 1,2,3,4,5,6,7,8$/.incbin "build\/timer-load.bin"/' \
    tests/linux_guest_image.S > build/timer-load-image.S
cc -m64 -c build/timer-load-image.S -o build/guest-image-0.o
ARCHES=amd64 GUEST=0 sh installer/build.sh
c++ -std=c++17 -O2 -Wall -Wextra -Werror \
    ../.github/scripts/native-timer-session.cpp -o build/native-timer-session
mkdir -p build/timer-session
cp build/desktop/mnOS-0.4-desktop-installer-amd64.iso build/timer-session/
