/* luminol_mod.ld — Linker script for loadable SD modules (LUMINOL.BIN).
 * Load address: 0x06374000 (240 KiB pure boot-zeroed RWX RAM inside WIN0,
 * cleanly above NAND Resource L=4 @ 0x0633E700..0x06372xxx).
 */
ENTRY(luminol_main)

MEMORY {
    MOD_RAM (rwx) : ORIGIN = 0x06374000, LENGTH = 0x3C000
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

    ASSERT(__bss_end <= 0x06380000,
           "Luminol module crossed 0x06380000 firmware runtime overlay red line!")

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment*)
        *(.note*)
    }
}
