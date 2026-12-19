/* eight-lanes: lanes 5-8 of all 64 patterns, following stock semantics.
 *
 * Stock keeps the bank's 64 patterns in RAM as their saved versions; the playing pattern
 * is edited in place and a snapshot restores it when you switch away (unsaved edits are
 * discarded), saving refreshes the snapshot and writes BANKS/NN/PP.PAT. Stock's headers
 * and blocks are never touched here.
 *
 * Lanes: the store (D3 SRAM, PK_AUX) holds the saved lanes of all 64 patterns, one
 * fixed-size record per lane (lane_pk_t). A pattern that is queued gets a working block:
 * its 4 lanes unpacked into the stock track layout, which the lane player (el_core.c)
 * runs through the stock per-track code. When the pattern is left its working block is
 * dropped (the store keeps the saved lanes), as stock drops track edits. Save packs the
 * lanes into the store, which goes in the host's pattern sidecar (PP.PAX, record "EL8P",
 * the same format as earlier builds); bank load reads it back.
 *
 * A packed lane keeps what the stock code writes (from the RE, v1.3.0): step state 0-3,
 * fire flag (0 or not), ratchet 0-4, condition 0-12, note and velocity 0-127, the step's
 * offset 0-99; settings first/last step 0-15, play mode, rate, shuffle 0-99, groove; and
 * the locks of the 6 slots a lane uses, at 8 bits (lanes are MIDI-only: CCs are 7-bit,
 * TUNE becomes semitones), 0xFF = not locked (an unlocked slot's value is never read). */
#include "el.h"

#define NWORK           3           /* current, queued, and one still draining */
#define NSET            (FW_BLK_LOCKS - FW_STEPS * 8)  /* +0x80: the track settings */
#define UNLOCKED        0xff
#define NGLIDE          4           /* the continuous slots (TUNE DECAY P1 P2); switches never glide */

typedef struct {                    /* a lane in the store (D3) */
    uint8_t steps[FW_STEPS][3];     /* state 2, fire 1, ratchet 3, condition 4, note 7, velocity 7 */
    uint8_t offset[14];             /* 16 x 7 bits: each step's offset (step +2) */
    uint8_t settings[4];            /* first 4, last 4, play mode 3, rate 3, shuffle 7, groove 3 */
    uint8_t value[FW_STEPS][NSLOTS];/* lock values, UNLOCKED = none */
    uint8_t glide[8];               /* 16 x 4 bits */
} lane_pk_t;

_Static_assert(sizeof(lane_pk_t) == 170, "packed lane: 170 B (64 x 4 of them fill 43,520 B of D3)");

typedef struct {
    uint16_t value[NSLOTS];
    uint8_t locked, glide;          /* bit i = el_slot_of[i] */
} lane_lock_t;

typedef struct {                    /* a lane in the sidecar file (EL8P), as earlier builds */
    uint8_t steps[FW_STEPS * 8];
    uint8_t settings[NSET];
    lane_lock_t lock[FW_STEPS];
} lane_rec_t;                       /* 364 B */

_Static_assert(sizeof(lane_rec_t) == 364, "lane record");

PK_AUX static lane_pk_t store[NPATTERNS][NLANES];
PK_AXI static lane_pk_t empty_lane;
PK_AXI static uint8_t work[NWORK][NLANES * 0x22c] __attribute__((aligned(4)));
PK_AXI static int8_t work_owner[NWORK];      /* pattern index, or -1 */

/* ---- bits ---------------------------------------------------------------------------- */

static uint32_t clip(uint32_t v, uint32_t max)
{
    return v < max ? v : max;
}

static uint32_t get_bits(const uint8_t *b, uint32_t pos, uint32_t n)
{
    uint32_t v = 0;
    for (uint32_t i = 0; i < n; i++)
        v |= (uint32_t)(b[(pos + i) >> 3] >> ((pos + i) & 7) & 1) << i;
    return v;
}

