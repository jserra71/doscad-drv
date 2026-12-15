; SPDX-FileCopyrightText: 2026 Joaquim Serra
; SPDX-License-Identifier: GPL-3.0-or-later
;
; Developed by Claude Opus 5.5 in high effort mode.
;
; DRVINST.COM start-up code: a .COM file loads at CS:0100h with
; CS = DS = ES = SS, so the C code (drvinst.c, gcc -m16) runs as is.
;  1. Clears the direction flag, zero-extends SP (gcc -m16 code addresses
;     the stack with ESP) and zeroes the uninitialised data.
;  2. Calls main() and ends the program with its return value as the exit
;     code (int 21h AH=4Ch).
; int86 is a copy of the one in doscad.asm.

        bits    16
        global  _start
        global  int86
        extern  main
        extern  bss_start
        extern  bss_end

        section .start progbits alloc exec

_start:
        cld
        movzx   esp, sp
        xor     ebp, ebp
        mov     di, bss_start
        mov     cx, bss_end
        sub     cx, di
        xor     al, al
        rep     stosb
        ; 32-bit near call: gcc -m16 code returns with a 32-bit ret.
        ; (`o32 call` would get a 16-bit displacement from nasm.)
        call    dword main
        mov     ah, 0x4c
        int     0x21

; void int86(struct regs *r): run int 10h or int 21h (r->intno) with the
; registers of r and store the results back (C calling convention, -m16).
; Layout: eax 0, ebx 4, ecx 8, edx 12, esi 16, edi 20, es 24 (word),
; intno 26 (byte), flags 28 (word).
int86:
        push    ebp
        mov     ebp, esp
        pushad
        push    es
        mov     esi, [ebp+8]
        mov     es, [esi+24]
        mov     eax, [esi]
        mov     ebx, [esi+4]
        mov     ecx, [esi+8]
        mov     edx, [esi+12]
        mov     edi, [esi+20]
        cmp     byte [esi+26], 0x21
        mov     esi, [esi+16]
        je      .dos
        int     0x10
        jmp     .back
.dos:
        int     0x21
.back:
        push    esi
        pushf
        mov     esi, [ebp+8]
        pop     word [esi+28]
        pop     dword [esi+16]
        mov     [esi], eax
        mov     [esi+4], ebx
        mov     [esi+8], ecx
        mov     [esi+12], edx
        mov     [esi+20], edi
        mov     [esi+24], es
        pop     es
        popad
        pop     ebp
        db      0x66            ; 32-bit near ret (gcc -m16 calling convention)
        ret
