/* luminol_stub.ld — Linker script for the permanent green-zone Luminol Stub.
 * Placed at 0x06351000 inside the verified 56 KiB zero-ref 0xFF ROM cave.
 */
ENTRY(luminol_mount_hook)

MEMORY {
    STUB_ROM (rwx) : ORIGIN = 0x06351000, LENGTH = 0x2000
}

SECTIONS {
    .text : {
        KEEP(*(.text.entry))
        *(.text*)
        *(.rodata*)
    } > STUB_ROM

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment*)
        *(.note*)
    }
}