static void put_bits(uint8_t *b, uint32_t pos, uint32_t n, uint32_t v)
{
    for (uint32_t i = 0; i < n; i++) {
        uint8_t m = (uint8_t)(1 << ((pos + i) & 7));
        if (v >> i & 1)
            b[(pos + i) >> 3] |= m;
        else
            b[(pos + i) >> 3] &= (uint8_t)~m;
    }
}

/* a slot's value at 8 bits: the switches (ALGO / MODE: 0-2) as they are, the knobs' top
 * byte (254 at most: 255 means not locked) */
static uint8_t to8(int i, uint16_t v)
{
    return el_slot_of[i] >= SLOT_RANGE ? (uint8_t)clip(v, 2) : (uint8_t)clip(v >> 8, UNLOCKED - 1);
}

static uint16_t from8(int i, uint8_t v)
{
    return el_slot_of[i] >= SLOT_RANGE ? v : (uint16_t)(v << 8 | v);
}

/* ---- pack / unpack ------------------------------------------------------------------- */

static void pack_settings(lane_pk_t *r, const uint8_t *set)     /* set = block + 0x80 */
{
    put_bits(r->settings, 0, 4, clip(set[0], 15));
    put_bits(r->settings, 4, 4, clip(set[1], 15));
    put_bits(r->settings, 8, 3, clip(set[FW_BLK_PLAY_MODE - 0x80], 7));
    put_bits(r->settings, 11, 3, clip(set[FW_BLK_RATE - 0x80], 7));
    put_bits(r->settings, 14, 7, clip(set[FW_BLK_SHUFFLE - 0x80], 127));
    put_bits(r->settings, 21, 3, clip(set[FW_BLK_GROOVE - 0x80], 7));
}

static void unpack_settings(uint8_t *set, const lane_pk_t *r)  /* over the template's */
{
    set[0] = (uint8_t)get_bits(r->settings, 0, 4);
    set[1] = (uint8_t)get_bits(r->settings, 4, 4);
    set[FW_BLK_PLAY_MODE - 0x80] = (uint8_t)get_bits(r->settings, 8, 3);
    set[FW_BLK_RATE - 0x80] = (uint8_t)get_bits(r->settings, 11, 3);
    set[FW_BLK_SHUFFLE - 0x80] = (uint8_t)get_bits(r->settings, 14, 7);
    set[FW_BLK_GROOVE - 0x80] = (uint8_t)get_bits(r->settings, 21, 3);
}

static void pack_step(lane_pk_t *r, int k, const uint8_t *s)
{
    uint32_t w = clip(s[0], 3) | (uint32_t)(s[1] != 0) << 2 | clip(s[4], 7) << 3 | clip(s[5], 15) << 6
                 | (uint32_t)(s[6] & 0x7f) << 10 | (uint32_t)(s[7] & 0x7f) << 17;
    r->steps[k][0] = (uint8_t)w;
    r->steps[k][1] = (uint8_t)(w >> 8);
    r->steps[k][2] = (uint8_t)(w >> 16);
    put_bits(r->offset, 7 * (uint32_t)k, 7, clip((uint32_t)(s[2] | s[3] << 8), 127));
}

static void unpack_step(uint8_t *s, const lane_pk_t *r, int k)
{
    uint32_t w = r->steps[k][0] | (uint32_t)r->steps[k][1] << 8 | (uint32_t)r->steps[k][2] << 16;
    s[0] = (uint8_t)(w & 3);
    s[1] = w >> 2 & 1 ? 10 : 0;
    s[2] = (uint8_t)get_bits(r->offset, 7 * (uint32_t)k, 7);
    s[3] = 0;
    s[4] = (uint8_t)(w >> 3 & 7);
    s[5] = (uint8_t)(w >> 6 & 15);
    s[6] = (uint8_t)(w >> 10 & 0x7f);
    s[7] = (uint8_t)(w >> 17 & 0x7f);
}

