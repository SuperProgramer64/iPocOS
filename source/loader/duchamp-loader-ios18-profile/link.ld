ENTRY(_start)

SECTIONS
{
    . = 0x40000000;

    .text : {
        *(.text.boot)
        *(.text .text.*)
    }

    .rodata : {
        *(.rodata .rodata.*)
    }

    .data : {
        *(.data .data.*)
    }

    .bss : {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    }

    .stack (NOLOAD) : {
        . = ALIGN(4096);
        __stack_bottom = .;
        . += 0x20000;
        __stack_top = .;
        . += 0x8000;
        __watch_stack_top = .;
    }

    . = ALIGN(16);
    __loader_end = .;

    /* The kernel payload follows at 1 MiB; clearing .bss must not reach it. */
    ASSERT(__loader_end <= 0x40100000, "loader, bss and stacks must stay below the payload at +1 MiB")
}
ASSERT(__loader_end <= 0x40060000, "the loader reaches the extent table (UFS_TABLE_OFFSET)")
