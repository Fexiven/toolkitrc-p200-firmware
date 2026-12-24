#pragma once
#include <stdint.h>

extern uint8_t usb_ready; /* a PC is connected and has configured us */

void usb_start(void);
void usb_poll(void);
void usb_detach(void);
const char *usb_command(void);
void usb_command_done(void);

/* Collect text, then send it. A line is at most 512 characters. */
void put_char(char c);
void put_str(const char *s);
void put_hex(uint32_t v, int digits);
void put_dec(int32_t v);
void put_field(const char *k, int32_t v);
int text_flush(void); /* 0 if the PC is not reading */
void reply(const char *t); /* text plus newline, sent at once */