/* lock record k (26 B: 11 x u16, locked mask, glide mask) <-> the packed lane's step k */
static void pack_lock(lane_pk_t *r, int k, const uint8_t *src)
{
    uint16_t locked = FW_U16(src + 0x16), glide = FW_U16(src + 0x18);
    for (int i = 0; i < NSLOTS; i++)
        r->value[k][i] = locked >> el_slot_of[i] & 1 ? to8(i, FW_U16(src + 2 * el_slot_of[i])) : UNLOCKED;
    for (int i = 0; i < NGLIDE; i++)
        put_bits(r->glide, 4 * (uint32_t)k + (uint32_t)i, 1, glide >> el_slot_of[i] & 1);
}

static void unpack_lock(uint8_t *d, const lane_pk_t *r, int k)  /* over the template's */
{
    uint16_t locked = 0, glide = 0;
    for (int i = 0; i < NSLOTS; i++) {
        if (r->value[k][i] != UNLOCKED) {
            FW_U16(d + 2 * el_slot_of[i]) = from8(i, r->value[k][i]);
            locked |= (uint16_t)(1 << el_slot_of[i]);
        }
    }
    for (int i = 0; i < NGLIDE; i++)
        if (get_bits(r->glide, 4 * (uint32_t)k + (uint32_t)i, 1))
            glide |= (uint16_t)(1 << el_slot_of[i]);
    FW_U16(d + 0x16) = locked;
    FW_U16(d + 0x18) = glide;
}

static void pack(lane_pk_t *r, const uint8_t *block)
{
    for (int k = 0; k < FW_STEPS; k++) {
        pack_step(r, k, block + 8 * k);
        pack_lock(r, k, block + FW_BLK_LOCKS + k * FW_LOCK_SIZE);
    }
    pack_settings(r, block + FW_STEPS * 8);
}

static void unpack(uint8_t *block, const lane_pk_t *r)
{
    pk_copy(block, PTR(SYM_track_template), BLOCK);
    for (int k = 0; k < FW_STEPS; k++) {
        unpack_step(block + 8 * k, r, k);
        unpack_lock(block + FW_BLK_LOCKS + k * FW_LOCK_SIZE, r, k);
    }
    unpack_settings(block + FW_STEPS * 8, r);
}

/* the sidecar's form of a lane, and back */
static void to_rec(lane_rec_t *d, const lane_pk_t *r)
{
    const uint8_t *tpl = PTR(SYM_track_template);
    pk_copy(d->settings, tpl + FW_STEPS * 8, NSET);
    unpack_settings(d->settings, r);
    for (int k = 0; k < FW_STEPS; k++) {
        unpack_step(d->steps + 8 * k, r, k);
        lane_lock_t *l = &d->lock[k];
        const uint8_t *t = tpl + FW_BLK_LOCKS + k * FW_LOCK_SIZE;
        l->locked = l->glide = 0;
        for (int i = 0; i < NSLOTS; i++) {
            if (r->value[k][i] != UNLOCKED) {
                l->value[i] = from8(i, r->value[k][i]);
                l->locked |= (uint8_t)(1 << i);
            } else {
                l->value[i] = FW_U16(t + 2 * el_slot_of[i]);
            }
            if (i < NGLIDE && get_bits(r->glide, 4 * (uint32_t)k + (uint32_t)i, 1))
                l->glide |= (uint8_t)(1 << i);
        }
    }
}

static void from_rec(lane_pk_t *d, const lane_rec_t *r)
{
    pack_settings(d, r->settings);
    for (int k = 0; k < FW_STEPS; k++) {
        pack_step(d, k, r->steps + 8 * k);
        const lane_lock_t *l = &r->lock[k];
        for (int i = 0; i < NSLOTS; i++)
            d->value[k][i] = l->locked >> i & 1 ? to8(i, l->value[i]) : UNLOCKED;
        for (int i = 0; i < NGLIDE; i++)
            put_bits(d->glide, 4 * (uint32_t)k + (uint32_t)i, 1, l->glide >> i & 1);
    }
}

