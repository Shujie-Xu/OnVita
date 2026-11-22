SECTIONS { . = 0; .all : { *(.text.k_run) *(.text*) *(.rodata*) *(.data*) _GLOBAL_OFFSET_TABLE_ = .; *(.got*) *(.bss*) } /DISCARD/ : { *(.eh_frame) *(.comment) *(.note*) } }
