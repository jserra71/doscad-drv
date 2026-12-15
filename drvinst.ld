/* SPDX-FileCopyrightText: 2026 Joaquim Serra
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Developed by Claude Opus 5.5 in high effort mode.
 *
 * DRVINST.COM: code and data from offset 0100h (where DOS loads a .COM
 * file), drvinst.asm's start-up code first. Uninitialised data follows in
 * memory but not in the file; drvinst.asm zeroes bss_start..bss_end.
 */
OUTPUT_ARCH(i386)
SECTIONS
{
    . = 0x100;
    .com : {
        drvinst-asm.o(.start)
        *(.text*)
        *(.rodata*)
        *(.data*)
    }
    . = ALIGN(2);
    bss_start = .;
    .bss : {
        *(.bss*)
        *(COMMON)
    }
    bss_end = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