/* ---- working blocks ------------------------------------------------------------------ */

static int work_of_pattern(int p)
{
    for (int w = 0; w < NWORK; w++)
        if (work_owner[w] == p)
            return w;
    return -1;
}

/* a lane plays from it, or moves to it at its loop end */
static int work_in_use(int w)
{
    uint32_t lo = ADDR(work[w]), hi = lo + NLANES * BLOCK;
    for (int l = 0; l < NLANES; l++) {
        const uint8_t *vs = el_state(FIRST_LANE + l);
        uint32_t b = FW_U32(vs + FW_VS_BLOCK), n = FW_U32(vs + FW_VS_PENDING);
        if ((b >= lo && b < hi) || (n >= lo && n < hi))
            return 1;
    }
    return 0;
}

static void expand(int p, int w)
{
    for (int l = 0; l < NLANES; l++)
        unpack(work[w] + l * BLOCK, &store[p][l]);
    work_owner[w] = (int8_t)p;
}

/* pattern p's lanes, unpacked (into a free working block if not yet): 0 if p isn't a
 * pattern of the bank, or (cannot happen with three) no block is free */
uint8_t *el_lane_block(int p)
{
    if (p < 0 || p >= NPATTERNS)
        return 0;
    uint32_t pm = pk_irq_off();
    int w = work_of_pattern(p);
    for (int i = 0; w < 0 && i < NWORK; i++) {
        if (work_owner[i] < 0 && !work_in_use(i)) {
            expand(p, i);
            w = i;
        }
    }
    for (int i = 0; w < 0 && i < NWORK; i++) {     /* a queued pattern's, not played */
        if (!work_in_use(i)) {
            expand(p, i);
            w = i;
        }
    }
    pk_irq_restore(pm);
    return w < 0 ? 0 : work[w];
}

/* the pattern whose 4 stock tracks start at `block` */
int el_pattern_of_block(uint32_t block)
{
    for (int p = 0; p < NPATTERNS; p++)
        if (FW_U32(SYM_pat_headers + p * FW_HDR_SIZE + FW_HDR_BLOCK) == block)
            return p;
    uint32_t off = block - SYM_pat_blocks;
    return off < NPATTERNS * 4 * BLOCK && off % (4 * BLOCK) == 0 ? (int)(off / (4 * BLOCK)) : -1;
}

void el_patterns_init(void)
{
    pack(&empty_lane, PTR(SYM_track_template));
    for (int p = 0; p < NPATTERNS; p++)
        for (int l = 0; l < NLANES; l++)
            pk_copy(&store[p][l], &empty_lane, sizeof(lane_pk_t));
    for (int w = 0; w < NWORK; w++)
        work_owner[w] = -1;
}

/* replaces the stock queue (seq+0xc = header): the pattern's lanes are unpacked now, not
 * in the sequencer tick that switches to it */
void pk_el_queue(uint8_t *hdr)
{
    uint32_t pm = pk_irq_off();
    el_lane_block(fw_pattern_of(hdr));
    FW_U32(el_seq() + FW_SEQ_QUEUED) = ADDR(hdr);
    pk_irq_restore(pm);
}

/* main loop: the stock revert/snapshot after a pattern switch; the pattern left drops its
 * lane edits (the store keeps its saved lanes) */
void PK_NEXT(pk_el_switch_done)(void);

void pk_el_switch_done(void)
{
    uint8_t *rec = PTR(SYM_switch_record);      /* {old, new, ?, ?, flag} */
    if (rec[0x10]) {
        int old = fw_pattern_of(PTR(FW_U32(rec))), new = fw_pattern_of(PTR(FW_U32(rec + 4)));
        int w = old >= 0 && old != new ? work_of_pattern(old) : -1;
        if (w >= 0)
            work_owner[w] = -1;     /* reused once no lane plays from it */
    }
    PK_NEXT(pk_el_switch_done)();
}

