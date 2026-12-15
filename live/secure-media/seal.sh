#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Offline, owner-controlled signing station only. No keys in ISO build jobs.
set -euo pipefail
export LC_ALL=C
umask 077
ulimit -c 0
fail() { echo "seal: $*" >&2; exit 1; }
[[ $# == 4 ]] || fail 'usage: seal.sh amd64|arm64 ORIGINAL.iso INDEPENDENT_SHA256 OUTPUT.iso'
arch=$1 source_iso=$2 trusted=$3 out=$4
here=$(cd "$(dirname "$0")" && pwd)
case "$arch" in
    amd64) suffix=x64; serial=ttyS0 ;;
    arm64) suffix=aa64; serial=ttyAMA0 ;;
    *) fail 'unknown architecture' ;;
esac
[[ $trusted =~ ^[a-f0-9]{64}$ ]] || fail 'expected a trusted SHA-256 digest'
[[ -f $source_iso && $out == *.iso ]] || fail 'expected ISO paths'
for file in "$out" "$out.sig" "$out.sha256"; do
    [[ ! -e $file && ! -L $file ]] || fail "refusing to replace $file"
done
: "${MNOS_EFI_KEY:?path to the private EFI signing key}"
: "${MNOS_EFI_CERT:?path to its firmware-trusted X.509 certificate}"
: "${MNOS_ISO_KEY:?path to a separate detached-signature key}"
: "${MNOS_ISO_PUB:?path to the independently distributed public key}"
for key in "$MNOS_EFI_KEY" "$MNOS_ISO_KEY"; do
    [[ -f $key && ! -L $key && -O $key && $(stat -c %a "$key") =~ ^[46]00$ ]] ||
        fail 'private keys must be caller-owned regular files with mode 400 or 600'
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
openssl x509 -in "$MNOS_EFI_CERT" -pubkey -noout > "$tmp/efi.pub"
openssl pkey -pubin -in "$MNOS_ISO_PUB" -out "$tmp/iso.pub"
if cmp -s "$tmp/efi.pub" "$tmp/iso.pub"; then fail 'use distinct signing identities'; fi

# Work exclusively with this private snapshot, including during extraction.
cp --reflink=auto -- "$source_iso" "$tmp/input.iso"
(cd "$tmp" && echo "$trusted  input.iso" | sha256sum --check --strict) || fail 'untrusted input'
src=$tmp/source
tree=$tmp/iso
extra=$tmp/extra
mkdir -p "$src" "$tree/live" "$extra/scripts" "$extra/etc/mnos-media"
xorriso -report_about WARNING -osirrox on -indev "$tmp/input.iso" \
    -extract /live "$src/live" -extract /boot/grub/grub.cfg "$src/grub.cfg" \
    -extract /MNOS-BOOT.txt "$src/boot.txt"
printf 'mnOS-unsigned-v1 %s\n' "$arch" | cmp - "$src/boot.txt" || fail 'wrong architecture or old image'
[[ ! -L $src/live && -d $src/live ]] || fail 'invalid live directory'
for file in grub.cfg live/vmlinuz live/initrd.img live/filesystem.squashfs live/filesystem.sha256; do
    [[ -s $src/$file && -f $src/$file && ! -L $src/$file ]] || fail "invalid input $file"
done
[[ $(find "$src/live" -mindepth 1 -maxdepth 1 -printf x) == xxxx ]] || fail 'rebuild without external overlays'
(cd "$src/live" && sha256sum filesystem.squashfs | cmp - filesystem.sha256) || fail 'payload mismatch'
lsinitramfs "$src/live/initrd.img" > "$tmp/initrd-files"
for program in scripts/live usr/bin/busybox; do
    grep -Fxq "$program" "$tmp/initrd-files" || fail "missing initramfs component $program"
done
for module in efivarfs isofs squashfs overlay loop; do
    grep -Eq "/$module[.]ko([.].*)?$" "$tmp/initrd-files" || fail "missing initramfs module $module"
done

# The firmware-signed UKI contains all executable startup input. Its manifest
# commits to the source files. GRUB, external initrds/extensible live-boot
# discovery, network bootstrap and writable overlays are not EFI boot paths.
meta=$extra/etc/mnos-media
printf 'mnOS-sealed-v1 %s\n' "$arch" > "$meta/id"
stat -c %s "$src/live/filesystem.squashfs" > "$meta/size"
cp "$src/live/filesystem.sha256" "$meta/"
(cd "$src" && sha256sum grub.cfg live/{vmlinuz,initrd.img,filesystem.squashfs,filesystem.sha256}) \
    > "$meta/source.sha256"
