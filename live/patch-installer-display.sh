#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Diagnostic aid for ordinary unsigned media only. The local checksum detects
# damage. It does not establish origin or authorize remastering sealed media.
set -euo pipefail
iso=$(realpath "${1:?ISO}")
arch=${2:?Architecture}
source_root=$(cd "$(dirname "$0")" && pwd)
case "$arch" in amd64|arm64) ;; *) exit 2 ;; esac
out=$(dirname "$iso")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
(cd "$out" && sha256sum -- "$(basename "$iso")" | cmp - "$(basename "$iso").sha256")
xorriso -report_about FAILURE -osirrox on -indev "$iso" -extract /MNOS-BOOT.txt "$work/boot.txt"
printf 'mnOS-unsigned-v1 %s\n' "$arch" | cmp -s - "$work/boot.txt" || {
    echo 'Rebuild from source. Sealed and historical media cannot be remastered.' >&2
    exit 1
}
cp "$iso.sha256" "$out/base-image-$arch.sha256.txt"
install -d -m 755 "$work/root/usr/lib/mnos"
install -m 755 "$source_root/overlay/usr/lib/mnos/installer-session" "$work/root/usr/lib/mnos/installer-session"
install -m 755 "$source_root/overlay/usr/lib/mnos/install-system" "$work/root/usr/lib/mnos/install-system"
install -m 755 "$source_root/overlay/usr/lib/mnos/verify-install-media" "$work/root/usr/lib/mnos/verify-install-media"
for unit in getty@.service serial-getty@.service; do
    install -D -m 644 "$source_root/overlay/etc/systemd/system/$unit.d/20-account-login.conf" \
        "$work/root/etc/systemd/system/$unit.d/20-account-login.conf"
done
mksquashfs "$work/root" "$work/zz-installer-display.squashfs" -noappend -all-root -comp xz -processors 2 >/dev/null
xorriso -osirrox on -indev "$iso" -extract /live/filesystem.sha256 "$work/filesystem.sha256" >/dev/null 2>&1
chmod u+w "$work/filesystem.sha256"
(cd "$work" && sha256sum zz-installer-display.squashfs >> filesystem.sha256)
xorriso -indev "$iso" -outdev "$work/patched.iso" -boot_image any replay -joliet on \
    -map "$work/zz-installer-display.squashfs" /live/zz-installer-display.squashfs \
    -map "$work/filesystem.sha256" /live/filesystem.sha256 >/dev/null 2>&1
mv "$work/patched.iso" "$iso"
(cd "$out" && sha256sum "$(basename "$iso")" > "$(basename "$iso").sha256")
git -C "$source_root" rev-parse HEAD > "$out/boot-overlay-$arch.txt"
