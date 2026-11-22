SECTIONS { . = 0; _GLOBAL_OFFSET_TABLE_ = .; .all : { *(.text.k_run) *(.text*) *(.rodata*) *(.data*) *(.got*) *(.bss*) } /DISCARD/ : { *(.eh_frame) *(.comment) *(.note*) } }
