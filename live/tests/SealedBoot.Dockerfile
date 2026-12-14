FROM debian:trixie-slim@sha256:a29215f6a35e51e22adffa17f89e9d2ef06214e64a2bad10d765c46aea49f11f
ENV DEBIAN_FRONTEND=noninteractive
RUN set -eu; arch=$(dpkg --print-architecture); \
    case "$arch" in \
        amd64) machine='qemu-system-x86 ovmf' ;; \
        arm64) machine='qemu-system-arm qemu-efi-aarch64' ;; \
        *) exit 2 ;; \
    esac; \
    apt-get update && apt-get install -y --no-install-recommends \
      $machine linux-image-"$arch" grub-efi-"$arch"-bin grub-common \
      busybox-static initramfs-tools live-boot live-boot-initramfs-tools \
      binutils systemd-boot-efi sbsigntool python3-virt-firmware openssl \
      xorriso dosfstools mtools squashfs-tools cpio gzip zstd \
      jq gdisk parted e2fsprogs grub2-common efibootmgr && \
    printf 'efivarfs\n' >> /etc/initramfs-tools/modules && \
    echo COMPRESS=gzip > /etc/initramfs-tools/conf.d/compression && \
    update-initramfs -u -k all && rm -rf /var/lib/apt/lists/*
