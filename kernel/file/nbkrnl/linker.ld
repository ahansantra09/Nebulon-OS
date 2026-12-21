OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)

ENTRY(nkrn_main)

PHDRS
{
    text   PT_LOAD FLAGS(5);
    rodata PT_LOAD FLAGS(4);
    data   PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 0x100000;

    .text : ALIGN(0x1000) { *(.text*) } :text

    . = ALIGN(0x1000);
    .rodata : { *(.rodata*) } :rodata

    . = ALIGN(0x1000);
    .data : { *(.data*) } :data

    .bss : { *(.bss*) *(COMMON) } :data
}
