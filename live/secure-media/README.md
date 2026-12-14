# UEFI installer verification

Ordinary mnOS Linux installers use unsigned GRUB for BIOS/UEFI compatibility.
Their checksum detects transfer errors. For deployments that require
authenticated installation, an administrator creates a separate UEFI image
from an approved build. The standalone mnOS kernel has its own boot path.

## Who must be trusted

The administrator approves the exact source ISO digest and the signer. Obtain
that SHA-256 value through an authenticated release process or from a reviewed
local build. Reading a checksum from untrusted media cannot establish origin.
Protect the EFI signing key on an isolated station. Use a separate key to sign
the complete ISO. Keep both keys outside the repository, Docker context,
build runners and distribution directories.

Provision the **public** EFI certificate in the machines' UEFI signature
database through their documented firmware administration process. Keep
Secure Boot enforced, Setup Mode off and revocations current. A deployment
requiring an exclusive boot policy must restrict other trusted loaders and
protect firmware settings. Keep recovery material available. This project
does not enroll a key or change firmware settings on a user's computer.

## Prepare an image on the trusted station

Use a native Debian 13 host of the target architecture with
`systemd-boot-efi sbsigntool binutils openssl initramfs-tools-core cpio gzip
dosfstools mtools xorriso`. Use a private temporary directory with space for
the input, extracted files, and output. Start with an ordinary image produced
by `live/build.sh` at this revision. Rebuild any changes from reviewed source.
Sealing rejects old boot formats and additional live filesystem layers.

```sh
export MNOS_EFI_KEY=/secure/uefi-signing.key
export MNOS_EFI_CERT=/secure/uefi-signing.crt
export MNOS_ISO_KEY=/secure/iso-signing.key
export MNOS_ISO_PUB=/secure/iso-signing.pub
bash live/secure-media/seal.sh amd64 approved.iso "$APPROVED_SHA256" verified-amd64.iso
```

Use `arm64` and a separate ARM64 input on an ARM64 station. The signing
keys must be owned by the signer with permissions 0400 or 0600. The command
uses PEM files, reads back the EFI executable, checks both signatures and
refuses to replace an existing output. The public ISO verification key must
be distributed through an authenticated independent channel. Publish
`*.iso`, `*.iso.sig` and `*.iso.sha256` together after testing.

Users should check the entire ISO **before** writing it to a spare USB drive.

```sh
openssl dgst -sha256 -verify /trusted/iso-signing.pub \
  -signature verified-amd64.iso.sig verified-amd64.iso
```

Proceed only on a successful exit with `Verified OK`. Use a raw image writer
that preserves the appended EFI partition.

## What boots

The only EFI path is an owner-signed unified kernel image (UKI). It contains
the kernel, fixed installer command line, final initramfs, accepted payload
length, SHA-256 manifest and input provenance. GRUB configuration and the
input initrd are recorded by digest. Neither is separately loaded from
removable media. The image has no BIOS entry, external overlay mechanism or
interactive boot editor. It requires enough free RAM to hold the compressed
filesystem in addition to the running desktop and installer.

The signed early boot script requires Secure Boot and rejects Setup Mode.
It leaves the source device mounted and copies exactly one compressed
filesystem to a bounded tmpfs. It hashes the copy against the embedded
manifest, checks media metadata, remounts the copy read-only and only then
mounts SquashFS. Failed verification powers down without a rescue shell.
The installer rechecks the same read-only payload before partitioning.
The detached signature covers even ISO metadata that the loader ignores.

This policy protects the installer. Installed Linux systems continue to use
their own Debian boot path and may require additional firmware trust.
It does not implement installed-disk integrity, rollback prevention, native
kernel Secure Boot, or physical protection against firmware changes. Reissue
images after a signing-key change and distribute the new public trust material
independently. Previously downloaded ISOs remain unchanged.

## Regression tests

```sh
docker build -t mnos-media-tests - < live/tests/SealedBoot.Dockerfile
docker run --rm --network none --init --memory=4g \
  -v "$PWD/live:/source:ro" mnos-media-tests bash /source/tests/sealed-boot.sh
```

The test uses ephemeral keys in tmpfs, disposable OVMF/AAVMF variable files,
a real Debian kernel and a small test root. It checks normal startup,
changed data with a recomputed adjacent checksum, an added filesystem,
disabled enforcement, the installer's second verification and ordinary
unsigned UEFI boot. No host device or real firmware is enrolled. These
fixtures do not establish support for a particular physical motherboard.
