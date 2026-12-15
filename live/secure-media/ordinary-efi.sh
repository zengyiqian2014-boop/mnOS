#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Assemble the ordinary BIOS/UEFI image's EFI partition. Never put a signed
# general-purpose loader in front of replaceable live media.
set -euo pipefail
arch=${1:?architecture} iso=${2:?ISO tree} esp=${3:?ESP} early=${4:?early.cfg}
case "$arch" in
    amd64) target=x86_64-efi; name=BOOTX64.EFI ;;
    arm64) target=arm64-efi; name=BOOTAA64.EFI ;;
    *) exit 2 ;;
esac
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
grub-mkstandalone --format="$target" --output="$tmp/$name" \
    --locales='' --fonts='' --modules='normal iso9660 part_gpt part_msdos search search_fs_file configfile linux' \
    "boot/grub/grub.cfg=$early"
truncate -s 16M "$esp"
mkfs.vfat "$esp" >/dev/null
mmd -i "$esp" ::/EFI ::/EFI/BOOT
mcopy -i "$esp" "$tmp/$name" "::/EFI/BOOT/$name"
printf 'mnOS-unsigned-v1 %s\n' "$arch" > "$iso/MNOS-BOOT.txt"
