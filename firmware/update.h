#pragma once
#include <stdint.h>

uint32_t crc32(uint32_t a, uint32_t n); /* zlib compatible */

/* PC commands; p is the text after the command name. */
void cmd_ustart(const char *p);
void cmd_write(const char *p);
void cmd_uinstall(const char *p);
