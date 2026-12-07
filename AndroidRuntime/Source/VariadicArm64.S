/*
 * Copyright (C) 2026 Hattozo
 *
 * This file is part of noobWarrior.
 *
 * noobWarrior is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * noobWarrior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with noobWarrior; if not, see
 * <https://www.gnu.org/licenses/>.
 */
// === noobWarrior ===
// File: VariadicArm64.S
// Started by: Hattozo
// Started on: 12/7/2026
// Description: AAPCS64 variadic entry points for Apple arm64 hosts. Android
//              passes variadic arguments in registers and Apple on the stack,
//              so these spill x0-x7 and q0-q7 into an AAPCS64 va_list and pass
//              a pointer to it in place of the "..." to the implementation.
//              Also setjmp/longjmp and the gate that rewritten svc #0 sites
//              call to emulate Linux system calls.

    .text

.macro AAPCS_VARIADIC name, impl, fixed, vareg
    .globl _\name
    .p2align 2
_\name:
    stp x29, x30, [sp, #-16]!
    mov x29, sp
    sub sp, sp, #224
    stp x0, x1, [sp, #0]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp q0, q1, [sp, #64]
    stp q2, q3, [sp, #96]
    stp q4, q5, [sp, #128]
    stp q6, q7, [sp, #160]
    add x9, x29, #16
    str x9, [sp, #192]
    add x9, sp, #64
    str x9, [sp, #200]
    add x9, sp, #192
    str x9, [sp, #208]
    mov w9, #(\fixed * 8 - 64)
    str w9, [sp, #216]
    mov w9, #-128
    str w9, [sp, #220]
    add \vareg, sp, #192
    bl _\impl
    mov sp, x29
    ldp x29, x30, [sp], #16
    ret
.endm

AAPCS_VARIADIC bionic_printf_entry, bionic_vprintf_impl, 1, x1
AAPCS_VARIADIC bionic_fprintf_entry, bionic_vfprintf_impl, 2, x2
AAPCS_VARIADIC bionic_snprintf_entry, bionic_vsnprintf_impl, 3, x3
AAPCS_VARIADIC bionic_sprintf_entry, bionic_vsprintf_impl, 2, x2
AAPCS_VARIADIC bionic_asprintf_entry, bionic_vasprintf_impl, 2, x2
AAPCS_VARIADIC bionic_sscanf_entry, bionic_vsscanf_impl, 2, x2
AAPCS_VARIADIC bionic_fscanf_entry, bionic_vfscanf_impl, 2, x2
AAPCS_VARIADIC bionic_open_entry, bionic_open_impl, 2, x2
AAPCS_VARIADIC bionic_openat_entry, bionic_openat_impl, 3, x3
AAPCS_VARIADIC bionic_fcntl_entry, bionic_fcntl_impl, 2, x2
AAPCS_VARIADIC bionic_ioctl_entry, bionic_ioctl_impl, 2, x2
AAPCS_VARIADIC bionic_syscall_entry, bionic_syscall_impl, 1, x1
AAPCS_VARIADIC bionic_prctl_entry, bionic_prctl_impl, 1, x1
AAPCS_VARIADIC bionic_android_log_print_entry, bionic_android_log_vprint_impl, 3, x3
AAPCS_VARIADIC bionic_android_log_assert_entry, bionic_android_log_assert_impl, 3, x3

AAPCS_VARIADIC nw_jni_call_int_entry, NwJniCallIntV, 3, x3
AAPCS_VARIADIC nw_jni_call_float_entry, NwJniCallFloatV, 3, x3
AAPCS_VARIADIC nw_jni_call_double_entry, NwJniCallDoubleV, 3, x3
AAPCS_VARIADIC nw_jni_callnv_int_entry, NwJniCallNonvirtualIntV, 4, x4
AAPCS_VARIADIC nw_jni_callnv_float_entry, NwJniCallNonvirtualFloatV, 4, x4
AAPCS_VARIADIC nw_jni_callnv_double_entry, NwJniCallNonvirtualDoubleV, 4, x4
AAPCS_VARIADIC nw_jni_callstatic_int_entry, NwJniCallStaticIntV, 3, x3
AAPCS_VARIADIC nw_jni_callstatic_float_entry, NwJniCallStaticFloatV, 3, x3
AAPCS_VARIADIC nw_jni_callstatic_double_entry, NwJniCallStaticDoubleV, 3, x3
AAPCS_VARIADIC nw_jni_newobject_entry, NwJniNewObjectV, 3, x3

    .globl _bionic_setjmp
    .p2align 2
_bionic_setjmp:
    stp x19, x20, [x0, #0]
    stp x21, x22, [x0, #16]
    stp x23, x24, [x0, #32]
    stp x25, x26, [x0, #48]
    stp x27, x28, [x0, #64]
    stp x29, x30, [x0, #80]
    mov x9, sp
    str x9, [x0, #96]
    stp d8, d9, [x0, #104]
    stp d10, d11, [x0, #120]
    stp d12, d13, [x0, #136]
    stp d14, d15, [x0, #152]
    mov x0, #0
    ret

    .globl _bionic_longjmp
    .p2align 2
_bionic_longjmp:
    ldp x19, x20, [x0, #0]
    ldp x21, x22, [x0, #16]
    ldp x23, x24, [x0, #32]
    ldp x25, x26, [x0, #48]
    ldp x27, x28, [x0, #64]
    ldp x29, x30, [x0, #80]
    ldr x9, [x0, #96]
    mov sp, x9
    ldp d8, d9, [x0, #104]
    ldp d10, d11, [x0, #120]
    ldp d12, d13, [x0, #136]
    ldp d14, d15, [x0, #152]
    cmp w1, #0
    csinc w0, w1, wzr, ne
    ret

    .globl _NwSyscallGate
    .p2align 2
_NwSyscallGate:
    stp x29, x30, [sp, #-16]!
    mov x29, sp
    sub sp, sp, #528
    stp x1, x2, [sp, #0]
    stp x3, x4, [sp, #16]
    stp x5, x6, [sp, #32]
    stp x7, x8, [sp, #48]
    stp x9, x10, [sp, #64]
    stp x11, x12, [sp, #80]
    stp x13, x14, [sp, #96]
    stp x15, x17, [sp, #112]
    stp q0, q1, [sp, #128]
    stp q2, q3, [sp, #160]
    stp q4, q5, [sp, #192]
    stp q6, q7, [sp, #224]
    stp q16, q17, [sp, #256]
    stp q18, q19, [sp, #288]
    stp q20, q21, [sp, #320]
    stp q22, q23, [sp, #352]
    stp q24, q25, [sp, #384]
    stp q26, q27, [sp, #416]
    stp q28, q29, [sp, #448]
    stp q30, q31, [sp, #480]
    mrs x9, nzcv
    str x9, [sp, #512]
    mov x6, x8
    bl _NwEmulateSyscall
    ldr x9, [sp, #512]
    msr nzcv, x9
    ldp x1, x2, [sp, #0]
    ldp x3, x4, [sp, #16]
    ldp x5, x6, [sp, #32]
    ldp x7, x8, [sp, #48]
    ldp x9, x10, [sp, #64]
    ldp x11, x12, [sp, #80]
    ldp x13, x14, [sp, #96]
    ldp x15, x17, [sp, #112]
    ldp q0, q1, [sp, #128]
    ldp q2, q3, [sp, #160]
    ldp q4, q5, [sp, #192]
    ldp q6, q7, [sp, #224]
    ldp q16, q17, [sp, #256]
    ldp q18, q19, [sp, #288]
    ldp q20, q21, [sp, #320]
    ldp q22, q23, [sp, #352]
    ldp q24, q25, [sp, #384]
    ldp q26, q27, [sp, #416]
    ldp q28, q29, [sp, #448]
    ldp q30, q31, [sp, #480]
    mov sp, x29
    ldp x29, x30, [sp], #16
    ret