/* ---- stock pattern operations, extended to the lanes ------------------------------- */

/* pattern save: src's 4 tracks to pattern idx (file + RAM); lanes alike */
int PK_NEXT(pk_el_save)(uint8_t *hdr, int bank, int idx);

int pk_el_save(uint8_t *src, int bank, int idx)
{
    int sp = fw_pattern_of(src);
    int r = PK_NEXT(pk_el_save)(src, bank, idx);
    (void)bank;
    if (idx < 0 || idx >= NPATTERNS || sp < 0)
        return r;
    int ws = work_of_pattern(sp);
    for (int l = 0; l < NLANES; l++) {
        if (ws >= 0)                            /* the pattern being played / edited */
            pack(&store[idx][l], work[ws] + l * BLOCK);
        else if (sp != idx)                     /* not unpacked: its saved lanes */
            pk_copy(&store[idx][l], &store[sp][l], sizeof(lane_pk_t));
    }
    /* save to another slot queues idx (stock), maybe unpacked before its lanes were
     * stored: unpack again */
    int wi = idx != sp ? work_of_pattern(idx) : -1;
    if (wi >= 0)
        expand(idx, wi);
    return r;
}

/* pattern clear: deletes PP.PAT and clears the pattern; lanes alike */
void PK_NEXT(pk_el_clear)(int bank, int idx);

void pk_el_clear(int bank, int idx)
{
    PK_NEXT(pk_el_clear)(bank, idx);
    (void)bank;
    if (idx < 0 || idx >= NPATTERNS)
        return;
    for (int l = 0; l < NLANES; l++)
        pk_copy(&store[idx][l], &empty_lane, sizeof(lane_pk_t));
    int w = work_of_pattern(idx);
    if (w >= 0)
        expand(idx, w);
}

/* bank load (bank_prepare): every PP.PAT into RAM; the lanes come after, from the host's
 * sidecar records (pk_el_pat_load). The working blocks belong to the old bank. */
void PK_NEXT(pk_el_bank_prepare)(int bank);

void pk_el_bank_prepare(int bank)
{
    uint32_t pm = pk_irq_off();
    for (int w = 0; w < NWORK; w++)
        work_owner[w] = -1;
    pk_irq_restore(pm);
    PK_NEXT(pk_el_bank_prepare)(bank);
    el_kits_clear();
}

static int lanes_used(int idx)
{
    const uint8_t *e = (const uint8_t *)&empty_lane;
    for (int l = 0; l < NLANES; l++) {
        const uint8_t *r = (const uint8_t *)&store[idx][l];
        for (uint32_t i = 0; i < sizeof(lane_pk_t); i++)
            if (r[i] != e[i])
                return 1;
    }
    return 0;
}

/* the host's pattern sidecar (PP.PAX, record "EL8P"): the 4 lane records of a pattern */
uint32_t pk_el_pat_save(int bank, int idx, uint8_t *buf, uint32_t max)
{
    (void)bank;
    uint32_t n = NLANES * sizeof(lane_rec_t);
    if (!lanes_used(idx) || n > max)
        return 0;                               /* empty lanes: no record */
    for (int l = 0; l < NLANES; l++)
        to_rec((lane_rec_t *)buf + l, &store[idx][l]);
    return n;
}

void pk_el_pat_load(int bank, int idx, const uint8_t *rec, uint32_t len)
{
    (void)bank;
    for (int l = 0; l < NLANES; l++) {
        if (len == NLANES * sizeof(lane_rec_t))
            from_rec(&store[idx][l], (const lane_rec_t *)rec + l);
        else
            pk_copy(&store[idx][l], &empty_lane, sizeof(lane_pk_t));
    }
    uint32_t pm = pk_irq_off();
    int w = work_of_pattern(idx);               /* unpacked before its record came */
    if (w >= 0)
        expand(idx, w);
    pk_irq_restore(pm);
}
