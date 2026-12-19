/* eight-lanes: shared definitions. */
#pragma once
#include <stdint.h>
#include "pk_host.h"

#define TRACKS          8
#define FIRST_LANE      4
#define NLANES          4
#define NPATTERNS       64
#define STATE           ((uint32_t)CONST_track_state)     /* 0x10c */
#define BLOCK           ((uint32_t)CONST_track_block)     /* 0x22c */
#define NOTE_REC        ((uint32_t)CONST_note_rec)        /* 0xc */

/* track state (voice_state) fields */

/* sequencer object, pattern headers */

#define PTR(v)          ((uint8_t *)(uintptr_t)(v))
#define ADDR(p)         ((uint32_t)(uintptr_t)(p))

extern uint8_t pk_el_lanes[];         /* the lanes' track states (el_core.c) */

static inline uint8_t *el_seq(void)
{
    return PTR(FW_U32(SYM_seq_ptr));
}

/* track t's state: 0-3 the stock tracks (the sequencer's array), 4-7 the lanes (ours: the
 * stock core never walks them, the lane player runs them beside it) */
static inline uint8_t *el_state(int t)
{
    return t < FIRST_LANE ? PTR(FW_U32(el_seq() + FW_SEQ_STATES)) + t * STATE
                          : pk_el_lanes + (t - FIRST_LANE) * STATE;
}

/* a state's track number (0-7), or -1 */
static inline int el_track_of(const uint8_t *vs)
{
    uint32_t off = ADDR(vs) - FW_U32(el_seq() + FW_SEQ_STATES);
    if (off < FIRST_LANE * STATE && off % STATE == 0)
        return (int)(off / STATE);
    off = ADDR(vs) - ADDR(pk_el_lanes);
    return off < NLANES * STATE && off % STATE == 0 ? FIRST_LANE + (int)(off / STATE) : -1;
}


/* el_patterns.c */
void el_patterns_init(void);
uint8_t *el_lane_block(int p);      /* pattern p's lanes (4 stock-format blocks), unpacked */
int el_pattern_of_block(uint32_t block);

/* el_kits.c */
void el_kits_clear(void);

/* a voice's 11 control slots (automation, values, kits, pots: the stock order, which is
 * not the panel's or the M7's): the engine controls are 0, 1, 4, 5 and the ALGO / MODE
 * switches 8, 9; 2, 3, 6, 7 are the analog knobs and 10 the filter switch */
#define SLOT_RANGE      8           /* top switch (ALGO): TUNE range */
#define SLOT_OCTAVE     9           /* bottom switch (MODE): octave */

/* device_config MIDI switches (config row 3) the framework header doesn't name */
#define DC_CC_OUT       0x1a        /* midi-cc-out */
#define DC_CC_IN        0x1c        /* midi-cc-in */

void el_lane_cc_sent(int l, uint8_t cc, uint8_t val);   /* el_core.c: a CC the lane sent live */

/* lane automation slots kept (TUNE DECAY P1 P2 range octave) */
#define NSLOTS          6
static const uint8_t el_slot_of[NSLOTS] = {FW_SLOT_TUNE, FW_SLOT_DECAY, FW_SLOT_PARAM1, FW_SLOT_PARAM2,
                                           SLOT_RANGE, SLOT_OCTAVE};
