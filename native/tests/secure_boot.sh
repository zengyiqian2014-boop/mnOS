#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Disposable certificates and blank QEMU disks only. No host firmware changes.
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
arch=${1:?expected amd64 or arm64}
case "$arch" in
    amd64) vars=/usr/share/OVMF/OVMF_VARS_4M.fd; efi=BOOTX64.EFI ;;
    arm64) vars=/usr/share/AAVMF/AAVMF_VARS.fd; efi=BOOTAA64.EFI ;;
    *) exit 2 ;;
esac
export GUEST=0 FLAVOR=full MNOS_TEST_TCG=1
unset MNOS_TEST_LITE MNOS_TEST_LINUX_GUEST
out=$PWD/build/secure/$arch
mkdir -p "$out"
tmp=$(mktemp -d /tmp/mnos-efi.XXXXXXXX)
keys=$(mktemp -d /dev/shm/mnos-keys.XXXXXXXX)
trap 'rm -rf -- "$tmp" "$keys"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar tests/secure_entry.c -o "$tmp/entry"
"$tmp/entry"
c++ -std=c++17 -Wall -Wextra -Werror -O2 tests/secure_boot.cpp -o "$tmp/vm"
for name in trusted foreign; do
    openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 1 -subj "/CN=mnOS-disposable-$name/" \
        -keyout "$keys/$name.key" -out "$tmp/$name.crt" 2>/dev/null
    virt-fw-vars -i "$vars" -o "$tmp/$name.fd" --enroll-cert "$tmp/$name.crt" \
        --no-microsoft --add-db 22c99100-f390-46eb-b8b6-b9b98aab4234 "$tmp/$name.crt" --secure-boot
done
cert=$tmp/trusted.crt
system=$tmp/system.pk7
installer=$tmp/installer.pk7
image=$out/mnOS-native-secure-$arch.iso
build() { sh installer/build.sh "$@"; }
deny() {
    if "$@" > "$tmp/negative.log" 2>&1; then
        echo "Accepted a mismatched signature with $1" >&2
        exit 1
    fi
}
build secure-payload "$arch"
sbsign --detached --key "$keys/trusted.key" --cert "$cert" \
    --output "$system" "$out/system.unsigned.efi"
deny build secure-installer "$arch" "$tmp/foreign.crt" "$system"
build secure-installer "$arch" "$cert" "$system"
sbsign --detached --key "$keys/trusted.key" --cert "$cert" \
    --output "$installer" "$out/installer.unsigned.efi"
rm -f "$keys/trusted.key" "$keys/foreign.key"
deny build secure-iso "$arch" "$cert" "$system" "$system"
build secure-iso "$arch" "$cert" "$system" "$installer"
(cd "$out" && sha256sum --check --strict "${image##*/}.sha256")
# Sign the whole ISO separately, including non-executable files outside the ESP.
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out "$keys/media.key" 2>/dev/null
openssl pkey -in "$keys/media.key" -pubout -out "$tmp/media.pub"
openssl dgst -sha256 -sign "$keys/media.key" -out "$tmp/media.sig" "$image"
rm -f "$keys/media.key"
verify() { sh installer/verify-media.sh "$arch" "$1" "$tmp/media.sig" "$tmp/media.pub" "$2"; }
verify "$image" "$cert"
deny verify "$image" "$tmp/foreign.crt"
cp "$image" "$tmp/modified.iso"
printf 'change' >> "$tmp/modified.iso"
deny verify "$tmp/modified.iso" "$cert"
echo "NATIVE VERIFIED MEDIA PASS $arch separate signatures, mismatched identity and changed bytes rejected"
run() {
    timeout 360 "$tmp/vm" "$arch" "$image" "$1" "$tmp" "$2"
    if [[ $2 == installer-* || $2 == system-* ]]; then
        rm -rf -- "${tmp:?}/$2"
    fi
}
media=(install usb-install keyboard keyboard-live write-failed)
if [[ $arch == arm64 ]]; then media+=(keyboard-usb); fi
for medium in "${media[@]}"; do
    run "$tmp/trusted.fd" "$medium"
    # Read the actual nonvolatile records after QEMU exits.
    virt-fw-vars -i "$tmp/$medium/vars.fd" --print > "$tmp/$medium.entries"
    if [[ $medium == usb-install || $medium == keyboard || $medium == keyboard-usb ]]; then
        grep -F 'title="mnOS"' "$tmp/$medium.entries" | grep -F "$efi"
    elif grep -qF 'title="mnOS"' "$tmp/$medium.entries"; then
        echo "Unexpected boot entry for $medium" >&2
        exit 1
    fi
    echo "NATIVE BOOT POLICY PASS $arch $medium persistent UEFI entries checked"
    if [[ $medium == keyboard-live ]]; then
        cmp -n $((256 * 1024 * 1024)) "$tmp/$medium/disk.img" /dev/zero
        echo "NATIVE KEYBOARD PASS $arch no serial, try without installing and blank disk untouched"
        continue
    fi
    [[ $medium != write-failed ]] || continue
    mcopy -i "$tmp/$medium/disk.img@@1048576" "::EFI/BOOT/$efi" "$tmp/$medium.efi"
    cmp "$tmp/$medium.efi" "$out/$efi"
    sbverify --cert "$cert" "$tmp/$medium.efi"
    echo "NATIVE VERIFIED PAYLOAD PASS $arch $medium installed boot file matches the signed original"
done
for page in review installed account username next; do
    cp "$tmp/keyboard/$page.ppm" "$out/keyboard-$page.ppm"
done
cp "$tmp"/usb-{installer,installer-zh,review-zh,desktop}.ppm "$out/"
rm -rf -- "${tmp:?}/usb-install"
run "$tmp/foreign.fd" installer-rejected
run "$tmp/foreign.fd" system-rejected
run "$vars" installer-off
run "$vars" system-off
cp "$tmp/verified-desktop.ppm" "$out/"
