/* Linker script for S5 focus-hook payloads loaded at 0x86370000 (256 KiB zero hole) */
ENTRY(_start)

SECTIONS
{
    . = 0x86370000;
    .text : {
        *(.text.entry)
        *(.text .text.*)
        *(.rodata .rodata.*)
    }
    .data : {
        *(.data .data.*)
    }
    .bss : {
        *(.bss .bss.*)
        *(COMMON)
    }
    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.attributes)
        *(.comment)
    }
}
