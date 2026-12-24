/* USB CDC-ACM serial port, polled. One text command per line in, text lines out. */
#include "hw.h"
#include "usb.h"

enum { STALL = 1, NAK = 2, VALID = 3 };
enum { EP0_TX = 0x40, EP0_RX = 0x80, EP1_TX = 0xC0, EP1_RX = 0x100, EP2_TX = 0x140 };

/* 16C0:27DD is shared by many CDC-ACM devices. Its rules: no serial number, and PC programs must
 * not search for the device by this ID. See docs/usb-id.md. */
static const uint8_t dev_desc[18] = {
	18, 1, 0x00, 2, 2, 0, 0, 64, 0xC0, 0x16, 0xDD, 0x27, 0x00, 1, 1, 2, 0, 1
};

static const uint8_t cfg_desc[67] = {
	9, 2, 67, 0, 2, 1, 0, 0x80, 50,
	9, 4, 0, 0, 1, 2, 2, 0, 0,
	5, 0x24, 0, 0x10, 1,
	5, 0x24, 1, 0, 1,
	4, 0x24, 2, 2,
	5, 0x24, 6, 0, 1,
	7, 5, 0x82, 3, 8, 0, 255,
	9, 4, 1, 0, 2, 10, 0, 0, 0,
	7, 5, 0x81, 2, 64, 0, 0,
	7, 5, 0x01, 2, 64, 0, 0,
};
static const uint8_t lang_desc[4] = { 4, 3, 9, 4 };

static uint8_t line_coding[7] = { 0x00, 0xC2, 0x01, 0, 0, 0, 8 };
static uint8_t ep0_buf[64];
static const uint8_t *ep0_ptr;
static uint16_t ep0_left;
static uint8_t ep0_zlp, ep0_out, new_addr;
static uint8_t configured;
uint8_t usb_ready;

static char cmd[96];
static uint8_t cmd_len, cmd_ready;

/* EPR status bits toggle on 1, CTR bits clear on 0: write only what is meant. */
static void ep_tx(int ep, uint32_t st)
{
	USB_EPR(ep) = ((USB_EPR(ep) & 0x073F) ^ (st << 4)) | 0x8080;
}
static void ep_rx(int ep, uint32_t st)
{
	USB_EPR(ep) = ((USB_EPR(ep) & 0x370F) ^ (st << 12)) | 0x8080;
}
/* Set type and address, clear toggles and CTR, choose both states. */
static void ep_setup(int ep, uint32_t type, uint32_t tx, uint32_t rx)
{
	uint32_t want = (rx << 12) | (tx << 4);
	USB_EPR(ep) = ((USB_EPR(ep) & 0x7070) ^ want) | type | ep;
}

static void pma_put(uint32_t off, const uint8_t *p, uint32_t n)
{
	for (uint32_t i = 0; i < n; i += 2)
		PMA(off + i) = p[i] | (i + 1 < n ? p[i + 1] << 8 : 0);
}
static uint32_t pma_get(uint32_t off, uint8_t *p, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++)
		p[i] = PMA(off + (i & ~1u)) >> (8 * (i & 1));
	return n;
}

static void ep0_next(void)
{
	uint32_t n = ep0_left > 64 ? 64 : ep0_left;
	pma_put(EP0_TX, ep0_ptr, n);
	PMA(2) = n;
	ep0_ptr += n;
	ep0_left -= n;
	if (n < 64)
		ep0_zlp = 0;
	ep_tx(0, VALID);
}
static void ep0_send(const void *p, uint32_t n, uint32_t limit)
{
	ep0_ptr = p;
	ep0_left = n < limit ? n : limit;
	ep0_zlp = n && n < limit;
	ep0_next();
}
static void ep0_ack(void) { ep0_send(0, 0, 0); }

static void send_string(int idx, uint32_t limit)
{
	const char *s = idx == 1 ? "P200 open firmware" : "P200 power supply";
	uint32_t n = 2;
	for (; *s; s++, n += 2) {
		ep0_buf[n] = *s;
		ep0_buf[n + 1] = 0;
	}
	ep0_buf[0] = n;
	ep0_buf[1] = 3;
	ep0_send(ep0_buf, n, limit);
}

static void bulk_reset(uint32_t tx, uint32_t rx)
{
	PMA(8 + 0) = EP1_TX;
	PMA(8 + 2) = 0;
	PMA(8 + 4) = EP1_RX;
	PMA(8 + 6) = 0x8400;
	PMA(16 + 0) = EP2_TX;
	PMA(16 + 2) = 0;
	ep_setup(1, 0x000, tx, rx);
	ep_setup(2, 0x600, tx, 0);
	cmd_len = cmd_ready = 0;
}

static void handle_setup(void)
{
	static const uint8_t zero2[2];
	uint8_t s[8];
	pma_get(EP0_RX, s, 8);
	uint32_t req = s[0] << 8 | s[1];
	uint32_t val = s[2] | s[3] << 8, len = s[6] | s[7] << 8;

	ep0_left = ep0_zlp = ep0_out = 0;
	new_addr = 0;
	switch (req) {
	case 0x8006: /* GET_DESCRIPTOR */
		if (val >> 8 == 1) { ep0_send(dev_desc, sizeof dev_desc, len); return; }
		if (val >> 8 == 2) { ep0_send(cfg_desc, sizeof cfg_desc, len); return; }
		if (val == 0x300) { ep0_send(lang_desc, sizeof lang_desc, len); return; }
		if (val >= 0x301 && val <= 0x302) { send_string(val & 0xFF, len); return; }
		break;
	case 0x0005: new_addr = val & 0x7F; ep0_ack(); return;
	case 0x0009: /* SET_CONFIGURATION */
		if (val > 1) break;
		configured = val;
		bulk_reset(val ? NAK : 0, val ? VALID : 0);
		ep0_ack();
		return;
	case 0x8008: ep0_send(&configured, 1, len); return;
	case 0x8000: case 0x8100: case 0x8200: ep0_send(zero2, 2, len); return;
	case 0x0201: /* CLEAR_FEATURE(HALT): restart with DATA0 */
		if (configured) bulk_reset(NAK, VALID);
		ep0_ack();
		return;
	case 0x010B: if (val) break; ep0_ack(); return; /* SET_INTERFACE 0 */
	case 0x810A: ep0_send(zero2, 1, len); return;
	case 0x2120: if (len != 7) break; ep0_out = 1; return; /* SET_LINE_CODING */
	case 0xA121: ep0_send(line_coding, 7, len); return;
	case 0x2122: case 0x2123: ep0_ack(); return; /* control lines, break */
	}
	ep_tx(0, STALL);
}

/* A PC sends a frame every millisecond. Without frames the cable is unplugged or the PC sleeps;
 * the configuration stays valid in case they come back. */
static void watch_frames(void)
{
	static uint32_t frame, seen;
	uint32_t now = USB_FNR & 0x7FF;
	if (now != frame) {
		frame = now;
		seen = uptime_ms;
	}
	usb_ready = configured && uptime_ms - seen < 100;
}

void usb_poll(void)
{
	watch_frames();
	if (USB_ISTR & 0x0400) {
		USB_ISTR = (uint16_t)~0x0400;
		configured = new_addr = ep0_out = 0;
		ep0_left = ep0_zlp = 0;
		USB_BTABLE = 0;
		PMA(0) = EP0_TX;
		PMA(2) = 0;
		PMA(4) = EP0_RX;
		PMA(6) = 0x8400;
		ep_setup(0, 0x200, NAK, VALID);
		bulk_reset(0, 0);
		USB_DADDR = 0x80;
		return;
	}
	uint32_t e = USB_EPR(0);
	if (e & 0x0080) {
		USB_EPR(0) = (e & 0x070F) | 0x8000;
		if (new_addr) {
			USB_DADDR = 0x80 | new_addr;
			new_addr = 0;
		}
		if (ep0_left || ep0_zlp)
			ep0_next();
	}
	e = USB_EPR(0);
	if (e & 0x8000) {
		USB_EPR(0) = (e & 0x070F) | 0x0080;
		/* A SETUP that arrives while the packet before it is still pending is acknowledged by the
		 * hardware but not reported. Its 8 bytes are in the buffer, no other packet has 8. */
		uint32_t n = PMA(6) & 0x3FF;
		int missed = n == 8 && !(USB_EPR(0) & 0x8000);
		if (e & 0x0800 || missed) {
			handle_setup();
		} else if (ep0_out && n == 7) {
			pma_get(EP0_RX, line_coding, 7);
			ep0_out = 0;
			ep0_ack();
		}
		ep_rx(0, VALID);
	}
	e = USB_EPR(1);
	if (e & 0x0080)
		USB_EPR(1) = (e & 0x070F) | 0x8000;
	e = USB_EPR(1);
	if (e & 0x8000) {
		uint8_t b[64];
		uint32_t n = PMA(8 + 6) & 0x3FF;
		pma_get(EP1_RX, b, n > 64 ? 64 : n);
		USB_EPR(1) = (e & 0x070F) | 0x0080;
		for (uint32_t i = 0; i < n && i < 64 && !cmd_ready; i++) {
			if (b[i] == '\n' || b[i] == '\r') {
				if (cmd_len) {
					cmd[cmd_len] = 0;
					cmd_ready = 1;
				}
			} else if (cmd_len < sizeof cmd - 1) {
				cmd[cmd_len++] = b[i];
			}
		}
		if (!cmd_ready) /* otherwise keep NAKing until the command is done */
			ep_rx(1, VALID);
	}
}

/* PA15 switches the pull-up on D+: high = visible to the PC. */
void usb_start(void)
{
	USB_CNTR = 3;
	BRR(GPIOA) = 1u << 15;
	pin_mode(GPIOA, 15, 0x2);
	delay_ms(50); /* the PC sees a replug */
	RCC_APB1ENR |= 1u << 23;
	RCC_APB1RSTR |= 1u << 23;
	RCC_APB1RSTR &= ~(1u << 23);
	USB_CNTR = 1;
	delay_ms(2); /* analog startup */
	USB_CNTR = 0;
	USB_ISTR = 0;
	BSRR(GPIOA) = 1u << 15;
}

/* The received line, or 0. It stays valid until usb_command_done(). */
const char *usb_command(void) { return cmd_ready ? cmd : 0; }

void usb_command_done(void)
{
	if (!cmd_ready) /* already cleared by a USB reset */
		return;
	cmd_len = cmd_ready = 0;
	ep_rx(1, VALID);
}

/* Disconnect, long enough for the PC to notice. */
void usb_detach(void)
{
	wait_ms(50); /* let the last reply reach the PC */
	USB_CNTR = 3;
	BRR(GPIOA) = 1u << 15;
	delay_ms(300);
}

/* ---- text output ---- */
static char out[512];
static uint32_t out_len;

static int send_packet(const char *p, uint32_t n)
{
	uint32_t t0 = uptime_ms;
	while (((USB_EPR(1) >> 4) & 3) == VALID) {
		service();
		if (!usb_ready || uptime_ms - t0 > 2000)
			return 0; /* host gone or not reading */
	}
	if (!usb_ready)
		return 0;
	pma_put(EP1_TX, (const uint8_t *)p, n);
	PMA(8 + 2) = n;
	ep_tx(1, VALID);
	return 1;
}
int text_flush(void)
{
	uint32_t i = 0, n, len = out_len;
	out_len = 0;
	do { /* a full last packet is followed by an empty one */
		n = len - i > 64 ? 64 : len - i;
		if (!send_packet(out + i, n))
			return 0;
		i += n;
	} while (n == 64);
	return 1;
}
void put_char(char c) { if (out_len < sizeof out) out[out_len++] = c; }
void put_str(const char *s) { while (*s) put_char(*s++); }
void put_hex(uint32_t v, int digits)
{
	while (digits--)
		put_char("0123456789abcdef"[(v >> (4 * digits)) & 15]);
}
void put_dec(int32_t v)
{
	char b[10];
	int n = 0;
	uint32_t u = v < 0 ? -(uint32_t)v : (uint32_t)v;
	if (v < 0) put_char('-');
	do { b[n++] = '0' + u % 10; u /= 10; } while (u);
	while (n) put_char(b[--n]);
}
void put_field(const char *k, int32_t v) { put_str(k); put_dec(v); }

void reply(const char *t)
{
	put_str(t);
	put_char('\n');
	text_flush();
}
