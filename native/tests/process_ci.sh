#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
make -j4 all user-programs host-tools
make -f arch/arm64/Makefile -j4 all user-programs build/arm64/BOOTAA64-TEST.EFI
bash tests/kernel_protections.sh amd64-elf
bash tests/kernel_protections.sh arm64-elf
# Use the freestanding ELF files here. The sanitizer suite below tests a
# separate, instrumented build with guard pages and libc as an oracle.
memflags=(-std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin
          -fno-pie -fno-stack-protector -mgeneral-regs-only -c tests/memory_objects.c)
clang-19 --target=x86_64-none-elf "${memflags[@]}" -mno-red-zone -o build/memory-amd64.o
clang-19 --target=aarch64-none-elf "${memflags[@]}" -mstrict-align -o build/memory-arm64.o
ld.lld-19 -m elf_x86_64 -e _start --gc-sections -static build/memory-amd64.o build/src/string.o -o build/memory-amd64
ld.lld-19 -m aarch64elf -e _start --gc-sections -static build/memory-arm64.o build/arm64/elf/src/string.o -o build/memory-arm64
build/memory-amd64
qemu-aarch64 build/memory-arm64
echo 'NATIVE MEMORY OBJECTS PASS amd64 and arm64, 10240 cases each'
make host-tests | tee build/process-host-tests.log
OUT="$PWD/build" sh pack.sh demo
OUT="$PWD/build" sh pack.sh test
sh arch/arm64/pack.sh demo
sh arch/arm64/pack.sh test
bash tests/exec_boot.sh | tee build/process-boot-tests.log
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/serial_vm.cpp -o build/serial-vm
build/serial-vm build
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/random_vm.cpp -o build/random-vm
build/random-vm build build/random-validation
c++ -std=c++17 -O2 -Wall -Wextra -Werror tests/process_vm.cpp -o build/process-vm
build/process-vm build x86_64
build/process-vm build arm64
