#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Verify the entire distribution before giving any parser the ISO or ESP.
set -eu
umask 077
if [ "$#" -ne 5 ]; then
    echo "Usage: $0 amd64|arm64 IMAGE.iso IMAGE.iso.sig MEDIA.pub UEFI.crt" >&2
    exit 2
fi
case "$1" in
    amd64) efi=BOOTX64.EFI ;;
    arm64) efi=BOOTAA64.EFI ;;
    *) exit 2 ;;
esac
for input in "$2" "$3" "$4" "$5"; do
    test -s "$input" && test -f "$input" || exit 1
done
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
# Bind both checks to one private copy even when the input is removable.
cp -- "$2" "$tmp/verified.iso"
openssl dgst -sha256 -verify "$4" -signature "$3" "$tmp/verified.iso"
xorriso -report_about SORRY -osirrox on -indev "$tmp/verified.iso" \
    -extract /MNOS-EDITION.txt "$tmp/edition" -extract /boot/efi.img "$tmp/esp.img" -end
grep -Fxq 'kernel=mnOS' "$tmp/edition"
grep -Fxq "architecture=$1" "$tmp/edition"
grep -Fxq 'secure_boot=required' "$tmp/edition"
mcopy -i "$tmp/esp.img" "::EFI/BOOT/$efi" "$tmp/installer.efi"
sbverify --cert "$5" "$tmp/installer.efi"
digest=$(sha256sum "$tmp/verified.iso")
printf 'mnOS %s SHA-256 %s\n' "$1" "${digest%% *}"
