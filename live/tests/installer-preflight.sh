#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Disposable root without any block devices. Never invoke --install.
set -euo pipefail
[[ ${MNOS_PREFLIGHT_CONTAINER:-} == 1 && -f /.dockerenv && $EUID == 0 ]]
root=/usr/lib/mnos
[[ ! -e $root && ! -e /usr/share/mnos && ! -e /run/live ]]
mkdir -p "$root" /usr/share/mnos /etc/lightdm/lightdm.conf.d
cp /source/overlay/etc/lightdm/lightdm.conf.d/50-mnos.conf /etc/lightdm/lightdm.conf.d/
for variant in full lite; do
    install -m644 /source/overlay/usr/lib/mnos/* "$root/"
    install -m644 /dev/null "$root/installer"
    sh "$root/apply-flavor" "$variant"
    "$root/install-system" --check-environment
    chmod 644 "$root/verify-install-media"
    if "$root/install-system" --check-environment 2> /tmp/check.log; then exit 1; fi
    grep -Fq 'media verifier is missing or not executable' /tmp/check.log
    echo "PREFLIGHT PASS $variant complete prerequisites, non-executable verifier rejected"
done
