OUTPUT_ARCH(arm)
ENTRY(_start)
SECTIONS { . = 0x08000040; .text : { *(.text.start) *(.text*) } }
