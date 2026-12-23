/* Charging chip of the USB-C port (SW35xx). It negotiates with the connected device by itself. */
#pragma once
#include <stdint.h>

extern int32_t usbc_mv, usbc_ma; /* what the port delivers, 0 if the chip does not answer */

const char *usbc_protocol(void); /* what was negotiated, "" if nothing */
void usbc_init(void);
void usbc_poll(void);
