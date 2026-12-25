ENTRY(ag_scan_hook)
SECTIONS {
    . = 0x01e52c38;
    .text : { *(.text*) *(.rodata*) }
    .data : { *(.data*) }
    .bss : { *(.bss*) *(COMMON) }
    /DISCARD/ : { *(.comment) *(.note*) *(.llvm_addrsig) }
}
ag_state = 0x0000c280;
stock_connection = 0x00007920;
stock_keys = 0x000079e4;
/* external(Ananke firmware): this RAM routine is called through the 25-bit PC wrap; the alias keeps the linker's signed 23-bit branch range check valid. */
stock_scan = 0x020018c6;
stock_ccc_get = 0x01e169d8;
stock_ccc_set = 0x01e17178;
stock_ccc_clear = 0x01e1704e;
stock_att_queue = 0x01e16af4;
stock_bt_wake = 0x01e16678;
stock_critical_enter = 0x0200351c;
stock_critical_exit = 0x02003538;
