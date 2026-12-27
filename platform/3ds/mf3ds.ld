/*--------------------------------------------------------------------------------
	This Source Code Form is subject to the terms of the Mozilla Public License,
	v. 2.0. If a copy of the MPL was not distributed with this file, You can
	obtain one at https://mozilla.org/MPL/2.0/.
--------------------------------------------------------------------------------*/
/*
 * Metroid Fusion 3DS: devkitARM's 3dsx.ld, changed so that the game's own code
 * and data come first in each part of the program, at addresses that don't
 * depend on the rest. A save state (port/src/savestate.c) is full of pointers
 * to them, and so it still works in a later version unless those files change
 * (the Makefile gives them an id, STATE_ID). The list of files is in both.
 */
OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_start)

PHDRS
{
	code   PT_LOAD FLAGS(5) /* Read | Execute */;
	rodata PT_LOAD FLAGS(4) /* Read */;
	data   PT_LOAD FLAGS(6) /* Read | Write */;
}

SECTIONS
{
	/* =========== CODE section =========== */

	PROVIDE(__start__ = 0x100000);
	. = __start__;

	.text ALIGN(0x1000) :
	{
		/* .init */
		KEEP( *(.crt0) )
		KEEP( *(.init) )
		. = ALIGN(0x1000);

		/* The game's code, and its few constants. */
		KEEP( */obj/root/src/*.o(.text .text.*) )
		KEEP( */obj/root/port/decomp/*.o(.text .text.*) )
		KEEP( */obj/root/port/game/audio_engine.o(.text .text.*) )
		KEEP( */obj/root/port/game/linker_glue.o(.text .text.*) )
		KEEP( */obj/root/port/game/ram_native.o(.text .text.*) )
		KEEP( */obj/root/port/game/ram_symbols.o(.text .text.*) )
		KEEP( */obj/root/port/game/region_tables.o(.text .text.*) )
		KEEP( */obj/root/port/game/sound_data.o(.text .text.*) )
		KEEP( */obj/root/port/src/gba_mem.o(.text .text.*) )
		KEEP( */obj/root/port/src/dma.o(.text .text.*) )
		KEEP( */obj/root/port/src/bios.o(.text .text.*) )
		KEEP( */obj/root/port/src/apu.o(.text .text.*) )
		KEEP( */obj/gen/*.o(.text .text.*) )
		KEEP( */obj/root/src/*.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/decomp/*.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/game/audio_engine.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/game/linker_glue.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/game/ram_native.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/game/ram_symbols.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/game/region_tables.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/game/sound_data.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/src/gba_mem.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/src/dma.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/src/bios.o(.rodata .rodata.*) )
		KEEP( */obj/root/port/src/apu.o(.rodata .rodata.*) )
		KEEP( */obj/gen/*.o(.rodata .rodata.*) )
		/* The translated texts: a state may point into them (at worst, in a
		   version with other texts, the page on the screen goes on elsewhere). */
		KEEP( */obj/root/port/game/lang_pt_br.o(.rodata .rodata.*) )
		. = ALIGN(4);

		/* .text */
		*(.text)
		*(.text.*)
		*(.glue_7)
		*(.glue_7t)
		*(.stub)
		*(.gnu.warning)
		*(.gnu.linkonce.t*)
		. = ALIGN(4);

		/* .fini */
		KEEP( *(.fini) )
		. = ALIGN(4);
	} : code

	/* =========== RODATA section =========== */

	. = ALIGN(0x1000);

	.rodata :
	{
		*(.rodata)
		*(.roda)
		*(.rodata.*)
		*all.rodata*(*)
		*(.gnu.linkonce.r*)
		SORT(CONSTRUCTORS)
		. = ALIGN(4);
		__tdata_align = .;
		LONG (ALIGNOF(.tdata));
		. = ALIGN(4);
	} : rodata

	.ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } : rodata
	__exidx_start = .;
	.ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } : rodata
	__exidx_end = .;

	/* =========== DATA section =========== */

	/* Up to where the data goes; the .3dsx format has no gaps. */
	ASSERT(__exidx_end < 0x280000, "code and constants too big: move .data (older save states stop working)")
	.room : { BYTE(0); . = ALIGN(0x280000); } : rodata

	.data :
	{
		/* The game's data, and the variables that a save state keeps. */
		KEEP( */obj/root/src/*.o(.data .data.*) )
		KEEP( */obj/root/port/decomp/*.o(.data .data.*) )
		KEEP( */obj/root/port/game/audio_engine.o(.data .data.*) )
		KEEP( */obj/root/port/game/linker_glue.o(.data .data.*) )
		KEEP( */obj/root/port/game/ram_native.o(.data .data.*) )
		KEEP( */obj/root/port/game/ram_symbols.o(.data .data.*) )
		KEEP( */obj/root/port/game/region_tables.o(.data .data.*) )
		KEEP( */obj/root/port/game/sound_data.o(.data .data.*) )
		KEEP( */obj/root/port/src/gba_mem.o(.data .data.*) )
		KEEP( */obj/root/port/src/dma.o(.data .data.*) )
		KEEP( */obj/root/port/src/bios.o(.data .data.*) )
		KEEP( */obj/root/port/src/apu.o(.data .data.*) )
		KEEP( */obj/gen/*.o(.data .data.*) )
		. = ALIGN(16);
		__start_mf_state = .;
		KEEP( *(mf_state) )
		. = ALIGN(16);
		__stop_mf_state = .;

		*(.data)
		*(.data.*)
		*(.gnu.linkonce.d*)
		CONSTRUCTORS
		. = ALIGN(4);
	} : data

	.tdata : ALIGN(4)
	{
		__tdata_lma = .;
		*(.tdata)
		*(.tdata.*)
		*(.gnu.linkonce.td.*)
		. = ALIGN(4);
		__tdata_lma_end = .;
	} : data

	.tbss : ALIGN(4)
	{
		*(.tbss)
		*(.tbss.*)
		*(.gnu.linkonce.tb.*)
		*(.tcommon)
		. = ALIGN(4);
	} : data

	/*
    __tdata_align_val = ABSOLUTE(ALIGNOF(.tdata));
    __tdata_size = ABSOLUTE(SIZEOF(.tdata));
    __tbss_align = ABSOLUTE(ALIGNOF(.tbss));
    __tbss_size = ABSOLUTE(SIZEOF(.tbss));
	*/

	.preinit_array ALIGN(4) :
	{
		PROVIDE (__preinit_array_start = .);
		KEEP (*(.preinit_array))
		PROVIDE (__preinit_array_end = .);
	} : data

	.init_array ALIGN(4) :
	{
		PROVIDE (__init_array_start = .);
		KEEP (*(SORT(.init_array.*)))
		KEEP (*(.init_array))
		PROVIDE (__init_array_end = .);
	} : data

	.fini_array ALIGN(4) :
	{
		PROVIDE (__fini_array_start = .);
		KEEP (*(.fini_array))
		KEEP (*(SORT(.fini_array.*)))
		PROVIDE (__fini_array_end = .);
	} : data

	.ctors ALIGN(4) :
	{
		KEEP (*crtbegin.o(.ctors)) /* MUST be first -- GCC requires it */
		KEEP (*(EXCLUDE_FILE (*crtend.o) .ctors))
		KEEP (*(SORT(.ctors.*)))
		KEEP (*(.ctors))
	} : data

	.dtors ALIGN(4) :
	{
		KEEP (*crtbegin.o(.dtors))
		KEEP (*(EXCLUDE_FILE (*crtend.o) .dtors))
		KEEP (*(SORT(.dtors.*)))
		KEEP (*(.dtors))
	} : data

	ASSERT(. <= 0x400000, "too much data: move .bss (older save states stop working)")
	. = 0x400000;
	__bss_start__ = .;
	.bss ALIGN(4) :
	{
		KEEP( */obj/root/src/*.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/decomp/*.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/game/audio_engine.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/game/linker_glue.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/game/ram_native.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/game/ram_symbols.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/game/region_tables.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/game/sound_data.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/src/gba_mem.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/src/dma.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/src/bios.o(.bss .bss.* COMMON) )
		KEEP( */obj/root/port/src/apu.o(.bss .bss.* COMMON) )
		KEEP( */obj/gen/*.o(.bss .bss.* COMMON) )
		*(.dynbss)
		*(.bss)
		*(.bss.*)
		*(.gnu.linkonce.b*)
		*(COMMON)

		/* Reserve space for the TLS segment of the main thread.
		   We need (__tls_start - 8) to be aligned the same as .tdata, to account for
		   the 8-byte ARM TLS header. Since the header is not actually used for
		   ARM_TLS_LE32 relocation, we just fake it by subtracting 8 from the data
		   offset.
		 */
		. = 8 + ABSOLUTE(ALIGN(ABSOLUTE(. - 8), MAX(ALIGNOF(.tdata), ALIGNOF(.tbss))));
		__tls_start = .;
		. += SIZEOF(.tdata);

        /* Ensure the alignment of .tbss is accounted for in the total size,
           since SIZEOF(.tdata) doesn't include any padding before .tbss.
         */
        . = ALIGN(ALIGNOF(.tbss));
        . += SIZEOF(.tbss);
		__tls_end = .;
	} : data
	__bss_end__ = .;

	__end__ = ABSOLUTE(.) ;

	/* ==================
	   ==== Metadata ====
	   ================== */

	/* Discard sections that difficult post-processing */
	/DISCARD/ : { *(.group .comment .note) }

	/* Stabs debugging sections. */
	.stab          0 : { *(.stab) }
	.stabstr       0 : { *(.stabstr) }
	.stab.excl     0 : { *(.stab.excl) }
	.stab.exclstr  0 : { *(.stab.exclstr) }
	.stab.index    0 : { *(.stab.index) }
	.stab.indexstr 0 : { *(.stab.indexstr) }

	/* DWARF debug sections.
	   Symbols in the DWARF debugging sections are relative to the beginning
	   of the section so we begin them at 0. */

	/* DWARF 1 */
	.debug          0 : { *(.debug) }
	.line           0 : { *(.line) }

	/* GNU DWARF 1 extensions */
	.debug_srcinfo  0 : { *(.debug_srcinfo) }
	.debug_sfnames  0 : { *(.debug_sfnames) }

	/* DWARF 1.1 and DWARF 2 */
	.debug_aranges  0 : { *(.debug_aranges) }
	.debug_pubnames 0 : { *(.debug_pubnames) }

	/* DWARF 2 */
	.debug_info     0 : { *(.debug_info) }
	.debug_abbrev   0 : { *(.debug_abbrev) }
	.debug_line     0 : { *(.debug_line) }
	.debug_frame    0 : { *(.debug_frame) }
	.debug_str      0 : { *(.debug_str) }
	.debug_loc      0 : { *(.debug_loc) }
	.debug_macinfo  0 : { *(.debug_macinfo) }
}
