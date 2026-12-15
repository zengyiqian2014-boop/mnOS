#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Smoke-test the ordinary ISO. The verified UEFI image has its own tests in
# sealed-boot.sh. A native test requires a combined image and explicit request.
set -euo pipefail
export LC_ALL=C
usage() {
    echo "usage: boot.sh ISO [--arch amd64|arm64] [--mode all|bios|uefi|native] [--output DIRECTORY]" >&2
    exit 2
}
[[ $# -ge 1 ]] || usage
iso=$(realpath -e -- "$1")
[[ -f $iso ]] || usage
shift
output=/out/boot-checks
mode=all
arch=amd64
while (( $# )); do
    [[ $# -ge 2 ]] || usage
    case $1 in
        --mode) mode=$2 ;;
        --output) output=$2 ;;
        --arch) arch=$2 ;;
        *) usage ;;
    esac
    shift 2
done
case "$arch/$mode" in
    amd64/all|amd64/native) modes=(bios uefi) ;;
    amd64/bios) modes=(bios) ;;
    amd64/uefi|arm64/uefi|arm64/all) modes=(uefi) ;;
    *) usage ;;
esac
mkdir -p "$output"
work=$(mktemp -d)
vm=
stop() {
    if [[ -n $vm ]]; then
        kill "$vm" 2>/dev/null || true
        wait "$vm" 2>/dev/null || true
        vm=
    fi
}
trap 'stop; rm -rf -- "$work"' EXIT
trap 'exit 1' INT TERM
target=linux
limit=480
smp=2
memory=3072
if [[ $mode == native ]]; then
    target=native
    limit=90
    smp=1
    memory=512
    # Select the entry by its actual loader command, even if menu labels or
    # positions change. Keep all of the boot payloads and commands intact.
    xorriso -report_about FAILURE -osirrox on -indev "$iso" \
        -extract /boot/grub/grub.cfg "$work/original"
    entry=$(awk '
        /^menuentry / {count++}
        /^[ \t]*multiboot2[ \t]+\/boot\/mnos[.]elf([ \t]|$)/ {entry=count; found++}
        /^set default=0$/ {defaults++}
        END {if (found!=1 || !entry || defaults!=1) exit 1; print entry-1}
    ' "$work/original") || { echo 'Expected one native entry in a combined AMD64 image.' >&2; exit 1; }
    sed -E "s/^set default=0$/set default=$entry/;s/^set timeout=[0-9]+$/set timeout=1/" \
        "$work/original" > "$work/grub.cfg"
    xorriso -report_about FAILURE -indev "$iso" -outdev "$work/selected.iso" \
        -boot_image any replay -map "$work/grub.cfg" /boot/grub/grub.cfg -commit
    iso=$work/selected.iso
fi
for firmware in "${modes[@]}"; do
    log=$output/$target-$firmware.log
    : > "$log"
    if [[ $arch == arm64 ]]; then
        cp /usr/share/AAVMF/AAVMF_VARS.fd "$work/vars.fd"
        qemu=(qemu-system-aarch64 -machine 'virt,gic-version=3' -device virtio-gpu-pci
            -device 'virtio-scsi-pci,id=scsi'
            -drive "file=${iso//,/,,},media=cdrom,if=none,id=cd,format=raw,readonly=on"
            -device 'scsi-cd,drive=cd,bootindex=0' -device qemu-xhci -device usb-kbd -device usb-tablet
            -drive 'if=pflash,format=raw,readonly=on,file=/usr/share/AAVMF/AAVMF_CODE.fd'
            -drive "if=pflash,format=raw,file=$work/vars.fd")
    else
        qemu=(qemu-system-x86_64 -machine 'q35,smm=on' -device virtio-vga -cdrom "$iso" -boot order=d)
        if [[ $firmware == uefi ]]; then
            cp /usr/share/OVMF/OVMF_VARS_4M.fd "$work/vars.fd"
            qemu+=(-drive 'if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd'
                -drive "if=pflash,format=raw,file=$work/vars.fd")
        fi
    fi
    timeout --kill-after=10 "$limit" "${qemu[@]}" -accel tcg -cpu max -smp "$smp" -m "$memory" \
        -device virtio-rng-pci -nic none -display none -monitor none -serial "file:$log" -no-reboot \
        > "$output/$target-$firmware-qemu.log" 2>&1 &
    vm=$!
    while :; do
        if grep -aqE 'Kernel panic|PANIC|SELFTEST FAIL|Verification failed|Emergency mode|prohibited by secure boot policy|SQUASHFS error|You are in emergency mode|Failed to execute /init' "$log"; then
            echo "Boot failure, see $log" >&2; exit 1
        fi
        if [[ $target == native ]] && grep -aqF 'SELFTEST PASS 8/8' "$log"; then
            echo "PASS $arch $firmware combined native kernel 8/8"
            break
        elif [[ $target == linux ]] && grep -aqE 'MNOS INSTALLER GUI READY|mnos-[^ ]* login:' "$log"; then
            echo "PASS $arch $firmware ordinary Linux installer or login"
            break
        fi
        if ! kill -0 "$vm" 2>/dev/null; then echo "No successful boot, see $log" >&2; exit 1; fi
        sleep 1
    done
    stop
done
