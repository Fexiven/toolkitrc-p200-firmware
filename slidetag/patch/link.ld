/* Appended to the stock image, which ends at 0x470804. */
SECTIONS
{
    . = 0x00470810;
    .text : { *(.text.hooks) *(.text*) *(.rodata*) . = ALIGN(4); }
    /* the patch must not need RAM */
    .data : { *(.data*) *(.bss*) *(COMMON) }
    ASSERT(SIZEOF(.data) == 0, "patch uses RAM")
    /DISCARD/ : { *(.comment) *(.ARM.*) *(.note*) }
}

/* stock functions, bit 0 set for Thumb */
seconds_to_midnight  = 0x0040f0e9;
rtc_get_unix         = 0x0040ed1d;
near_midnight        = 0x0040ef29;
/* places inside the stock command parser */
parser_reject        = 0x0044d4ff;
parser_accept        = 0x0044d5a1;
parser_settings_only = 0x0044d5b7;
/* stock data */
text_rotate_trigger  = 0x0040b408;
current_slot         = 0x20004ab8;
slideshow_interval   = 0x20005feb;
