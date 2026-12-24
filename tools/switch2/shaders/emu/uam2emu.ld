/* A fixed-address program for the emulator: everything in one readable, writable, executable block. */
ENTRY(emu_start)
SECTIONS
{
  . = 0x10000000;
  .text : { *(.text .text.*) *(.init) *(.fini) *(.plt .iplt) }
  .rodata : { *(.rodata .rodata.*) }
  .gcc_except_table : { *(.gcc_except_table .gcc_except_table.*) }
  .eh_frame_hdr : { __eh_frame_hdr_start = .; *(.eh_frame_hdr) __eh_frame_hdr_end = .; }
  .eh_frame : { __eh_frame_start = .; KEEP(*(.eh_frame .eh_frame.*)) QUAD(0) __eh_frame_end = .; }
  .rela.iplt : { __rela_iplt_start = .; *(.rela.iplt) __rela_iplt_end = .; }
  . = ALIGN(64);
  .tdata : { __tdata_lma = .; __tls_start = .; *(.tdata .tdata.* .gnu.linkonce.td.*) __tdata_lma_end = .; }
  .tbss : { *(.tbss .tbss.* .gnu.linkonce.tb.*) *(.tcommon) __tls_end = .; }
  .preinit_array : { __preinit_array_start = .; KEEP(*(.preinit_array)) __preinit_array_end = .; }
  .init_array : { __init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array .ctors)) __init_array_end = .; }
  .fini_array : { __fini_array_start = .; KEEP(*(.fini_array .fini_array.*)) __fini_array_end = .; }
  .data : { *(.data .data.*) *(.data.rel.ro .data.rel.ro.*) *(.got .got.*) }
  .bss (NOLOAD) : { __bss_start__ = .; *(.bss) *(.bss.*) *(COMMON) . = ALIGN(16); __bss_end__ = .; }
  end = .; __end__ = .; _end = .;
}
