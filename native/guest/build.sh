#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
ROOT=$(cd -- "$(dirname "$0")/.." && pwd)
WORK=${GUEST_BUILD_DIR:-$ROOT/build/guest-source}
OUT=$ROOT/build/guest
JOBS=${JOBS:-4}
mkdir -p "$WORK" "$OUT"
# shellcheck source=inputs.sh
. "$ROOT/guest/inputs.sh"
fetch() {
    local name=$1 sha=$2 url=$3
    if ! printf '%s  %s\n' "$sha" "$WORK/$name" | sha256sum -c --status; then
        curl --proto '=https' --proto-redir '=https' --fail --location --retry 3 "$url" -o "$WORK/$name.part"
        printf '%s  %s\n' "$sha" "$WORK/$name.part" | sha256sum -c --strict
        mv "$WORK/$name.part" "$WORK/$name"
    fi
}
guest_source_manifest > "$OUT/SOURCES.sha256"
while read -r sha name; do
    case "$name" in
        "$linux.tar.xz") url=https://cdn.kernel.org/pub/linux/kernel/v6.x ;;
        "$musl.tar.gz") url=https://sources.buildroot.net/musl ;;
        "$busybox.tar.bz2") url=https://sources.buildroot.net/busybox ;;
        *) exit 1 ;;
    esac
    fetch "$name" "$sha" "$url/$name"
done < "$OUT/SOURCES.sha256"
# Changing a pin must invalidate the static libc, kernel objects and staged
# applets together. In particular, never link a cached 1.2.5 libc into 1.2.6.
archives=$WORK
key=$(sha256sum "$OUT/SOURCES.sha256" | cut -d' ' -f1)
WORK=$archives/build-$key
mkdir -p "$WORK"
for archive in "$linux.tar.xz" "$musl.tar.gz" "$busybox.tar.bz2"; do
    dir=${archive%%.tar*}
    if [ ! -d "$WORK/$dir" ]; then
        unpack=$(mktemp -d "$WORK/unpack.XXXXXXXX")
        tar -xf "$archives/$archive" -C "$unpack"
        mv "$unpack/$dir" "$WORK/$dir"
        rmdir "$unpack"
    fi
done
PREFIX=$WORK/toolchain
if [ ! -f "$PREFIX/.complete" ] || [ ! -s "$PREFIX/lib/libc.a" ]; then
    (cd "$WORK/$musl"
     CC='riscv64-linux-gnu-gcc -march=rv64imac -mabi=lp64' AR=riscv64-linux-gnu-ar RANLIB=riscv64-linux-gnu-ranlib ./configure --target=riscv64-linux-musl --disable-shared --prefix="$PREFIX"
     make -j"$JOBS"
     make install)
    touch "$PREFIX/.complete"
fi
sh "$WORK/$musl/tools/musl-gcc.specs.sh" "$PREFIX/include" "$PREFIX/lib" /lib/ld-musl-riscv64.so.1 > "$PREFIX/lib/musl-gcc.specs"
# Use the compiler's real soft-float LP64 multilib. Debian's Linux cross-GCC
# default LP64D library has a different ABI and cannot be substituted.
cp "$(riscv64-unknown-elf-gcc -march=rv64imac -mabi=lp64 -print-libgcc-file-name)" "$PREFIX/lib/libgcc.a"
sed -i -e 's/libgcc.a%s %:if-exists(libgcc_eh.a%s)/-lgcc/' \
  -e 's/Scrt1.o/crt1.o/; s/ crtbeginS.o%s//; s/crtendS.o%s //' "$PREFIX/lib/musl-gcc.specs"
make -C "$WORK/$linux" O="$WORK/headers-build" ARCH=riscv INSTALL_HDR_PATH="$PREFIX" headers_install
cat > "$WORK/guest-cc" <<EOF
#!/bin/sh
exec riscv64-linux-gnu-gcc -march=rv64imac -mabi=lp64 -specs='$PREFIX/lib/musl-gcc.specs' "\$@"
EOF
chmod +x "$WORK/guest-cc"
SYS=$WORK/rootfs
mkdir -p "$SYS"/{dev,proc,sys,tmp,run,root,etc,usr/bin}
(cd "$WORK/$busybox"
 make ARCH=riscv defconfig
 sed -i -e 's/# CONFIG_STATIC is not set/CONFIG_STATIC=y/' \
   -e 's/CONFIG_TC=y/# CONFIG_TC is not set/' \
   -e 's/CONFIG_SHA1_HWACCEL=y/# CONFIG_SHA1_HWACCEL is not set/' \
   -e 's/CONFIG_SHA256_HWACCEL=y/# CONFIG_SHA256_HWACCEL is not set/' \
   -e 's/CONFIG_FEATURE_SH_STANDALONE=y/# CONFIG_FEATURE_SH_STANDALONE is not set/' .config
 make ARCH=riscv -j"$JOBS" CC="$WORK/guest-cc" HOSTCC=gcc CROSS_COMPILE=riscv64-linux-gnu- SKIP_STRIP=y
 make ARCH=riscv CC="$WORK/guest-cc" CROSS_COMPILE=riscv64-linux-gnu- CONFIG_PREFIX="$SYS" install
 cp .config "$OUT/busybox.config")
