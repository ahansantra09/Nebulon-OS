OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)

ENTRY(nb_driver_entry)

PHDRS
{
    text    PT_LOAD FLAGS(5);
    rodata  PT_LOAD FLAGS(4);
    data    PT_LOAD FLAGS(6);
    dynamic PT_DYNAMIC FLAGS(6);
}

SECTIONS
{
    . = 0x0;

    .interp             : { *(.interp*) } :text
    .note.gnu.build-id  : { *(.note.gnu.build-id*) } :text
    .hash               : { *(.hash*) } :text
    .gnu.hash           : { *(.gnu.hash*) } :text
    .dynsym             : { *(.dynsym*) } :text
    .dynstr             : { *(.dynstr*) } :text
    .gnu.version        : { *(.gnu.version*) } :text
    .gnu.version_d      : { *(.gnu.version_d*) } :text
    .gnu.version_r      : { *(.gnu.version_r*) } :text
    .rel.dyn            : { *(.rel.dyn*) } :text
    .rel.plt            : { *(.rel.plt*) } :text
    .init               : { *(.init*) } :text
    .plt                : { *(.plt*) *(.iplt*) } :text
    .text               : {
        *(.text*)
        *(.text.unlikely.*)
        *(.text.exit.*)
        *(.text.startup.*)
        *(.text.hot*)
    } :text
    .fini               : { *(.fini*) } :text

    . = ALIGN(0x1000);
    .rodata             : {
        *(.rodata*)
        *(.rodata.str1.1)
        *(.eh_frame_hdr*)
        *(.eh_frame*)
        *(.gcc_except_table*)
        *(.exception_ranges*)
    } :rodata

    . = ALIGN(0x1000);
    .dynamic            : { *(.dynamic*) } :data :dynamic
    .got                : { *(.got*) *(.igot*) *(.got.plt*) *(.igot.plt*) } :data
    .data.rel.ro        : { *(.data.rel.ro*) *(.data.rel.local*) *(.data.rel.ro.local*) } :data
    .data               : { *(.data*) *(.data.rel*) } :data
    .bss                : { *(.bss*) *(COMMON) } :data
}
