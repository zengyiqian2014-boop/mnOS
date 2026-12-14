#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
cd "$(dirname "$0")"
# Also catch a missing manifest entry. Do not read paths from the manifest.
actual=$(sha256sum monocypher/monocypher.c monocypher/monocypher.h monocypher/LICENCE.md \
    qrcodegen/qrcodegen.c qrcodegen/qrcodegen.h)
printf '%s\n' "$actual" | diff -u SHA256SUMS -
echo "Native dependency hashes match (Monocypher 4.0.3 and QR Code Generator 1.8.0)"