install -m755 "$ROOT/guest/init" "$SYS/init"
install -m755 "$ROOT/guest/help" "$SYS/usr/bin/help"
printf 'root:x:0:0:Linux guest:/root:/bin/sh\n' > "$SYS/etc/passwd"
printf 'root:x:0:\n' > "$SYS/etc/group"
printf 'mnOS Linux guest\n' > "$SYS/etc/issue"
(cd "$SYS"; find . -print0 | LC_ALL=C sort -z | cpio --null --reproducible -o -H newc > "$OUT/rootfs.cpio")
K=$WORK/$linux
install -m644 "$ROOT/guest/mnos_devices.c" "$K/drivers/mnos_devices.c"
if ! grep -q 'mnos_devices.o' "$K/drivers/Makefile"; then printf '\nobj-y += mnos_devices.o\n' >> "$K/drivers/Makefile"; fi
# Generate device records without mknod privileges on the build host.
gcc -std=gnu11 -O2 "$K/usr/gen_init_cpio.c" -o "$WORK/gen-init-cpio"
printf 'nod /dev/console 0600 0 0 c 5 1\nnod /dev/null 0666 0 0 c 1 3\n' > "$WORK/devices.list"
"$WORK/gen-init-cpio" "$WORK/devices.list" >> "$OUT/rootfs.cpio"
KB=$WORK/kernel-build
make -C "$K" O="$KB" ARCH=riscv CROSS_COMPILE=riscv64-linux-gnu- tinyconfig
cfg=(--file "$KB/.config")
for name in 64BIT MMU NONPORTABLE RISCV_SBI RISCV_SBI_V01 SOC_VIRT RISCV_ISA_C \
    PRINTK TTY HVC_RISCV_SBI SERIAL_EARLYCON_RISCV_SBI BLK_DEV_INITRD \
    BINFMT_ELF BINFMT_SCRIPT PROC_FS SYSFS SHMEM TMPFS MEMFD_CREATE DEVTMPFS UNIX NET INET \
    FUTEX EPOLL EVENTFD SIGNALFD TIMERFD POSIX_TIMERS MULTIUSER \
    SYSVIPC SYSCTL FILE_LOCKING COREDUMP STRICT_KERNEL_RWX STRICT_MODULE_RWX \
    STACKPROTECTOR STACKPROTECTOR_STRONG HARDENED_USERCOPY FORTIFY_SOURCE LIST_HARDENED \
    FPU BLOCK MISC_FILESYSTEMS EXT4_FS SQUASHFS SQUASHFS_LZ4 OVERLAY_FS TMPFS_XATTR \
    INOTIFY_USER DNOTIFY NETDEVICES ETHERNET PACKET UNIX98_PTYS \
    INPUT INPUT_EVDEV VT VT_CONSOLE VT_HW_CONSOLE_BINDING HW_RANDOM \
    FB FB_SIMPLE FB_DEVICE FRAMEBUFFER_CONSOLE FONT_8x16 FONT_8x8 \
    CRYPTO CRYPTO_USER_API_HASH CRYPTO_SHA256 CRYPTO_SHA512 \
    BPF_SYSCALL SECCOMP SECCOMP_FILTER CGROUPS NAMESPACES UTS_NS IPC_NS PID_NS NET_NS USER_NS; do cfg+=(-e "$name"); done
for name in SMP VECTOR RISCV_ISA_V RANDOMIZE_BASE STRIP_ASM_SYMS; do cfg+=(-d "$name"); done
"$K/scripts/config" "${cfg[@]}" --set-str INITRAMFS_SOURCE "$OUT/rootfs.cpio" --set-val INITRAMFS_ROOT_UID 0 --set-val INITRAMFS_ROOT_GID 0
make -C "$K" O="$KB" ARCH=riscv CROSS_COMPILE=riscv64-linux-gnu- olddefconfig
guest_check_kernel "$KB/.config"
make -C "$K" O="$KB" ARCH=riscv CROSS_COMPILE=riscv64-linux-gnu- -j"$JOBS" Image
cp "$KB/arch/riscv/boot/Image" "$OUT/Image"
cp "$KB/.config" "$OUT/linux.config"
dtc -I dts -O dtb -o "$OUT/machine.dtb" "$ROOT/guest/machine.dts"
cp "$WORK/$busybox/busybox" "$OUT/busybox"
(cd "$OUT"; guest_boot_digests > SHA256SUMS)
printf 'Guest built: %s\n' "$OUT/Image"
