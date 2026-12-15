#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
umask 022
# mtools records local civil time in FAT entries. Use a fixed UTC epoch
# unless the distributor specifies one within FAT's 1980..2107 date range.
export LC_ALL=C TZ=UTC SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-1767225600}
case "$SOURCE_DATE_EPOCH" in *[!0-9]*) echo 'Invalid SOURCE_DATE_EPOCH' >&2; exit 2 ;; esac
if [ "${#SOURCE_DATE_EPOCH}" -gt 10 ] || [ "$SOURCE_DATE_EPOCH" -lt 315532800 ] ||
   [ "$SOURCE_DATE_EPOCH" -gt 4354819199 ]; then
    echo 'SOURCE_DATE_EPOCH outside FAT date range' >&2
    exit 2
fi
stamp=$(date -u -d "@$SOURCE_DATE_EPOCH" +%Y%m%d%H%M%S00)
# The builder receives public certificates and detached signatures only.
# Never accept a replacement executable from the signing station.
usage() {
    echo 'Usage: installer/build.sh [secure-payload ARCH | secure-installer ARCH CERT PAYLOAD.pk7 | secure-iso ARCH CERT PAYLOAD.pk7 INSTALLER.pk7]' >&2
    exit 2
}
stage=${1:-standard}
case "$stage" in
    standard) [ "$#" = 0 ] || usage; ARCHES=${ARCHES:-amd64 arm64} ;;
    secure-payload) [ "$#" = 2 ] || usage ;;
    secure-installer|secure-iso)
        if [ "$stage" = secure-installer ]; then [ "$#" = 4 ] || usage
        else [ "$#" = 5 ] || usage; installer_sig=$(realpath -e "$5")
        fi
        cert=$(realpath -e "$3")
        kernel_sig=$(realpath -e "$4") ;;
    *) usage ;;
esac
if [ "$stage" != standard ]; then
    case "$2" in amd64|arm64) ARCHES=$2 ;; *) usage ;; esac
