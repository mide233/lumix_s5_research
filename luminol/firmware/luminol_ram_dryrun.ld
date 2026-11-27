/* luminol_ram_dryrun.ld — Placed at 0x06370800 (2 KiB, below 0x06371000 LUMINOL.BIN window). */
ENTRY(_start)

MEMORY {
    DRYRUN_RAM (rwx) : ORIGIN = 0x06370800, LENGTH = 0x0800
}

SECTIONS {
    .text : {
        KEEP(*(.text.entry))
        *(.text*)
        *(.rodata*)
    } > DRYRUN_RAM

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment*)
        *(.note*)
    }
}
