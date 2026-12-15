/* STONE, M4 side: sends the M7 the tempo its tape delay locks to.
 *
 * The clock's tempo (what the BBD's tempo sync follows), each main-loop pass, sent as a
 * float when it changes. */
#include <stdint.h>
#include "pk_host.h"

static float sent;

/* the main loop, each pass (after the key poll) */
void PK_NEXT(pk_st_poll)(void);

void pk_st_poll(void)
{
    PK_NEXT(pk_st_poll)();
    float bpm = FW_CLOCK_BPM;
    if (bpm < 10.0f || bpm > 1000.0f)
        return;
    float d = bpm - sent;
    if (d > -0.01f && d < 0.01f)
        return;
    sent = bpm;
    pk_send_m7(PK_STREAM_STONE_TEMPO, PK_MSG_STONE_TEMPO, &bpm, sizeof bpm);
}
