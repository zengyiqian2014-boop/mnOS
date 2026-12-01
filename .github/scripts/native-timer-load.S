/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Diagnostic only: keep the real interpreter busy without a Linux rootfs. */
.section .text
.option nopic
.option norvc
.global _start
_start:
    la t1, message
    li a7, 1
1:
    lbu a0, 0(t1)
    beqz a0, 2f
    ecall
    addi t1, t1, 1
    j 1b
2:
    li t0, 0x6000
    csrs sstatus, t0
    lui t0, 0x40000
    slli t0, t0, 32
    fmv.d.x f1, t0
3:
    .rept 32
    fsqrt.d f0, f1
    .endr
    j 3b
message:
    .asciz "MNOS_TIMER_LOAD_READY\n"
