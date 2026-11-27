/* luminol_mod.ld — Linker script for loadable SD modules (LUMINOL.BIN).
 * Default load address: 0x06371000 (252 KiB boot-zeroed RWX RAM window).
 */
ENTRY(luminol_main)

MEMORY {
    MOD_RAM (rwx) : ORIGIN = 0x06371000, LENGTH = 0x3F000
}

SECTIONS {
    .text : {
        KEEP(*(.text.entry))
        *(.text*)
        *(.rodata*)
    } > MOD_RAM

    .data : ALIGN(4) {
        *(.data*)
    } > MOD_RAM

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        __bss_end = .;
    } > MOD_RAM

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment*)
        *(.note*)
    }
}
