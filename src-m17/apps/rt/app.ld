/* IC-705 Mods -- Modified firmware by SP8RPA
 * Copyright (C) 2026 SP8RPA
 * SPDX-License-Identifier: GPL-3.0-or-later (with an additional term under section 7(b), see LICENSE.md) */
/* Funkcja z karty: obraz pod staly adres w arenie (app_abi.h: APP_LOAD). */
SECTIONS
{
  . = 0x20830E40;
  .hdr : { KEEP(*(.app_hdr)) }
  .text : { *(.text .text.*) }
  .rodata : { *(.rodata .rodata.*) }
  . = ALIGN(4);
  __ro_end = .;
  .data : { *(.data .data.*) }
  . = ALIGN(4);
  __bin_end = .;
  .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) }
  . = ALIGN(8);
  __bss_end = .;
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
