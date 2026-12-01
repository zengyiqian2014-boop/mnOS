#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Regression-only payload, never part of a published ISO. Force firmware's PE
# placement to overlap the fixed ELF range on a 2 GiB machine.
set -euo pipefail
cd -- "$(dirname "$0")/.."
mkdir -p build
work=$(mktemp -d "$PWD/build/efi-large.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
make -j4 GUEST=0 build/desktop/kernel-x86_64.elf
printf '%s\n' '.section .rodata.efi_regression,"a"' '.balign 4096' '.fill 805306368,1,167' > "$work/padding.S"
cc -c "$work/padding.S" -o "$work/padding.o"
cat > "$work/Makefile" <<'EOF'
efi-large-test-kernel: $(OBJECTS)
	$(LD) -nostdlib -z max-page-size=0x1000 --defsym=native_efi_link=1 -e efi_kernel_entry -T linker.ld -o $(TEST_KERNEL) $(OBJECTS) $(TEST_PADDING)
EOF
make -s -f Makefile -f "$work/Makefile" GUEST=0 TEST_KERNEL="$work/kernel.elf" TEST_PADDING="$work/padding.o" efi-large-test-kernel
printf '.section .rdata,"dr"\n.balign 16\n.global kernel_payload,kernel_payload_end\nkernel_payload:\n.incbin "%s"\nkernel_payload_end:\n' "$work/kernel.elf" > "$work/payload.S"
flags=(-O2 -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe -fshort-wchar -mgeneral-regs-only -Wall -Wextra -Werror -Wno-misleading-indentation -Iarch/arm64/freestanding -Iinclude)
clang-19 --target=x86_64-unknown-windows "${flags[@]}" -c arch/x86_64/efi.c -o "$work/loader.obj"
clang-19 --target=x86_64-unknown-windows "${flags[@]}" -c src/string.c -o "$work/string.obj"
clang-19 --target=x86_64-unknown-windows -c arch/x86_64/efi-copy.S -o "$work/copy.obj"
clang-19 --target=x86_64-unknown-windows -c "$work/payload.S" -o "$work/payload.obj"
mkdir "$work/amd64"
lld-link-19 /subsystem:efi_application /entry:efi_main /nodefaultlib /machine:x64 \
    "/out:$work/amd64/BOOTX64.EFI" "$work/loader.obj" "$work/string.obj" "$work/copy.obj" "$work/payload.obj"
# Keep disk use bounded before the VM fixture creates its EFI partition.
rm -- "$work/padding.o" "$work/kernel.elf" "$work/payload.obj"
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/firmware_vm.cpp -o "$work/firmware-vm"
mkdir -p build/efi-large-evidence
MNOS_EXPECT_DEFERRED=1 "$work/firmware-vm" "$work" build/efi-large-evidence
printf 'EFI LARGE PAYLOAD PASS: deferred copy on 2 GiB, original GUI/accounts, TPM entropy and missing-entropy refusal\n'