echo "$trusted  input.iso" >> "$meta/source.sha256"
install -m 755 "$here/mount-live" "$extra/scripts/live"
chmod 755 "$extra" "$extra/scripts" "$extra/etc" "$meta"
# initramfs-tools may prepend CPU microcode. Preserve every original byte
# and append a final, aligned, signed cpio overriding /scripts/live.
cp "$src/live/initrd.img" "$tmp/initrd"
chmod u+w "$tmp/initrd"
truncate -s %4 "$tmp/initrd"
(cd "$extra" && find . -mindepth 1 -print0 | LC_ALL=C sort -z |
    cpio --quiet -o -0 --format=newc --owner=0:0 | gzip -n) >> "$tmp/initrd"
printf 'ID=mnos\nNAME="mnOS verified installer"\nVERSION_ID=1\n' > "$tmp/osrel"
printf '%s\0' "boot=live mnos.install=1 mnos.sealed=1 panic=5 noresume apparmor=1 security=apparmor audit=1 audit_backlog_limit=8192 console=tty0 console=$serial,115200n8" > "$tmp/cmdline"

stub=/usr/lib/systemd/boot/efi/linux$suffix.efi.stub
[[ -s $stub ]] || fail "missing $stub"
dump=${OBJDUMP:-objdump}
copy=${OBJCOPY:-objcopy}
"$dump" -p "$stub" > "$tmp/header"
base=$(awk '$1=="ImageBase" {print $2}' "$tmp/header")
span=$(awk '$1=="SizeOfImage" {print $2}' "$tmp/header")
align=$(awk '$1=="SectionAlignment" {print $2}' "$tmp/header")
[[ $base =~ ^[0-9a-fA-F]+$ && $span =~ ^[0-9a-fA-F]+$ && $align =~ ^[0-9a-fA-F]+$ ]] ||
    fail 'invalid EFI stub'
boundary=$((16#$align))
(( boundary >= 4096 && (boundary & (boundary-1)) == 0 )) || fail 'invalid EFI alignment'
next=$((16#$span))
sections=()
section() {
    local name=$1 file=$2 addr
    next=$(((next+boundary-1)&~(boundary-1)))
    printf -v addr '0x%x' "$((16#$base+next))"
    sections+=(--add-section ".$name=$file" --change-section-vma ".$name=$addr"
               --set-section-flags ".$name=contents,alloc,load,readonly,data")
    next=$((next+$(stat -c %s "$file")))
    ((next < 2147483648)) || fail 'UKI too large'
}
section osrel "$tmp/osrel"
section cmdline "$tmp/cmdline"
section linux "$src/live/vmlinuz"
section initrd "$tmp/initrd"
"$copy" "${sections[@]}" "$stub" "$tmp/unsigned.efi"
sbsign --key "$MNOS_EFI_KEY" --cert "$MNOS_EFI_CERT" --output "$tmp/boot.efi" "$tmp/unsigned.efi"
sbverify --cert "$MNOS_EFI_CERT" "$tmp/boot.efi"
name=BOOT${suffix^^}.EFI
esp=$tmp/esp.img
size=$(( $(stat -c %s "$tmp/boot.efi")/1048576 + 12 ))
truncate -s "${size}M" "$esp"
mkfs.vfat "$esp" >/dev/null
mmd -i "$esp" ::/EFI ::/EFI/BOOT
mcopy -i "$esp" "$tmp/boot.efi" "::/EFI/BOOT/$name"
mcopy -i "$esp" "::/EFI/BOOT/$name" "$tmp/readback.efi"
cmp "$tmp/boot.efi" "$tmp/readback.efi"
cp "$meta/id" "$tree/MNOS-BOOT.txt"
ln "$src/live/filesystem.squashfs" "$tree/live/filesystem.squashfs"
cp "$meta/filesystem.sha256" "$tree/live/"
xorriso -as mkisofs -quiet -r -J -V MNOS_VERIFIED \
    -e --interval:appended_partition_2:all:: -no-emul-boot \
    -append_partition 2 0xef "$esp" -appended_part_as_gpt --protective-msdos-label \
    -o "$tmp/final.iso" "$tree"
openssl dgst -sha256 -sign "$MNOS_ISO_KEY" -out "$tmp/final.sig" "$tmp/final.iso"
openssl dgst -sha256 -verify "$MNOS_ISO_PUB" -signature "$tmp/final.sig" "$tmp/final.iso"
install -m 644 "$tmp/final.iso" "$out"
install -m 644 "$tmp/final.sig" "$out.sig"
(cd "$(dirname "$out")" && sha256sum -- "$(basename "$out")") > "$out.sha256"
chmod 644 "$out.sha256"
echo "VERIFY BEFORE USE: openssl dgst -sha256 -verify TRUSTED.pub -signature $out.sig $out"
