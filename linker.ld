ENTRY(_start)

PHDRS
{
  text PT_LOAD FLAGS(5);  /* R+X: 0b101 */
  data PT_LOAD FLAGS(6);  /* R+W: 0b110 */
}

SECTIONS
{
  . = 0x10000;

  .text : {
    *(.text.start)
    *(.text*)
    *(.rodata*)
  } :text

  .data : {
    *(.data*)
  } :data

  /* Конструкторы глобальных объектов C++ (запускает cxx_init из lib/cxx.cpp).
     .init_array - современный формат GCC, .ctors - старый, оба поддержаны. */
  .init_array : {
    PROVIDE(__init_array_start = .);
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
    KEEP(*(.init_array))
    PROVIDE(__init_array_end = .);
  } :data

  .ctors : {
    PROVIDE(__ctors_start = .);
    KEEP(*(SORT(.ctors.*)))
    KEEP(*(.ctors))
    PROVIDE(__ctors_end = .);
  } :data

  /* .bss в файл ядра не входит, поэтому лежит отдельно, за первым мегабайтом:
     внизу она росла навстречу стеку (0x90000). Адреса выше 1 МБ открывает boot.asm (A20). */
  . = 0x100000;
  .bss : {
    PROVIDE(bss_start_marker = .);
    *(.bss*)
    *(COMMON)
    PROVIDE(bss_end_marker = .);
  } :data
}
