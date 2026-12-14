# SPDX-License-Identifier: GPL-3.0-or-later
# shellcheck shell=bash
# Used at both build time and packaging time. Keep archives in this order.
linux='linux-6.12.121'
musl='musl-1.2.6'
busybox='busybox-1.38.0'

guest_source_manifest() {
    printf '%s  %s\n' \
        7b2d2012e6ec4014dd5c4762100e110bc48ee03852ca687afde8a21e85d62608 "$linux.tar.xz" \
        d585fd3b613c66151fc3249e8ed44f77020cb5e6c1e635a616d3f9f82460512a "$musl.tar.gz" \
        34f9ea6ff8636f2c9241153b9114eefa9e65674a45318ae1ef95bb5f31c53bb2 "$busybox.tar.bz2"
}

# tinyconfig can silently drop a requested option when a dependency changes.
# Check the resolved configuration, including the guest GUI requirements.
guest_check_kernel() {
    local config=$1 name
    grep -Fxq "# Linux/riscv ${linux#linux-} Kernel Configuration" "$config" ||
        { echo 'Unexpected Linux guest kernel version or architecture' >&2; return 1; }
    for name in SHMEM TMPFS MEMFD_CREATE USER_NS SECCOMP_FILTER STRICT_KERNEL_RWX \
        STACKPROTECTOR_STRONG HARDENED_USERCOPY FORTIFY_SOURCE LIST_HARDENED; do
        grep -Fxq "CONFIG_${name}=y" "$config" ||
            { echo "Missing CONFIG_$name" >&2; return 1; }
    done
}

# Use a fixed list so a partial output directory cannot silently shorten it.
guest_boot_digests() {
    sha256sum Image machine.dtb busybox busybox.config linux.config SOURCES.sha256
}
