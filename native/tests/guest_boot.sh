#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Boot the real static initramfs in the hosted native interpreter before the
# slower Debian build. The separate desktop test covers the installed system.
set -euo pipefail
cd "$(dirname "$0")/.."
# shellcheck source=../guest/inputs.sh
. guest/inputs.sh
guest_source_manifest | cmp - build/guest/SOURCES.sha256
guest_check_kernel build/guest/linux.config
(cd build/guest && guest_boot_digests | cmp - SHA256SUMS)
cc -std=c11 -O2 -Wall -Wextra -Werror -Wno-misleading-indentation -Iinclude \
    tools/guest-run.c src/guest.c src/guest_float.c src/guest_dtb.c -o build/guest-run
timeout 180 build/guest-run build/guest/Image build/guest/machine.dtb --boot-test 2>&1 |
    stdbuf -oL tr -d '\r' | tee build/guest-boot.log
grep -Fxq "Linux ${linux#linux-} riscv64" build/guest-boot.log
grep -Fq "BusyBox v${busybox#busybox-} " build/guest-boot.log
printf mnOS | sha256sum | grep -Fxf - build/guest-boot.log
echo 'GUEST BOOT PASS RISC-V Linux, pinned BusyBox, shell pipeline and SBI poweroff' | tee -a build/guest-boot.log
