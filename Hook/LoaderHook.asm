; Copyright (C) 2026 Hattozo
;
; This file is part of noobWarrior.
;
; noobWarrior is free software; you can redistribute it and/or
; modify it under the terms of the GNU Lesser General Public
; License as published by the Free Software Foundation; either
; version 3 of the License, or (at your option) any later version.
;
; noobWarrior is distributed in the hope that it will be useful,
; but WITHOUT ANY WARRANTY; without even the implied warranty of
; MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
; Lesser General Public License for more details.
;
; You should have received a copy of the GNU Lesser General Public
; License along with noobWarrior; if not, see
; <https://www.gnu.org/licenses/>.
;
; === noobWarrior ===
; File: LoaderHook.asm
; Started by: Hattozo
; Started on: 12/1/2026
; Description: 0.719 Player script-loader entry trampoline.

PUBLIC NoobLoaderTrampoline
EXTERN NoobLoaderRewrite:PROC
EXTERN NoobLoaderResume:QWORD
PUBLIC NoobCodecStubA
PUBLIC NoobCodecStubB
PUBLIC NoobCodecStubC
EXTERN NoobDetourA:PROC
EXTERN NoobDetourB:PROC
EXTERN NoobDetourC:PROC
EXTERN gCapturedR13:QWORD

.CODE

NoobCodecStubA PROC
    mov qword ptr [gCapturedR13], r13
    jmp NoobDetourA
NoobCodecStubA ENDP

NoobCodecStubB PROC
    mov qword ptr [gCapturedR13], r13
    jmp NoobDetourB
NoobCodecStubB ENDP

NoobCodecStubC PROC
    mov qword ptr [gCapturedR13], r13
    jmp NoobDetourC
NoobCodecStubC ENDP

NoobLoaderTrampoline PROC
    pushfq
    push rax
    push rcx
    push rdx
    push r8
    push r9
    push r10
    push r11
    sub rsp, 20h
    call NoobLoaderRewrite
    add rsp, 20h
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    popfq

    mov dword ptr [rsp+20h], r9d
    mov qword ptr [rsp+18h], r8
    mov qword ptr [rsp+08h], rcx

    mov rax, qword ptr [NoobLoaderResume]
    jmp rax
NoobLoaderTrampoline ENDP

END
