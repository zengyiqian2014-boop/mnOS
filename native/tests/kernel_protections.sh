#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Check emitted code as well as compiler flags, including the EFI cookie ABI.
set -euo pipefail
cd "$(dirname "$0")/.."
fail() { echo "Native kernel protection check failed: $*" >&2; exit 1; }
case "${1:-}" in
    amd64)    objects=build/src; suffix=o; image=build/desktop/kernel-x86_64.elf ;;
    arm64)    objects=build/arm64/pe/src; suffix=obj; image=build/arm64/BOOTAA64.EFI ;;
    arm64-secure) objects=build/arm64/pe/src; suffix=obj; image=build/arm64/BOOTAA64-SECURE.EFI ;;
    arm64-elf) objects=build/arm64/elf/src; suffix=o; image=build/arm64/mnos.elf ;;
    amd64-elf) objects=build/src; suffix=o; image=build/mnos.elf ;;
    *) fail 'expected amd64, arm64, arm64-secure, amd64-elf or arm64-elf' ;;
esac
test -s "$image" || fail "missing $image"
if [[ $suffix == obj ]]; then
    guard=__security_cookie
    check=__security_check_cookie
    symbols=$(awk '$1 ~ /^[0-9a-fA-F]+:[0-9a-fA-F]+$/ {print $2}' "$image.map")
    grep -Eq '[[:space:]]__security_cookie[[:space:]]+[0-9a-fA-F]+000[[:space:]]' "$image.map" ||
        fail "$image cookie alignment"
else
    guard=__stack_chk_guard
    check=__stack_chk_fail
    table=$(llvm-nm-19 --defined-only --print-size "$image")
    grep -Eq '^[0-9a-fA-F]+000 0*1000 D __stack_chk_guard$' <<<"$table" ||
        fail "$image guard size or alignment"
    symbols=$(awk '{print $4}' <<<"$table")
fi
for unit in auth password factor files file_api mnfs process ui; do
    refs=$(llvm-nm-19 --undefined-only "$objects/$unit.$suffix" | awk '{print $2}')
    for symbol in "$guard" "$check"; do
        grep -Fxq "$symbol" <<<"$refs" || fail "$objects/$unit.$suffix missing $symbol"
    done
done
for symbol in "$guard" "$check" stack_guard_init memory_seal_stack_guard; do
    grep -Fxq "$symbol" <<<"$symbols" || fail "$image missing $symbol"
done
if grep -Eq '^crypto_(eddsa|ed25519|x25519|argon2)' <<<"$symbols"; then
    fail "$image retains unused cryptographic algorithms"
fi
# Interrupts do not save user vector state. Keep the two hot paths integer-only
# and catch optimization passes turning a copy/fill loop into a recursive call.
code=$(llvm-objdump-19 --no-show-raw-insn --disassemble-symbols=memcpy,memset "$objects/string.$suffix")
for symbol in memcpy memset; do
    grep -Fq "<$symbol>:" <<<"$code" || fail "$image missing $symbol"
done
if grep -Eq '(%(xmm|ymm|zmm|mm)|[[:space:]](v|q|d|s)[0-9]+[.,[:space:]]|[[:space:]](callq?|bl|blr)[[:space:]])' <<<"$code"; then
    fail "$image unexpected SIMD register or call in memcpy/memset"
fi
echo "NATIVE PROTECTION PASS $1: protected kernel objects, aligned guard, seal and failure handler, unused signing code removed"
