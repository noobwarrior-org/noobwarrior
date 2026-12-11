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
// File: Variadic.S
// Started by: Hattozo
// Started on: 12/1/2026
// Description: System V variadic entry points. Clang cannot va_start inside a
//              sysv_abi function on Windows, so these spill the argument
//              registers into a System V va_list and pass a pointer to it in
//              place of the "..." to a sysv_abi implementation.

    .intel_syntax noprefix
    .text

.macro SYSV_VARIADIC name, impl, fixed, vareg
    .globl \name
#ifdef _WIN32
    .def \name
    .scl 2
    .type 32
    .endef
#endif
    .p2align 4
\name:
    push rbp
    mov rbp, rsp
    sub rsp, 208
    mov [rsp + 0], rdi
    mov [rsp + 8], rsi
    mov [rsp + 16], rdx
    mov [rsp + 24], rcx
    mov [rsp + 32], r8
    mov [rsp + 40], r9
    movaps [rsp + 48], xmm0
    movaps [rsp + 64], xmm1
    movaps [rsp + 80], xmm2
    movaps [rsp + 96], xmm3
    movaps [rsp + 112], xmm4
    movaps [rsp + 128], xmm5
    movaps [rsp + 144], xmm6
    movaps [rsp + 160], xmm7
    mov dword ptr [rsp + 176], \fixed * 8
    mov dword ptr [rsp + 180], 48
    lea rax, [rbp + 16]
    mov [rsp + 184], rax
    mov rax, rsp
    mov [rsp + 192], rax
    lea \vareg, [rsp + 176]
    call \impl
    leave
    ret
.endm

SYSV_VARIADIC bionic_printf_entry, bionic_vprintf_impl, 1, rsi
SYSV_VARIADIC bionic_fprintf_entry, bionic_vfprintf_impl, 2, rdx
SYSV_VARIADIC bionic_snprintf_entry, bionic_vsnprintf_impl, 3, rcx
SYSV_VARIADIC bionic_sprintf_entry, bionic_vsprintf_impl, 2, rdx
SYSV_VARIADIC bionic_asprintf_entry, bionic_vasprintf_impl, 2, rdx
SYSV_VARIADIC bionic_sscanf_entry, bionic_vsscanf_impl, 2, rdx
SYSV_VARIADIC bionic_fscanf_entry, bionic_vfscanf_impl, 2, rdx
SYSV_VARIADIC bionic_open_entry, bionic_open_impl, 2, rdx
SYSV_VARIADIC bionic_openat_entry, bionic_openat_impl, 3, rcx
SYSV_VARIADIC bionic_fcntl_entry, bionic_fcntl_impl, 2, rdx
SYSV_VARIADIC bionic_ioctl_entry, bionic_ioctl_impl, 2, rdx
SYSV_VARIADIC bionic_syscall_entry, bionic_syscall_impl, 1, rsi
SYSV_VARIADIC bionic_prctl_entry, bionic_prctl_impl, 1, rsi
SYSV_VARIADIC bionic_android_log_print_entry, bionic_android_log_vprint_impl, 3, rcx
SYSV_VARIADIC bionic_android_log_assert_entry, bionic_android_log_assert_impl, 3, rcx

SYSV_VARIADIC nw_jni_call_int_entry, NwJniCallIntV, 3, rcx
SYSV_VARIADIC nw_jni_call_float_entry, NwJniCallFloatV, 3, rcx
SYSV_VARIADIC nw_jni_call_double_entry, NwJniCallDoubleV, 3, rcx
SYSV_VARIADIC nw_jni_callnv_int_entry, NwJniCallNonvirtualIntV, 4, r8
SYSV_VARIADIC nw_jni_callnv_float_entry, NwJniCallNonvirtualFloatV, 4, r8
SYSV_VARIADIC nw_jni_callnv_double_entry, NwJniCallNonvirtualDoubleV, 4, r8
SYSV_VARIADIC nw_jni_callstatic_int_entry, NwJniCallStaticIntV, 3, rcx
SYSV_VARIADIC nw_jni_callstatic_float_entry, NwJniCallStaticFloatV, 3, rcx
SYSV_VARIADIC nw_jni_callstatic_double_entry, NwJniCallStaticDoubleV, 3, rcx
SYSV_VARIADIC nw_jni_newobject_entry, NwJniNewObjectV, 3, rcx

    .globl bionic_setjmp
#ifdef _WIN32
    .def bionic_setjmp
    .scl 2
    .type 32
    .endef
#endif
    .p2align 4
bionic_setjmp:
    mov [rdi + 0], rbx
    mov [rdi + 8], rbp
    mov [rdi + 16], r12
    mov [rdi + 24], r13
    mov [rdi + 32], r14
    mov [rdi + 40], r15
    lea rdx, [rsp + 8]
    mov [rdi + 48], rdx
    mov rdx, [rsp]
    mov [rdi + 56], rdx
    xor eax, eax
    ret

    .globl bionic_longjmp
#ifdef _WIN32
    .def bionic_longjmp
    .scl 2
    .type 32
    .endef
#endif
    .p2align 4
bionic_longjmp:
    mov eax, esi
    test eax, eax
    jnz 1f
    mov eax, 1
1:
    mov rbx, [rdi + 0]
    mov rbp, [rdi + 8]
    mov r12, [rdi + 16]
    mov r13, [rdi + 24]
    mov r14, [rdi + 32]
    mov r15, [rdi + 40]
    mov rsp, [rdi + 48]
    jmp qword ptr [rdi + 56]

#ifdef __linux__
.section .note.GNU-stack,"",@progbits
#endif
