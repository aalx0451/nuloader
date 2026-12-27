OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_start)

SECTIONS {
    . = 0x0;

    __image_start = .;

    .text : {
        KEEP(*(.text.entry))
        KEEP(*(.text.trampoline))
        *(.text*)
    }

    .rodata : ALIGN(8) {
        *(.rodata*)
    }

    .data.rel.ro : ALIGN(8) {
        *(.data.rel.ro.local*)
        *(.data.rel.ro*)
    }

    .dynamic : ALIGN(4) {
        *(.dynamic)
    }

    .got : ALIGN(4) {
        *(.got.plt)
        *(.igot.plt)
        *(.got)
        *(.igot)
    }

    .data : ALIGN(8) {
        *(.data*)
    }

    .rel.dyn : ALIGN(8) {
        __rel_dyn_start = .;
        *(.rel.dyn)
        *(.rel.*)
        __rel_dyn_end = .;
    }

    .dynsym : ALIGN(4) {
        *(.dynsym)
    }

    .dynstr : ALIGN(4) {
        *(.dynstr)
    }

    .hash : ALIGN(4) {
        *(.hash)
    }

    .gnu.hash : ALIGN(4) {
        *(.gnu.hash)
    }

    .bss (NOLOAD) : ALIGN(8) {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(8);
        __bss_end = .;
    }

    .noinit (NOLOAD) : ALIGN(64) {
        *(.noinit*)
        . = ALIGN(16);
    }

    .stack (NOLOAD) : ALIGN(16) {
        __stack_bottom = .;
        . += 0x10000;
        . = ALIGN(16);
        __stack_top = .;
    }

    ASSERT(__stack_top <= 0x008fc000, "nuloader exceeds 0x8fc000 bytes")

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.comment)
        *(.note*)
        *(.interp)
    }
}
