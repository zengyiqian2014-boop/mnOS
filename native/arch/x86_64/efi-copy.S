/* SPDX-License-Identifier: GPL-3.0-or-later
 * Position-independent handoff, copied outside the fixed kernel range. No
 * firmware call, old stack or old page table is used while replacing the EFI
 * image. RDI points to the validated efi_copy_handoff. */
.text
.balign 16
.global efi_copy_start, efi_copy_end
efi_copy_start:
    cli
    cld
    mov %rdi, %rbx
    mov %cr4, %rax
    and $-129, %rax
    mov %rax, %cr4
    mov 16(%rbx), %rax
    mov %rax, %cr3
    mov 8(%rbx), %rsp
    mov 24(%rbx), %rdi
    mov 32(%rbx), %rcx
    xor %eax, %eax
    rep stosb
    mov 40(%rbx), %r8
    lea 64(%rbx), %rdx
1:
    mov (%rdx), %rsi
    mov 8(%rdx), %rdi
    mov 16(%rdx), %rcx
    rep movsb
    add $24, %rdx
    dec %r8
    jnz 1b
    mov (%rbx), %rdi
    mov 48(%rbx), %rax
    jmp *%rax
efi_copy_end:
