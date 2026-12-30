/* Slideshow intervals below one day for the OM6626 photo tag, stock firmware V5.0.0_R30.
 *
 * The interval byte of command 0x1B keeps its stock meaning for 1..30 (days, at midnight).
 * New: 0x80 + n, n = 1..95, is n * 15 minutes, counted from the moment it is set.
 *      0x80 stops the slideshow and keeps the photos. */
#include <stdint.h>

#define SUBDAY 0x80u
#define STEP_SECONDS 900u
#define STEPS_MAX 95u
#define SLOTS 12u

typedef struct {
    uint8_t mode, action, index, interval;
    uint32_t reserved, now, target;
} command_t;

/* stock firmware, addresses in link.ld */
extern volatile uint8_t current_slot;
uint32_t seconds_to_midnight(void);
uint32_t rtc_get_unix(void);

enum { REJECT, WITH_IMAGE, SETTINGS_ONLY };

/* Called for slideshow commands whose interval is above 30, which stock rejects.
 * state is the protocol state: [0] and [17] are set while an image is being received. */
__attribute__((used)) int check_interval(command_t *c, const volatile uint8_t *state)
{
    uint32_t steps = c->interval & ~SUBDAY;

    if (!(c->interval & SUBDAY) || steps > STEPS_MAX)
        return REJECT;
    /* the stock path ends an image transfer, or answers a repeated command */
    if (state[0] || state[17] == 1 || c->action != 2)
        return steps ? WITH_IMAGE : REJECT;
    /* New: change the slideshow of the stored photos, without sending one first. */
    if (steps == 0)
        c->interval = 0;
    if (c->index == 0) {
        if (current_slot >= SLOTS)
            return REJECT;
        c->index = current_slot + 1;
    }
    if (c->now == 0)
        c->now = rtc_get_unix(); /* the stock code sets the clock from this field */
    return SETTINGS_ONLY;
}

/* 64 bit, so that r1 is 0: the stock code adds r1 to the result. */
__attribute__((used)) uint64_t first_delay(uint32_t interval)
{
    if (interval & SUBDAY)
        return (interval & ~SUBDAY) * STEP_SECONDS;
    return seconds_to_midnight() + (interval - 1) * 86400u;
}
