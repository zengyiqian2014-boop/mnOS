#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# This test writes only to private files and to a throwaway firmware NVRAM.
set -euo pipefail
export LC_ALL=C
umask 077
here=$(cd "$(dirname "$0")/.." && pwd)
arch=${1:-$(dpkg --print-architecture)}
work=$(mktemp -d)
keys=$(mktemp -d /dev/shm/mnos-fixture.XXXXXXXX)
trap 'rm -rf "$work" "$keys"' EXIT
cd "$work"
# Exercise the same post-overlay step used by both image builders. Start with
# non-executable files, even when the source checkout preserves execute bits.
mkdir -p layout/{bin,usr/lib/mnos,usr/share/mnos,etc/lightdm/lightdm.conf.d}
install -m755 /usr/bin/busybox layout/bin/busybox
for name in sh chmod sed rm; do ln -s busybox "layout/bin/$name"; done
printf 'user-session=mnos\n' > layout/etc/lightdm/lightdm.conf.d/qa.conf
touch layout/usr/lib/mnos/installer
for edition in full lite; do
    install -m644 "$here"/overlay/usr/lib/mnos/* layout/usr/lib/mnos/
    chmod 644 layout/usr/lib/mnos/installer
    chroot layout /bin/sh /usr/lib/mnos/apply-flavor "$edition"
    test "$(cat layout/usr/share/mnos/flavor)" = "$edition"
    for file in installer start-installer install-system installer-session account-preflight verify-install-media; do
        test "$(stat -c %a "layout/usr/lib/mnos/$file")" = 755
    done
    echo "INSTALLER FILES PASS $edition normalized overlay"
done
case "$arch" in
    amd64)
        target=x86_64-efi
        template=/usr/share/OVMF/OVMF_VARS_4M.fd
        firmware=/usr/share/OVMF/OVMF_CODE_4M.secboot.fd
        qemu=(qemu-system-x86_64 -machine 'q35,smm=on' -global 'driver=cfi.pflash01,property=secure,value=on')
        ;;
    arm64)
        target=arm64-efi
        template=/usr/share/AAVMF/AAVMF_VARS.fd
        firmware=/usr/share/AAVMF/AAVMF_CODE.secboot.fd
        qemu=(qemu-system-aarch64 -machine 'virt,gic-version=3')
        ;;
    *) exit 2 ;;
esac
export MNOS_EFI_CERT=$keys/db.crt MNOS_EFI_KEY=$keys/db.key MNOS_ISO_PUB=$keys/iso.pub MNOS_ISO_KEY=$keys/iso.key
openssl req -x509 -newkey rsa:2048 -nodes -sha256 -days 1 -subj /CN=temporary-firmware-test/ \
    -keyout "$MNOS_EFI_KEY" -out "$MNOS_EFI_CERT" 2>/dev/null
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out "$MNOS_ISO_KEY" 2>/dev/null
openssl pkey -in "$MNOS_ISO_KEY" -pubout -out "$MNOS_ISO_PUB"
virt-fw-vars -i "$template" -o enrolled.fd --enroll-cert "$MNOS_EFI_CERT" --no-microsoft \
    --add-db 22c99100-f390-46eb-b8b6-b9b98aab4234 "$MNOS_EFI_CERT" --secure-boot
mkdir -p input/{live,boot/grub} rootfs/{bin,sbin,usr/lib/mnos,proc,sys,dev,run,root,tmp,etc}
cp "${TEST_BUSYBOX:-/usr/bin/busybox}" rootfs/bin/
for name in sh cat grep cmp sha256sum; do ln -s busybox "rootfs/bin/$name"; done
cp -p layout/usr/lib/mnos/verify-install-media rootfs/usr/lib/mnos/
cat >rootfs/sbin/init <<'INIT'
#!/bin/sh
export PATH=/bin
echo 'MNOS TEST INIT' > /dev/console
if [ -s /run/live/mnos-sealed.sha256 ] &&
    ! busybox touch /run/live/medium/modified 2>/dev/null &&
    /usr/lib/mnos/verify-install-media; then
    echo 'MNOS TEST VERIFIED ROOT PASS' > /dev/console
    echo invalid > /run/live/mnos-sealed.sha256
    if ! /usr/lib/mnos/verify-install-media; then
        echo 'MNOS TEST BACKEND RECHECK PASS' > /dev/console
    fi
fi
busybox poweroff -f
while :; do busybox sleep 10; done
INIT
chmod 755 rootfs/sbin/init
mksquashfs rootfs input/live/filesystem.squashfs -noappend -no-progress -all-root -processors 2 >/dev/null
(cd input/live && sha256sum filesystem.squashfs >filesystem.sha256)
version=$(linux-version list | sort -V | tail -1)
cp "${TEST_INITRD:-/boot/initrd.img-$version}" input/live/initrd.img
cp "${TEST_KERNEL:-/boot/vmlinuz-$version}" input/live/vmlinuz
cp -a "/usr/lib/grub/$target" input/boot/grub/
printf 'search --file --set=root /live/filesystem.squashfs\nset prefix=($root)/boot/grub\nconfigfile $prefix/grub.cfg\n' > early.cfg
cat > input/boot/grub/grub.cfg <<'GRUB'
echo 'MNOS ORDINARY UEFI PASS'
sleep 1
halt
GRUB
bash "$here/secure-media/ordinary-efi.sh" "$arch" input ordinary.img early.cfg
xorriso -as mkisofs -quiet -r -J -V MNOS_TEST \
    -e --interval:appended_partition_2:all:: -no-emul-boot \
    -append_partition 2 0xef ordinary.img -appended_part_as_gpt --protective-msdos-label \
    -o original.iso input
seal() { bash "$here/secure-media/seal.sh" "$arch" original.iso "$1" "$2"; }
if seal "$(printf '0%.0s' {1..64})" rejected.iso >/dev/null 2>&1 || [[ -e rejected.iso ]]; then
    echo 'Unauthenticated input accepted' >&2; exit 1
fi
seal "$(sha256sum original.iso | cut -d' ' -f1)" sealed.iso
sha256sum --check --strict sealed.iso.sha256
if bash "$here/patch-installer-display.sh" sealed.iso "$arch" > patch.log 2>&1; then
    echo 'Sealed medium accepted mutable display overlay' >&2; exit 1
fi
grep -Fq 'cannot be remastered' patch.log
openssl dgst -sha256 -verify "$MNOS_ISO_PUB" -signature sealed.iso.sig sealed.iso

# Build same-length negative fixtures from the disposable test data only.
mkdir changed
cp input/live/filesystem.squashfs changed/
bytes=$(stat -c %s changed/filesystem.squashfs)
printf B | dd of=changed/filesystem.squashfs bs=1 seek=$((bytes-1)) conv=notrunc status=none
(cd changed && sha256sum filesystem.squashfs >filesystem.sha256)
if cmp -s changed/filesystem.sha256 input/live/filesystem.sha256; then exit 1; fi
remaster() {
    local out=$1
    shift
    xorriso -report_about FAILURE -indev sealed.iso -outdev "$out" -boot_image any replay -joliet on "$@"
    if openssl dgst -sha256 -verify "$MNOS_ISO_PUB" -signature sealed.iso.sig "$out" > /dev/null 2>&1; then
        echo "Detached signature accepted changed image $out" >&2; exit 1
    fi
}
remaster changed.iso -map changed/filesystem.squashfs /live/filesystem.squashfs \
    -map changed/filesystem.sha256 /live/filesystem.sha256
remaster extra.iso -map changed/filesystem.squashfs /live/extra.squashfs
boot() {
    local name=$1 image=$2 vars=$3 expected=$4 status=0
    local -a drive
    if [[ $arch == amd64 ]]; then drive=(-boot d -cdrom "$image")
    else drive=(-device 'virtio-blk-pci,drive=media,bootindex=1' -drive "id=media,file=$image,format=raw,readonly=on,if=none"); fi
    cp "$vars" test.fd
    timeout 160 "${qemu[@]}" -accel tcg -cpu max -smp 2 -m 2048 -nic none -no-reboot \
        -display none -serial "file:$name.log" -monitor none \
        -drive "if=pflash,format=raw,unit=0,file=$firmware,readonly=on" \
        -drive if=pflash,format=raw,unit=1,file=test.fd "${drive[@]}" || status=$?
    if [[ $status != 0 ]] || ! grep -Fq "$expected" "$name.log"; then
        tail -c 1200 "$name.log" >&2
        echo "$arch/$name failed, expected $expected (QEMU exit $status)" >&2; exit 1
    fi
    case "$name" in
        valid)
            grep -Fq 'MNOS TEST VERIFIED ROOT PASS' "$name.log"
            grep -Fq 'MNOS MEDIA VERIFIED' "$name.log" ;;
        ordinary) ;;
        *)
            if grep -Eq 'MNOS TEST INIT|MNOS MEDIA VERIFIED' "$name.log"; then
                echo "Unexpected execution of $name" >&2; exit 1
            fi ;;
    esac
    echo "MEDIA PASS $arch $name ($expected)"
}
boot valid sealed.iso enrolled.fd 'MNOS TEST BACKEND RECHECK PASS'
boot rewritten changed.iso enrolled.fd 'MNOS MEDIA REJECTED (digest)'
boot extra extra.iso enrolled.fd 'MNOS MEDIA REJECTED (extra)'
boot unenforced sealed.iso "$template" 'MNOS MEDIA REJECTED (SecureBoot)'
boot ordinary original.iso "$template" 'MNOS ORDINARY UEFI PASS'
