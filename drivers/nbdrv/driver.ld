OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)

ENTRY(nb_driver_entry)

SECTIONS
{
    . = 0x0;

    .interp         : { *(.interp*) }
    .note.gnu.build-id : { *(.note.gnu.build-id*) }
    .hash           : { *(.hash*) }
    .gnu.hash       : { *(.gnu.hash*) }
    .dynsym         : { *(.dynsym*) }
    .dynstr         : { *(.dynstr*) }
    .gnu.version    : { *(.gnu.version*) }
    .gnu.version_d  : { *(.gnu.version_d*) }
    .gnu.version_r  : { *(.gnu.version_r*) }
    .rel.dyn        : { *(.rel.dyn*) }
    .rel.plt        : { *(.rel.plt*) }
    .init           : { *(.init*) }
    .plt            : { *(.plt*) *(.iplt*) }
    .text           : {
        *(.text*)
        *(.text.unlikely.*)
        *(.text.exit.*)
        *(.text.startup.*)
    }
    .fini           : { *(.fini*) }
    .rodata         : {
        *(.rodata*)
        *(.rodata.str1.1)
    }
    .eh_frame_hdr   : { *(.eh_frame_hdr*) }
    .eh_frame       : { *(.eh_frame*) }
    .gcc_except_table   : { *(.gcc_except_table*) }
    .exception_ranges   : { *(.exception_ranges*) }
    .text.hot       : { *(.text.hot*) }
    .text.exit      : { *(.text.exit*) }
    .text.startup   : { *(.text.startup*) }
    .dynamic        : { *(.dynamic*) }
    .got            : { *(.got*) *(.igot*) }
    .got.plt        : { *(.got.plt*) *(.igot.plt*) }
    .data.rel.ro    : { *(.data.rel.ro*) *(.data.rel.local*) *(.data.rel.ro.local*) }
    .data           : {
        *(.data*)
        *(.data.rel*)
    }
    .bss            : {
        *(.bss*)
        *(COMMON)
    }
}