fi
attach() {
    sbverify --cert "$cert" --detached "$2" "$1"
    cp "$1" "$3.tmp"
    sbattach --attach "$2" "$3.tmp"
    sbverify --cert "$cert" "$3.tmp"
    mv "$3.tmp" "$3"
}
cd "$(dirname "$0")/.."
sh vendor/verify.sh
FLAVOR=${FLAVOR:-full}
GUEST=${GUEST:-0}
export FLAVOR
case "$FLAVOR" in full) suffix='' ;; lite) suffix='-lite' ;; *) usage ;; esac
case "$GUEST" in 0) ;; 1) bash guest/verify-image.sh ;; *) usage ;; esac
test -n "$ARCHES" || usage
for arch in $ARCHES; do case "$arch" in amd64|arm64) ;; *) usage ;; esac; done
selected=false
flags='-O2 -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe -fshort-wchar -mgeneral-regs-only -Wall -Wextra -Werror -Wno-misleading-indentation -Iarch/arm64/freestanding -Iinclude'
for arch in $ARCHES; do
    selected=true
    case "$arch" in
        amd64) target=x86_64-unknown-windows; machine=x64; efi=BOOTX64.EFI ;;
        arm64) target=aarch64-unknown-windows; machine=arm64; efi=BOOTAA64.EFI ;;
    esac
    out=build/desktop/$arch
    entry='efi_main'
    extra=''
    arm_target=BOOTAA64.EFI
    check=$arch
    if [ "$stage" != standard ]; then
        out=build/secure/$arch
        entry='secure_entry'
        extra="$out/secure-entry.obj"
        arm_target=BOOTAA64-SECURE.EFI
        if [ "$arch" = arm64 ]; then check=arm64-secure; fi
    fi
    mkdir -p "$out"
    if [ -n "$extra" ]; then
        clang-19 --target="$target" $flags -c installer/secure-entry.c -o "$extra"
    fi
    if [ "$arch" = amd64 ]; then
        make -j4 GUEST="$GUEST" build/desktop/kernel-x86_64.elf
        clang-19 --target="$target" $flags -c arch/x86_64/efi.c -o "$out/loader.obj"
        clang-19 --target="$target" $flags -c src/string.c -o "$out/string.obj"
        clang-19 --target="$target" -c arch/x86_64/payload.S -o "$out/kernel.obj"
        clang-19 --target="$target" -c arch/x86_64/efi-copy.S -o "$out/efi-copy.obj"
        lld-link-19 /subsystem:efi_application /entry:"$entry" /nodefaultlib /machine:x64 \
            /timestamp:0 "/out:$out/system.unsigned.efi" "$out/loader.obj" "$out/string.obj" \
            "$out/kernel.obj" "$out/efi-copy.obj" $extra
    else
        make -f arch/arm64/Makefile -j4 GUEST="$GUEST" "build/arm64/$arm_target"
        cp "build/arm64/$arm_target" "$out/system.unsigned.efi"
    fi
    bash tests/kernel_protections.sh "$check"
    case "$stage" in
        standard) mv "$out/system.unsigned.efi" "$out/$efi" ;;
        secure-payload) sha256sum "$out/system.unsigned.efi"; continue ;;
        *) attach "$out/system.unsigned.efi" "$kernel_sig" "$out/$efi" ;;
    esac
    objects=$extra
    for source in installer/main.c installer/storage.c installer/boot-option.c installer/keyboard.c src/string.c src/mnfs.c src/disk_layout.c src/text.c assets/installer-font.c; do
        object="$out/$(basename "$source" .c).obj"
        clang-19 --target="$target" $flags -c "$source" -o "$object"
        objects="$objects $object"
    done
    clang-19 --target="$target" -DPAYLOAD="\"$out/$efi\"" -c installer/payload.S -o "$out/payload.obj"
    lld-link-19 /subsystem:efi_application /entry:"$entry" /nodefaultlib /machine:$machine \
        /timestamp:0 "/out:$out/installer.unsigned.efi" $objects "$out/payload.obj"
    rm -f "$out/payload.obj"
    case "$stage" in
        standard) mv "$out/installer.unsigned.efi" "$out/INSTALL.EFI" ;;
        secure-installer) sha256sum "$out/installer.unsigned.efi"; continue ;;
        secure-iso) attach "$out/installer.unsigned.efi" "$installer_sig" "$out/INSTALL.EFI" ;;
    esac
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    mkdir -p "$work/iso/boot"
    mkdir -p "$work/iso/licenses"
    cp vendor/README.md "$work/iso/licenses/THIRD_PARTY.md"
    cp vendor/SHA256SUMS "$work/iso/licenses/THIRD_PARTY.sha256"
    cp vendor/monocypher/LICENCE.md "$work/iso/licenses/Monocypher-LICENCE.md"
    cp vendor/qrcodegen/qrcodegen.h "$work/iso/licenses/QR-Code-Generator-NOTICE.h"
    cp assets/*LICENSE.txt "$work/iso/licenses/"
    # The native edition may embed a Linux guest. Size the ISO's boot partition
    # from the actual installer payload instead of silently exceeding 16 MiB.
    bytes=$(wc -c < "$out/INSTALL.EFI")
    size=$(( (bytes + 8 * 1024 * 1024 + 1048575) / 1048576 ))
    esp="$work/iso/boot/efi.img"
    truncate -s "${size}M" "$esp"
    # Stable IDs for copies of the same media. Installation targets still
    # get their own disk and partition GUIDs, independent of these values.
    digest=$(sha256sum "$out/INSTALL.EFI")
    disk_guid=$(printf '%.32s' "$digest")
    mkfs.vfat --invariant -i "$(printf '%.8s' "$digest")" "$esp" >/dev/null
    mmd -i "$esp" ::EFI ::EFI/BOOT
    mcopy -i "$esp" "$out/INSTALL.EFI" "::EFI/BOOT/$efi"
    printf '%s\n' "$FLAVOR" > "$work/iso/FLAVOR.txt"
    printf 'kernel=mnOS\narchitecture=%s\nflavor=%s\nlinux_guest=%s\n' \
        "$arch" "$FLAVOR" "${GUEST:-0}" > "$work/iso/MNOS-EDITION.txt"
    if [ "$stage" = secure-iso ]; then
        printf 'secure_boot=required\n' >> "$work/iso/MNOS-EDITION.txt"
        openssl x509 -in "$cert" -noout -fingerprint -sha256 > "$work/iso/UEFI-CERTIFICATE.txt"
    fi
    # Large EFI images have an El Torito sector count of zero. EDK2 then
    # derives their extent from the ISO volume size. An appended partition is
    # outside that extent and appears empty. Keep the ESP *inside* the ISO,
    # and point its GPT entry at the same bytes for USB/disk boot as well.
    image="$work/result.iso"
    xorriso -as mkisofs -quiet -r -J -V MNOS_DESKTOP \
        --gpt_disk_guid "$disk_guid" --modification-date="$stamp" --set_all_file_dates "$stamp" \
        -e boot/efi.img -no-emul-boot -efi-boot-part --efi-boot-image --protective-msdos-label \
        -o "$image" "$work/iso"
    # Read the finished ISO back rather than checking the staging directory.
    xorriso -report_about SORRY -osirrox on -indev "$image" \
        -extract /MNOS-EDITION.txt "$work/edition" \
        -extract /licenses/THIRD_PARTY.sha256 "$work/pins" -end
    cmp "$work/edition" "$work/iso/MNOS-EDITION.txt"
    cmp "$work/pins" vendor/SHA256SUMS
    if [ "$GUEST" = 0 ] || [ "$stage" = secure-iso ]; then
        xorriso -report_about SORRY -osirrox on -indev "$image" -extract /boot/efi.img "$work/recovered.img" -end
        mcopy -i "$work/recovered.img" "::EFI/BOOT/$efi" "$work/recovered.efi"
        cmp "$work/recovered.efi" "$out/INSTALL.EFI"
    fi
    if [ "$stage" = secure-iso ]; then
        sbverify --cert "$cert" "$work/recovered.efi"
        media="mnOS-native-secure$suffix"
        if [ "$GUEST" = 1 ]; then media="$media-guest"; fi
        destination="$out/$media-$arch.iso"
        mv "$image" "$destination"
        (cd "$out" && sha256sum "$media-$arch.iso" > "$media-$arch.iso.sha256")
    else
        mv "$image" "build/desktop/mnOS-0.4-desktop-installer$suffix-$arch.iso"
    fi
    printf 'NATIVE MEDIA PASS %s %s linux_guest=%s\n' "$arch" "$FLAVOR" "${GUEST:-0}"
    rm -r "$work"
    trap - EXIT
done
"$selected" || usage
if [ "$stage" = standard ]; then (cd build/desktop && sha256sum mnOS-*.iso > SHA256SUMS); fi
