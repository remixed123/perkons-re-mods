/* BREAK MAKER, M4 side: the break from the card, each step of its tracks to the M7, each kit's
 * settings, the configuration page and the generator.
 *
 * The break: BANKS/NN/BREAKS/n.wav if the bank has it, else BREAKS/n.wav (n = 1-16): mono, 16-bit,
 * any rate (44.1 kHz expected), one bar. Loaded when a voice runs BREAK MAKER and the kit's break
 * isn't the one in RAM (not at bank load: start-up stays quick), a chunk per main loop pass, into
 * the stock custom samples' RAM (bm_shared.h). Its 16 slices: the WAV's cue points if it has 16,
 * else the bar cut in 16 with each cut moved onto the nearest hit. Each slice is then sorted
 * (kick, snare, hat, ghost) by its first 25 ms: its level, how much of it is low, how bright.
 *
 * The steps: each tick of the sequencer (the tail of send_triggers), each track running BREAK
 * MAKER whose step changed sends it to the M7 ("break-maker-step"), before the step's triggers;
 * and once when the sequencer stops.
 *
 * The pattern memories (16 a bank): BANKS/NN/BREAKS.MEM, written when one changes. A memory is the bar
 * as it plays (a slice and how, per step), so it plays right with any ALGO and cut.
 *
 * Auto-change: at the last step of every n-th bar the track gets another variation of the pattern it
 * had (kept in auto_base): always of that one, so it never drifts away. Anything else that changes
 * the track makes that the pattern to vary.
 *
 * A kit keeps (record BMKR, 5 bytes): the break, and per voice the generator's character and the
 * pitch mode. A kit without one: break 1, Straight, repitch.
 *
 * The configuration page: a long press on a voice's BREAK MAKER step on the engine page.
 *   row 1   the break (lit: on the card; bright: the kit's)
 *   row 2   pads 1-11, while held: roll 1/8, 1/16, 1/32, reverse, freeze, half, tape stop, gate,
 *           random, filter throw, stutter
 *           12-16: auto-change every 1, 2, 4, 8, 16 bars (the lit one again: off, the pattern back)
 *   row 3   the bank's 16 pattern memories (dim: stored; bright: the one playing): press plays it,
 *           REC + press stores the track, CLEAR + press empties it
 *   row 4   the generator's character (1-8: each press writes a new pattern), pitch repitch / keep
 *           length (9-10), the cut (11, each press the next: 16, 8, 4 slices, Mix; bright, medium,
 *           dim, blinking), the fill (12, while held), New pattern, Keep rhythm, Vary, Clear (13-16:
 *           on release; held 0.5 s: undo the last of them)
 * The trigger keys play; SHIFT, KIT or MOD goes back to the engine page; SHUFFLE to the main page. */
#include <stdint.h>
#include "pk_host.h"
#include "fw_m4_seq.h"
#include "pk_vm.h"                  /* pk_vm_engine */
#include "pk_bm_engine.h"           /* PK_BM_ENGINE: this engine's number */
#include "bm_shared.h"

#define NKITS           64
#define NREC            5           /* the kit record: break, then per voice character | keep << 3 */
#define LED_ON          0x80
#define LED_MID         0x38
#define LED_DIM         0x10
#define UNDO_MS         500
#define CHUNK           32768u      /* bytes read per main loop pass */
#define SETTLE_MS       3           /* the M7 goes quiet before the break is rewritten */
#define WORDS __attribute__((aligned(4)))
#define POS1            1
#define POS3            2
enum { A_NEW, A_RHYTHM, A_VARY, A_CLEAR, A_UNDO,        /* row 4, 13-16; held: undo. A character: A_NEW */
       A_RECALL, A_STORE, A_ERASE, A_AUTO_OFF };
enum { L_IDLE, L_SETTLE, L_DATA };

extern uint8_t pk_vm_settings_voice;

/* (every variable whole words, word-aligned: the M4 host clears its RAM a word at a time) */
static uint8_t bm_kit_rec[NKITS][8] WORDS;         /* each kit's record (NREC used) */
static uint32_t kit_ok[NKITS / 32];
static uint8_t bm_cur[8] WORDS;                    /* the kit playing: break, per voice settings */
static uint16_t bm_pads[4] WORDS;
static uint32_t dirty;                          /* voices (bits) whose settings go to the M7 */
static uint32_t bank_now, avail, avail_bank;    /* breaks on the card (bits), for which bank (+ 1) */
/* the loader */
static uint32_t lstate, l_number, l_at, l_data, l_frames, l_done, l_rate, l_ncue, l_bars;
static int32_t loaded, failed;                  /* the break in RAM / the one that failed: number + 256 x bank + 1, 0 none */
static uint32_t cue[16];
/* steps */
static int8_t last_step[4] WORDS;
static uint8_t sent_play[4] WORDS;
/* the page */
static uint32_t editing, active;
static uint32_t act_key, act_at, act_done, pending;
static uint8_t chr_was[4] WORDS;                /* each voice's character before the press being done (undo) */
static uint32_t rng;
typedef struct {                    /* a track's steps, as far as we write them */
    uint8_t *blk;
    uint16_t p2[16];                /* PARAM2 lock values */
    uint8_t on[16], vel[16], note[16];
    uint16_t mask;                  /* steps whose PARAM2 was locked */
    uint8_t pad[2];
} snap_t;
typedef struct {
    snap_t s;
    uint32_t left;                  /* browse: the track as the last one left it (track_sum) */
    uint8_t voice, kind;            /* kind 1: the track's steps */
    uint8_t chr, browse;            /* the character then; 1: patterns tried in a row, from before the first */
} undo_t;
static undo_t undo WORDS;
/* auto-change */
static uint8_t auto_n[4] WORDS;                 /* each voice's: 0 off, 1-5 every 1, 2, 4, 8, 16 bars */
static uint8_t auto_bars[4] WORDS;              /* bars since the last change */
static volatile uint32_t auto_due;              /* voices (bits) to change now */
static uint32_t auto_left[4];                   /* the track as we left it (track_sum) */
PK_AXI static snap_t auto_base[4];              /* the pattern being varied (blk 0: none yet) */
/* the bank's pattern memories, as on the card after MEM_MAGIC */
#define NMEM            16
#define MEM_MAGIC       0x314d4d42u             /* "BMM1" */
typedef struct {
    uint8_t step[16];               /* slice | kind << 4 (bm_vel_kind) | on << 7 */
    uint8_t chr, ns;                /* the character; the slices the bar was cut in (0: empty) */
} mem_t;
PK_AXI static mem_t bm_mem[NMEM] WORDS;
static uint32_t mem_bank, mem_dirty;            /* the bank they are of, + 1 (0: to load); to be written */
static uint8_t mem_sel[4] WORDS;                /* the one each voice plays, + 1 */
static uint8_t *mem_blk[4];                     /* ... in this pattern's track */

static inline void dmb(void)
{
    __asm volatile("dmb" ::: "memory");
}

static int current_kit(void)
{
    return *(volatile uint16_t *)(uintptr_t)SYM_current_kit;
}

static int ours(int v)
{
    return pk_vm_engine(v) == PK_BM_ENGINE;
}

void pk_bm_init(void)
{
    BM->ready = 0;
    BM->magic = BM_MAGIC;
    for (int v = 0; v < 4; v++)
        last_step[v] = -1;
}

/* ---- to the M7 ----------------------------------------------------------------------------- */

static void send_settings(int v)
{
    uint8_t s = bm_cur[1 + v];
    uint8_t msg[BM_SET_LEN] = {(uint8_t)v, (uint8_t)(s >> 3 & 1 ? BM_SET_KEEP : 0), (uint8_t)bm_pads[v],
                               (uint8_t)(bm_pads[v] >> 8), (uint8_t)(s & 7)};
    pk_send_m7(PK_STREAM_BREAK_MAKER, PK_MSG_BREAK_MAKER, msg, sizeof msg);
}

static void mark(int v)
{
    uint32_t pm = pk_irq_off();
    dirty |= 1u << v;
    pk_irq_restore(pm);
}

static void flush(void)
{
    uint32_t pm = pk_irq_off();
    uint32_t d = dirty;
    dirty = 0;
    pk_irq_restore(pm);
    for (int v = 0; v < 4; v++)
        if (d >> v & 1)
            send_settings(v);
}

static const uint8_t *seq(void)
{
    return (const uint8_t *)(uintptr_t)FW_U32(SYM_seq_ptr);
}

static uint16_t bpm10(void)
{
    float b = FW_CLOCK_BPM;
    return b > 0.0f && b < 999.0f ? (uint16_t)(b * 10.0f + 0.5f) : 1200;
}

/* PARAM2 for step s's trigger: its lock, else the value playing (0-4095) */
static uint32_t step_p2(const uint8_t *vs, const uint8_t *blk, int s)
{
    if (blk) {
        const uint8_t *lk = blk + FW_BLK_LOCKS + FW_LOCK_SIZE * (s & 15);
        if (FW_U16((uintptr_t)lk + 2 * FW_NSLOTS) >> FW_SLOT_PARAM2 & 1)
            return FW_U16((uintptr_t)lk + 2 * FW_SLOT_PARAM2) >> 4;
    }
    return FW_U16((uintptr_t)vs + FW_VS_VALUE + 2 * FW_SLOT_PARAM2) >> 4;
}

static void send_step(int v, int step, int flags)
{
    const uint8_t *vs = fw_voice_state(v);
    const uint8_t *blk = (const uint8_t *)(uintptr_t)FW_U32((uintptr_t)vs + FW_VS_BLOCK);
    uint16_t t = bpm10();
    uint32_t p2 = step_p2(vs, blk, step);
    uint8_t msg[BM_STEP_LEN] = {(uint8_t)v, (uint8_t)(step & 15), blk ? blk[FW_BLK_FIRST] : 0,
                                blk ? blk[FW_BLK_LAST] : 15, (uint8_t)flags, (uint8_t)t, (uint8_t)(t >> 8),
                                (uint8_t)p2, (uint8_t)(p2 >> 8)};
    if (blk && (flags & BM_STEP_PLAYING) && blk[FW_STEP_SIZE * (step & 15)] == 1)
        msg[4] |= BM_STEP_ON;
    pk_send_m7(PK_STREAM_BREAK_MAKER_STEP, PK_MSG_BREAK_MAKER_STEP, msg, sizeof msg);
}

/* the stock trigger sending (tail-called by the sequencer's ticks): each BREAK MAKER track's new
 * step first, so it reaches the M7 before the step's triggers */
int PK_NEXT(pk_bm_send_triggers)(void);

int pk_bm_send_triggers(void)
{
    int playing = seq()[FW_SEQ_PLAY] == 1;
    for (int v = 0; v < 4; v++) {
        if (!ours(v))
            continue;
        if (playing) {
            int step = (int16_t)FW_U16(fw_voice_state(v) + FW_VS_STEP);
            if (step < 0 || step > 15)
                continue;
            if (step != last_step[v] || !sent_play[v]) {
                last_step[v] = (int8_t)step;
                sent_play[v] = 1;
                send_step(v, step, BM_STEP_PLAYING);
                const uint8_t *blk = (const uint8_t *)(uintptr_t)FW_U32(fw_voice_state(v) + FW_VS_BLOCK);
                if (auto_n[v] && blk && step == (blk[FW_BLK_LAST] & 15) &&
                    ++auto_bars[v] >= 1u << (auto_n[v] - 1)) {  /* the bar's last step: for the next bar */
                    auto_bars[v] = 0;
                    auto_due |= 1u << v;
                }
            }
            if (FW_U8(fw_voice_state(v) + FW_VS_FIRED))     /* its trigger goes out now: its slice first */
                send_step(v, step, BM_STEP_PLAYING | BM_STEP_HIT);
        } else if (sent_play[v]) {
            sent_play[v] = 0;
            last_step[v] = -1;
            auto_bars[v] = 0;
            send_step(v, 0, 0);
        }
    }
    return PK_NEXT(pk_bm_send_triggers)();
}

/* ---- the card -------------------------------------------------------------------------------- */

static uint32_t rd32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static int small_read(uint32_t ofs, uint8_t *buf, unsigned n)
{
    unsigned got;
    void *fil = (void *)(uintptr_t)BM_FIL;
    return fw_f_lseek(fil, ofs) == 0 && fw_f_read(fil, buf, n, &got) == 0 && got == n ? 0 : -1;
}

/* which of a folder's files are "<n>.wav", n 1-16: bit n - 1 */
static uint32_t listing(const char *dir)
{
    uint8_t *d = (uint8_t *)(uintptr_t)BM_DIR, *fno = (uint8_t *)(uintptr_t)BM_FNO;
    uint32_t mask = 0;
    if (fw_f_opendir(d, dir) != 0)
        return 0;
    while (fw_f_readdir(d, fno) == 0 && fno[FW_FNO_NAME]) {
        const char *s = (const char *)fno + FW_FNO_NAME;
        int n = 0, i = 0;
        while (i < 2 && s[i] >= '0' && s[i] <= '9')
            n = n * 10 + (s[i++] - '0');
        if (!i || s[0] == '0' || s[i] != '.' || (s[i + 1] & ~0x20) != 'W' || (s[i + 2] & ~0x20) != 'A' ||
            (s[i + 3] & ~0x20) != 'V' || s[i + 4] || n < 1 || n > 16)
            continue;
        mask |= 1u << (n - 1);
    }
    fw_f_closedir(d);
    return mask;
}

static void refresh_avail(void)
{
    char dir[24];
    fw_snprintf(dir, sizeof dir, "BANKS/%02d/BREAKS", (int)bank_now);
    avail = listing(dir) | listing("BREAKS");
    avail_bank = bank_now + 1;
}

/* the break's file opened in BM_FIL and its header read: 0 on success */
static int open_break(int n)
{
    void *fil = (void *)(uintptr_t)BM_FIL;
    char p[32];
    fw_snprintf(p, sizeof p, "BANKS/%02d/BREAKS/%d.wav", (int)bank_now, n + 1);
    if (fw_f_open(fil, p, FW_FA_READ) != 0) {
        fw_snprintf(p, sizeof p, "BREAKS/%d.wav", n + 1);
        if (fw_f_open(fil, p, FW_FA_READ) != 0)
            return -1;
    }
    uint32_t size = FW_U32((uintptr_t)fil + FW_FIL_SIZE);
    uint8_t h[16];
    if (size < 12 || small_read(0, h, 12) != 0 || rd32(h) != 0x46464952u || rd32(h + 8) != 0x45564157u)
        return -1;
    uint32_t pos = 12, data = 0, frames = 0, rate = 0;
    int pcm = 0;
    l_ncue = 0;
    while (pos + 8 <= size && small_read(pos, h, 8) == 0) {
        uint32_t id = rd32(h), len = rd32(h + 4), body = pos + 8;
        if (id == 0x20746d66u && len >= 16 && small_read(body, h, 16) == 0) {           /* "fmt " */
            uint16_t tag = rd16(h), ch = rd16(h + 2), bits = rd16(h + 14);
            rate = rd32(h + 4);
            if (tag == 0xfffeu && len >= 26 && small_read(body + 24, h, 2) == 0)
                tag = rd16(h);
            pcm = tag == 1 && ch == 1 && bits == 16 && rate >= 8000 && rate <= 96000;
        } else if (id == 0x61746164u) {                                                 /* "data" */
            data = body;
            frames = (len < size - body ? len : size - body) / 2u;
        } else if (id == 0x20657563u && len >= 4 && small_read(body, h, 4) == 0) {      /* "cue " */
            uint32_t c = rd32(h);
            for (uint32_t i = 0; i < c && l_ncue < 16 && 4 + 24 * (i + 1) <= len; i++) {
                if (small_read(body + 4 + 24 * i + 20, h, 4) != 0)
                    break;
                cue[l_ncue++] = rd32(h);
            }
        }
        pos = body + len + (len & 1u);
    }
    uint32_t room = (BM_PCM_BYTES - 4u) / 2u;
    if (!pcm || !data || frames < 1024)
        return -1;
    /* how many bars: 1, 2 or 4, whichever puts the break's own tempo nearest the Pērkons's now
     * (a 4 s loop at 120 BPM is 2 bars at 120, not 1 at 60); the first bar is played */
    float tempo = FW_CLOCK_BPM, secs = (float)frames / (float)rate, best = 1e9f;
    if (!(tempo >= 30.0f && tempo <= 300.0f))
        tempo = 120.0f;
    l_bars = 1;
    for (uint32_t n = 1; n <= 4; n <<= 1) {
        float r = 240.0f * (float)n / secs / tempo;     /* its tempo as n bars, over the Pērkons's */
        float d = r >= 1.0f ? r : 1.0f / r;
        if (d < best) {
            best = d;
            l_bars = n;
        }
    }
    frames /= l_bars;
    l_frames = frames < room ? frames : room;
    l_data = data;
    l_rate = rate;
    return 0;
}

static uint32_t pcm_base(void)          /* frame 0's address: the file's data word-aligned with it */
{
    return BM_PCM + (l_data & 3u);
}

/* ---- slices ----------------------------------------------------------------------------------- */

static int32_t absi(int32_t x)
{
    return x < 0 ? -x : x;
}

/* a hop's attack energy: its sample-to-sample differences (a low tone's slow swell within its own
 * cycle doesn't count; hits do) */
static int32_t hop_e(const int16_t *x, int32_t h)
{
    int32_t e = 0;
    for (int i = 0; i < 32; i++)
        e += absi(x[h + i] - x[h + i - 1]);
    return e;
}

#define JUMP_W          512         /* the level jump's windows (frames: ~12 ms at 44.1 kHz) */

/* the mean level over [a, b), scaled to a hop of 32 */
static int32_t level(const int16_t *x, int32_t n, int32_t a, int32_t b)
{
    a = a < 0 ? 0 : a;
    b = b > n ? n : b;
    if (b <= a)
        return 0;
    int32_t s = 0;
    for (int32_t i = a; i < b; i++)
        s += absi(x[i]);
    return s * 32 / (b - a);            /* (within 32 bits: s <= 512 x 32767) */
}

/* a hit's strength at hop h: the rise in attack energy since the hop before (hits with an edge),
 * plus how much louder the next ~12 ms are than the last (a soft start, as a deep kick's) */
static int32_t strength(const int16_t *x, int32_t n, int32_t h, int32_t prev_e)
{
    int32_t jump = level(x, n, h, h + JUMP_W) - level(x, n, h - JUMP_W, h);
    return hop_e(x, h) - prev_e + (jump > 0 ? jump : 0);
}

/* the hop of the strongest hit within [a, b) (hops of 32 frames), its strength, or -1 */
static int32_t onset(const int16_t *x, int32_t n, int32_t a, int32_t b, int32_t *rise)
{
    int32_t best = -1, br = 0, prev = hop_e(x, a);
    for (int32_t h = a + 32; h + 32 <= b; h += 32) {
        int32_t r = strength(x, n, h, prev);
        if (r > br) {
            br = r;
            best = h;
        }
        prev = hop_e(x, h);
    }
    *rise = br;
    return best;
}

static uint32_t cues_ok;                /* the break has 16 good cue points (cue[], ascending) */

static void check_cues(void)
{
    cues_ok = 0;
    if (l_ncue != 16)
        return;
    for (int i = 1; i < 16; i++)
        for (int j = i; j > 0 && cue[j - 1] > cue[j]; j--) {
            uint32_t t = cue[j];
            cue[j] = cue[j - 1];
            cue[j - 1] = t;
        }
    int ok = cue[15] < BM->frames;
    for (int i = 1; i < 16; i++)
        ok &= cue[i] > cue[i - 1];
    cues_ok = (uint32_t)ok;
}

/* each slice's kind (of n), from its first 25 ms: level E, low part L (one pole at ~150 Hz),
 * brightness D (sample to sample differences) */
static void sort_slices(const int16_t *x, const uint32_t *sl, int n, uint8_t *type)
{
    uint32_t e[16], lo[16], d[16], emax = 1, rate = BM->rate;
    int32_t a = (int32_t)(65536.0f * 6.2831853f * 150.0f / (float)rate);
    for (int s = 0; s < n; s++) {
        uint32_t b = sl[s], m = sl[s + 1] - b, w = rate / 40u;
        m = m < w ? m : w;
        uint32_t se = 0, sm = 0, sd = 0;
        int32_t lp = 0, prev = x[b];
        for (uint32_t i = 0; i < m; i++) {
            int32_t v = x[b + i];
            lp += (int32_t)(((int64_t)(v - lp) * a) >> 16);
            se += (uint32_t)absi(v);
            sm += (uint32_t)absi(lp);
            sd += (uint32_t)absi(v - prev);
            prev = v;
        }
        m = m ? m : 1;
        e[s] = se / m;
        lo[s] = sm / m;
        d[s] = sd / m;
        emax = e[s] > emax ? e[s] : emax;
    }
    for (int s = 0; s < n; s++) {
        uint8_t t;
        if (d[s] * 100 > e[s] * 140)           /* bright noise: hat (whatever its level) */
            t = BM_T_HAT;
        else if (lo[s] * 100 > e[s] * 60)       /* mostly low: kick */
            t = BM_T_KICK;
        else if (e[s] * 4 < emax)               /* quiet and not bright: a ghost note */
            t = BM_T_GHOST;
        else
            t = BM_T_SNARE;
        type[s] = t;
    }
}

/* the break cut (mode BM_CUT_*), published to the M7: 16, 8 or 4 slices (Mix: 16, the generator
 * plays pieces of 1, 2 or 4 of them), each cut moved onto a hit near its grid point (within ~a
 * third of a sixteenth, so a coarse cut can't wander onto an off-beat), or its 16 cue points
 * (every 2nd / 4th for 8 / 4). Also live, on the break in RAM (a cut changed on the page: no reload). */
static void cut_break(int mode)
{
    const int16_t *x = (const int16_t *)(uintptr_t)BM->pcm;
    int32_t N = (int32_t)BM->frames, g16 = N / 16;
    uint32_t sl[BM_SLICES + 1];
    uint8_t st[BM_SLICES], type[BM_SLICES];
    int n = mode == BM_CUT_8 ? 8 : (mode == BM_CUT_4 ? 4 : 16);
    /* the strongest hit: how big a rise counts as one */
    int32_t emax = 1;
    for (int32_t h = 64; h + JUMP_W <= N; h += 32) {
        int32_t e = strength(x, N, h, hop_e(x, h - 32));
        emax = e > emax ? e : emax;
    }
    if (cues_ok) {
        for (int i = 0; i < n; i++) {
            sl[i] = i ? cue[i * 16 / n] : 0;
            st[i] = (uint8_t)(i * 16 / n);
        }
    } else {
        int32_t g = N / n, w = g16 * 3 / 10;
        sl[0] = 0;
        st[0] = 0;
        for (int i = 1; i < n; i++) {
            int32_t c = i * g, r;
            int32_t a = c - w, lo = (int32_t)sl[i - 1] + g16 / 4;
            a = a < lo ? lo : a;
            a = a < 32 ? 32 : a;
            int32_t h = onset(x, N, a, c + w, &r);
            int32_t at = h >= 0 && r * 40 > emax ? h + 16 : c;  /* the hit (its hop's middle), else the grid */
            at -= 24;                                           /* a little before: the attack's start */
            sl[i] = (uint32_t)(at < lo ? lo : at);
            st[i] = (uint8_t)(i * 16 / n);
        }
    }
    sl[n] = (uint32_t)N;
    sort_slices(x, sl, n, type);
    /* publish (the M7 reads these at each start: the count last, after the tables) */
    for (int i = 0; i <= n; i++)
        BM->slice[i] = sl[i];
    for (int i = 0; i < n; i++) {
        BM->type[i] = type[i];
        BM->step[i] = st[i];
    }
    BM->cut = (uint8_t)mode;
    dmb();
    BM->nslice = (uint8_t)n;
}

/* ---- the loader (main loop) -------------------------------------------------------------------- */

static void load_step(void)
{
    void *fil = (void *)(uintptr_t)BM_FIL;
    int want = bm_cur[0] & 15, any = 0;
    for (int v = 0; v < 4; v++)
        any |= ours(v);
    int32_t id = want + 256 * (int32_t)bank_now + 1;
    if (lstate == L_IDLE) {
        if (!any || id == loaded || id == failed)
            return;
        BM->ready = 0;                  /* the M7 goes quiet */
        dmb();
        loaded = 0;
        l_number = (uint32_t)want;
        l_at = fw_get_tick();
        lstate = L_SETTLE;
        return;
    }
    if (lstate == L_SETTLE) {
        if (fw_get_tick() - l_at < SETTLE_MS)
            return;
        if ((int)l_number != want) {    /* changed meanwhile: start again */
            lstate = L_IDLE;
            return;
        }
        if (open_break(want) != 0) {
            fw_f_close(fil);
            failed = id;
            lstate = L_IDLE;
            return;
        }
        l_done = 0;
        lstate = L_DATA;
        return;
    }
    /* L_DATA: a chunk (the file's data and the RAM word-aligned alike: the card's DMA) */
    uint32_t bytes = 2u * l_frames, n = bytes - l_done;
    n = n < CHUNK ? n : CHUNK;
    unsigned got = 0;
    if (fw_f_lseek(fil, l_data + l_done) != 0 ||
        fw_f_read(fil, (uint8_t *)(uintptr_t)pcm_base() + l_done, n, &got) != 0 || got != n) {
        fw_f_close(fil);
        failed = id;
        lstate = L_IDLE;
        return;
    }
    l_done += n;
    if (l_done < bytes)
        return;
    fw_f_close(fil);
    BM->frames = l_frames;
    BM->rate = l_rate;
    BM->pcm = pcm_base();
    check_cues();
    cut_break((bm_cur[0] >> 4) & 3);
    BM->number = (uint8_t)l_number;
    BM->bars = (uint8_t)l_bars;
    BM->gen++;
    dmb();
    BM->ready = 1;
    loaded = id;
    failed = 0;
    lstate = L_IDLE;
}

/* ---- the pattern memories' file (the firmware's JSON file object: free between its own uses) -------- */

#define MEM_FIL         ((void *)(uintptr_t)SYM_json_file)

static void mem_path(char *p)
{
    fw_snprintf(p, 24, "BANKS/%02d/BREAKS.MEM", (int)bank_now);
}

static void mem_load(void)
{
    char p[24];
    uint32_t magic = 0;
    unsigned got = 0;
    int ok = 0;
    mem_path(p);
    if (fw_f_open(MEM_FIL, p, FW_FA_READ) == 0) {
        ok = fw_f_read(MEM_FIL, &magic, 4, &got) == 0 && got == 4 && magic == MEM_MAGIC &&
             fw_f_read(MEM_FIL, bm_mem, sizeof bm_mem, &got) == 0 && got == sizeof bm_mem;
        fw_f_close(MEM_FIL);
    }
    for (int i = 0; i < NMEM; i++)
        if (!ok || bm_mem[i].ns > BM_SLICES)
            bm_mem[i].ns = 0;
    for (int v = 0; v < 4; v++)
        mem_sel[v] = 0;
    mem_bank = bank_now + 1;
    mem_dirty = 0;
}

static void mem_save(void)
{
    char p[24];
    uint32_t magic = MEM_MAGIC;
    unsigned put;
    int any = 0;
    mem_dirty = 0;
    for (int i = 0; i < NMEM; i++)
        any |= bm_mem[i].ns;
    mem_path(p);
    if (!any) {
        fw_f_unlink(p);
        return;
    }
    if (fw_f_open(MEM_FIL, p, FW_FA_WRITE_NEW) != 0)
        return;
    fw_f_write(MEM_FIL, &magic, 4, &put);
    fw_f_write(MEM_FIL, bm_mem, sizeof bm_mem, &put);
    fw_f_close(MEM_FIL);
}

/* bank load (in place of the stock sample load): the stock custom samples left out (the stock
 * sampler plays its factory ones); the break loads later, when a voice wants it */
void pk_bm_load_samples(int bank)
{
    uint8_t m = 0;
    pk_send_m7(3, 3, &m, 1);            /* as stock: samples changing */
    for (uint32_t a = SYM_sample_table; a < SYM_sample_data; a += 4)
        FW_U32(a) = 0;
    if (mem_dirty)
        mem_save();                     /* (the old bank's) */
    bank_now = (uint32_t)bank;
    avail_bank = 0;
    mem_bank = 0;
    failed = 0;
    m = 1;
    pk_send_m7(3, 3, &m, 1);            /* as stock: samples ready */
}

/* ---- kits --------------------------------------------------------------------------------------- */

static void defaults(uint8_t *r)
{
    for (int i = 0; i < NREC; i++)
        r[i] = 0;
}

void PK_NEXT(pk_bm_kit_load)(int kit);

void pk_bm_kit_load(int kit)
{
    PK_NEXT(pk_bm_kit_load)(kit);
    if (kit < 0 || kit >= NKITS)
        return;
    if (!(kit_ok[kit / 32] >> (kit % 32) & 1))
        defaults(bm_kit_rec[kit]);
    for (int i = 0; i < NREC; i++)
        bm_cur[i] = bm_kit_rec[kit][i];
    undo.kind = 0;
    pending = 0;
    for (int v = 0; v < 4; v++)
        mark(v);
}

uint32_t pk_bm_kit_save(int bank, int kit, uint8_t *buf, uint32_t max)
{
    (void)bank;
    if (kit >= 0 && kit < NKITS) {
        for (int i = 0; i < NREC; i++)
            bm_kit_rec[kit][i] = bm_cur[i];
        kit_ok[kit / 32] |= 1u << (kit % 32);
    }
    if (max < NREC)
        return 0;
    for (int i = 0; i < NREC; i++)
        buf[i] = bm_cur[i];
    return NREC;
}

void pk_bm_kit_restore(int bank, int kit, const uint8_t *rec, uint32_t len)
{
    (void)bank;
    if (kit < 0 || kit >= NKITS)
        return;
    kit_ok[kit / 32] |= 1u << (kit % 32);
    defaults(bm_kit_rec[kit]);
    if (len != NREC)
        return;
    bm_kit_rec[kit][0] = rec[0] & 0x3f;     /* the break, the cut << 4 */
    for (int v = 0; v < 4; v++)
        bm_kit_rec[kit][1 + v] = (uint8_t)((rec[1 + v] & 7) | (rec[1 + v] & 8));
}

/* ---- random numbers -------------------------------------------------------------------------- */

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void seed(void)
{
    rng ^= (uint32_t)fw_get_tick() * 2654435761u;
    if (!rng)
        rng = 0x9e3779b9u;
    rnd();
}

static int rr(int n)
{
    return n > 1 ? (int)(rnd() % (uint32_t)n) : 0;
}

static int chance(int pct)
{
    return rr(100) < pct;
}

/* ---- the generator ------------------------------------------------------------------------------- */

/* the cut: how many slices (no break: 16, a slice a step) */
static int nsl(void)
{
    int n = BM->nslice;
    return BM->ready && n >= 1 && n <= BM_SLICES ? n : BM_SLICES;
}

static int wrap_n(int s, int n)
{
    s %= n;
    return s < 0 ? s + n : s;
}

static int cover_at(int t)              /* the slice playing at step t */
{
    return BM->ready ? bm_cover(BM->step, nsl(), t) : t;
}

static int starts_at(int t)             /* the slice starting on step t, or -1 */
{
    return BM->ready ? bm_starts(BM->step, nsl(), t) : t;
}

/* the break's own kinds if it has a kick and a snare, else by position (kick 1, snares 5 and 13) */
static int typed(void)
{
    int k = 0, s = 0, ns = nsl();
    if (BM->ready)
        for (int i = 0; i < ns; i++) {
            k |= BM->type[i] == BM_T_KICK;
            s |= BM->type[i] == BM_T_SNARE;
        }
    return k && s;
}

/* another slice than `cur` (and than `home`, if there's a choice; -1: none to avoid), at random: one
 * of its kind, or any (`any`, or none of its kind) */
static int pick_other(int cur, int home, int any)
{
    int c[16], n = 0, ns = nsl(), ty = typed();
    for (int pass = any || !ty ? 2 : 0; pass < 4 && !n; pass++)     /* 0, 1 its kind; 1, 3 home too */
        for (int s = 0; s < ns; s++)
            if (s != cur && ((pass & 1) || s != home) && (pass >= 2 || BM->type[s] == BM->type[cur]))
                c[n++] = s;
    return n ? c[rr(n)] : cur;
}

/* a step of the bar: on / off, slice, kind (bm_vel_kind) */
typedef struct {
    uint8_t on[16], slice[16], kind[16];
} line_t;

static void hit(line_t *l, int s, int slice, int kind)
{
    l->on[s] = 1;
    l->slice[s] = (uint8_t)slice;
    l->kind[s] = (uint8_t)kind;
}

static void clear_line(line_t *l)
{
    for (int s = 0; s < 16; s++) {
        l->on[s] = 0;
        l->slice[s] = (uint8_t)cover_at(s);
        l->kind[s] = BM_V_PLAIN;
    }
}

static const uint8_t WILD_KIND[8] = {BM_V_PLAIN, BM_V_PLAIN, BM_V_PLAIN, BM_V_ROLL2, BM_V_ROLL3, BM_V_ROLL4,
                                     BM_V_REVERSE, BM_V_REVROLL};

/* The bar is built from pieces of the bar, as breaks are chopped. The cut says how long a piece
 * is: 16 a step, 8 two steps, 4 a beat; Mix 1, 2 or 4 steps, mixed in one bar (the character
 * says how). A piece comes from a place of its own length (a 2-step piece from an even step, a
 * beat from a beat) and plays as it is in the break. The character says which piece goes where
 * (kicks on 1 and 3, snares on 2 and 4, ...) and adds its extras. */
enum { R_HOME, R_KICK, R_SNARE, R_NOSNARE, R_ANY, R_REST };

/* the kind of the piece starting on step q: its first slice's (no kick or snare found: by its
 * place, kick 1 and 3, snare 2 and 4) */
static int piece_type(int q)
{
    if (typed())
        return BM->type[cover_at(q)];
    return (q & 7) == 0 ? BM_T_KICK : (q & 7) == 4 ? BM_T_SNARE : BM_T_HAT;
}

/* a piece of type ty suits role r */
static int fits(int r, int ty)
{
    switch (r) {
    case R_KICK:
        return ty == BM_T_KICK;
    case R_SNARE:
        return ty == BM_T_SNARE;
    case R_NOSNARE:
        return ty != BM_T_SNARE;
    default:
        return 1;
    }
}

/* the role a piece of type ty plays (for a swap of its kind) */
static int role_of(int ty)
{
    return ty == BM_T_SNARE ? R_SNARE : ty == BM_T_KICK ? R_KICK : R_NOSNARE;
}

/* a piece of L steps for role r (its first step), at random, `home` itself left out if `other`;
 * none: `home` */
static int piece(int L, int r, int home, int other)
{
    int c[16], n = 0;
    for (int q = 0; q < 16; q += L)
        if (fits(r, piece_type(q)) && !(other && q == home))
            c[n++] = q;
    return n ? c[rr(n)] : home;
}

/* what goes on step t (a piece of L steps starts there) */
static int role(int chr, int t, int L)
{
    int b = t & 7;
    switch (chr) {
    case BM_C_SPARSE:                   /* kick and snare, room between */
        return b == 0 ? R_KICK : b == 4 ? R_SNARE : R_REST;
    case BM_C_BOOMBAP:                  /* the backbeat, a doubled kick before 3 or 4 */
        if (b == 0)
            return R_KICK;
        if (b == 4)
            return R_SNARE;
        return (t == 6 || t == 7 || t == 10 || t == 11) && chance(40) ? R_KICK : R_HOME;
    case BM_C_HALFTIME:                 /* the snare on 3 only */
        return t == 0 ? R_KICK : t == 8 ? R_SNARE : chance(40) ? R_NOSNARE : R_HOME;
    case BM_C_TWOSTEP:                  /* kick 1 and the "and" of 3, snares 2 and 4 */
        if (t == 0 || t == 10 || (t == 8 && L == 4))
            return R_KICK;
        if (b == 4)
            return R_SNARE;
        return chance(30) ? R_NOSNARE : R_HOME;
    case BM_C_JUNGLE:                   /* snares 2 and 4, the rest shuffled */
        return t == 0 ? R_KICK : b == 4 ? R_SNARE : chance(60) ? R_ANY : R_HOME;
    case BM_C_FILLS:                    /* the break, then a busy last quarter */
        return t < 12 ? R_HOME : chance(70) ? R_SNARE : R_KICK;
    case BM_C_BREAKCORE:
        return t == 0 ? R_KICK : R_ANY;
    default:                            /* STRAIGHT: the break (a few pieces swapped after) */
        return R_HOME;
    }
}

/* Mix: how often a piece is a beat, two steps, one step (of 100), per character */
static const uint8_t MIXW[BM_NCHAR][3] = {
    {70, 25, 5}, {55, 45, 0}, {50, 40, 10}, {60, 30, 10}, {40, 45, 15}, {15, 50, 35}, {75, 25, 0}, {5, 30, 65},
};

static int mix_len(int chr, int t)
{
    int w4 = MIXW[chr][0], w2 = MIXW[chr][1], w1 = MIXW[chr][2];
    if (chr == BM_C_FILLS && t >= 12) { /* the fill: short pieces */
        w4 = 0;
        w2 = 30;
        w1 = 70;
    }
    if (t & 3)
        w4 = 0;
    if (t & 1)
        w2 = 0;
    if (!w1 && !w2 && !w4)
        w1 = 1;
    int x = rr(w4 + w2 + w1);
    return x < w4 ? 4 : x < w4 + w2 ? 2 : 1;
}

/* the piece from step q (L steps) onto step t: the steps where its slices start */
static void put_piece(line_t *l, int chr, int t, int L, int q, int kind)
{
    for (int i = 0; i < L; i++) {
        int u = t + i;
        if (i && starts_at(u) < 0)
            continue;
        int sl = cover_at(q + i), k = i ? BM_V_PLAIN : kind;
        int ty = typed() ? BM->type[sl] : -1;
        if (chr == BM_C_JUNGLE && k == BM_V_PLAIN && (ty == BM_T_HAT || ty == BM_T_GHOST) && chance(40))
            k = BM_V_GHOST;
        else if (chr == BM_C_BREAKCORE && i && chance(25))
            k = (int)WILD_KIND[rr(8)];
        hit(l, u, sl, k);
    }
}

static void make(line_t *l, int chr)
{
    int cut = BM->ready ? BM->cut : BM_CUT_16;
    int fixed = cut == BM_CUT_8 ? 2 : cut == BM_CUT_4 ? 4 : 1;
    int at[16], len[16], np = 0;
    clear_line(l);
    for (int t = 0; t < 16; t += len[np - 1]) {
        int L = cut == BM_CUT_MIX ? mix_len(chr, t) : fixed;
        int r = role(chr, t, L), q = t, kind = BM_V_PLAIN;
        if (r != R_HOME && r != R_REST)
            q = piece(L, r, t, 0);
        if (chr == BM_C_HALFTIME && t != 8 && piece_type(q) == BM_T_SNARE)
            q = piece(L, R_NOSNARE, q, 0);
        if (chr == BM_C_FILLS && t >= 12)
            kind = (int)WILD_KIND[3 + rr(5)];
        else if (chr == BM_C_BREAKCORE && t)
            kind = (int)WILD_KIND[rr(8)];
        at[np] = t;
        len[np++] = L;
        if (r != R_REST)
            put_piece(l, chr, t, L, q, kind);
    }
    if (chr == BM_C_STRAIGHT) {         /* one to three pieces swapped for another of their kind */
        for (int i = 0, n = 1 + rr(3); i < n && np > 1; i++) {
            int j = 1 + rr(np - 1), t = at[j], L = len[j];
            int q = piece(L, role_of(piece_type(t)), t, 1);
            if (q != t)                 /* (none other of its kind: it stays) */
                put_piece(l, chr, t, L, q, BM_V_PLAIN);
        }
    }
    if (chr == BM_C_JUNGLE && np > 1 && chance(60))         /* the last piece rolled */
        l->kind[at[np - 1]] = (uint8_t)(chance(50) ? BM_V_ROLL3 : BM_V_ROLL4);
}

static uint8_t *track_block(int v)
{
    return *(uint8_t **)(fw_voice_state(v) + FW_VS_BLOCK);
}

static int algo_run(int v)              /* RUN or GENERATE (not CHOP), by the knob's own position */
{
    return FW_U16(fw_voice_state(v) + FW_VS_BASE + 2 * FW_SLOT_ALGO) != POS3;
}

#define LOCK(blk, s)    ((blk) + FW_BLK_LOCKS + FW_LOCK_SIZE * (s))
#define LMASK(lk)       FW_U16((uintptr_t)(lk) + 2 * FW_NSLOTS)
#define LP2(lk)         FW_U16((uintptr_t)(lk) + 2 * FW_SLOT_PARAM2)

/* the steps as the generator writes them, summed up (changed since?) */
static uint32_t track_sum(const uint8_t *blk)
{
    uint32_t h = 2166136261u;
    for (int s = 0; s < 16; s++) {
        const uint8_t *r = blk + FW_STEP_SIZE * s, *lk = LOCK(blk, s);
        h = (h ^ r[0]) * 16777619u;
        h = (h ^ r[7]) * 16777619u;
        h = (h ^ (LMASK(lk) >> FW_SLOT_PARAM2 & 1 ? LP2(lk) : 0x10000u)) * 16777619u;
    }
    return h;
}

static void snap_take(snap_t *u, uint8_t *blk)
{
    u->blk = blk;
    u->mask = 0;
    for (int s = 0; s < 16; s++) {
        const uint8_t *r = blk + FW_STEP_SIZE * s, *lk = LOCK(blk, s);
        u->on[s] = r[0];
        u->note[s] = r[6];
        u->vel[s] = r[7];
        u->p2[s] = LP2(lk);
        if (LMASK(lk) >> FW_SLOT_PARAM2 & 1)
            u->mask |= (uint16_t)(1u << s);
    }
}

static void snap_put(const snap_t *u)
{
    uint32_t pm = pk_irq_off();
    for (int s = 0; s < 16; s++) {
        uint8_t *r = u->blk + FW_STEP_SIZE * s, *lk = LOCK(u->blk, s);
        r[0] = u->on[s];
        r[6] = u->note[s];
        r[7] = u->vel[s];
        LP2(lk) = u->p2[s];
        if (u->mask >> s & 1)
            LMASK(lk) |= (uint16_t)(1u << FW_SLOT_PARAM2);
        else
            LMASK(lk) &= (uint16_t)~(1u << FW_SLOT_PARAM2);
    }
    pk_irq_restore(pm);
}

static void save_undo(int v, uint8_t *blk, int chr)
{
    undo.kind = 1;
    undo.chr = (uint8_t)chr;
    undo.voice = (uint8_t)v;
    snap_take(&undo.s, blk);
}

/* a step written: on (velocity, PARAM2 lock to `slice`, or no lock: -1) or off */
static void put_step(uint8_t *blk, int s, int on, int slice, int vel)
{
    uint8_t *r = blk + FW_STEP_SIZE * s, *lk = LOCK(blk, s);
    if (!on) {
        r[0] = 0;
        LMASK(lk) &= (uint16_t)~(1u << FW_SLOT_PARAM2);
        return;
    }
    r[0] = 1;
    if (!r[6])
        r[6] = 36;
    r[7] = (uint8_t)vel;
    if (slice >= 0) {
        LP2(lk) = (uint16_t)(bm_p2_of_slice(slice, nsl()) << 4);
        LMASK(lk) |= (uint16_t)(1u << FW_SLOT_PARAM2);
    } else {
        LMASK(lk) &= (uint16_t)~(1u << FW_SLOT_PARAM2);
    }
}

/* what RUN plays at step s without a trigger (as the engine): the slice starting there moved by
 * the last jump, else the one playing runs on (the loop's first step: the slice there) */
static int natural(int s, int first, int offset, int playing)
{
    int k0 = starts_at(s);
    if (k0 >= 0)
        return wrap_n(k0 + offset, nsl());
    return s == first || playing < 0 ? cover_at(s) : playing;
}

/* the bar into voice v's track. RUN / GENERATE: a trigger only where the break wouldn't play that
 * slice anyway (it carries on from each jump; from the loop's first step in place) or where the
 * step plays other than plain; CHOP: each hit */
static void write_line(int v, const line_t *l)
{
    uint8_t *blk = track_block(v);
    if (!blk)
        return;
    int first = blk[FW_BLK_FIRST] & 15, last = blk[FW_BLK_LAST] & 15, ns = nsl();
    int run = algo_run(v), offset = 0, playing = -1;
    uint32_t pm = pk_irq_off();
    for (int s = 0; s < 16; s++) {
        if (s == first)
            offset = 0;
        int on = l->on[s];
        if (run && s >= first && s <= last) {
            int nat = natural(s, first, offset, playing);
            on = on && (l->slice[s] != nat || l->kind[s] != BM_V_PLAIN);
            if (on) {
                offset = wrap_n(l->slice[s] - cover_at(s), ns);
                playing = l->slice[s];
            } else {
                playing = nat;
            }
        } else if (run) {
            on = 0;
        }
        put_step(blk, s, on, l->slice[s], BM_VEL_OF[l->kind[s]]);
    }
    pk_irq_restore(pm);
}

/* the steps as they are: on (CHOP: the hits; RUN: the triggers and the slices' own starts), the
 * slice each plays, kind */
static void read_snap(int v, const snap_t *u, line_t *l)
{
    int first = u->blk[FW_BLK_FIRST] & 15, run = algo_run(v), offset = 0, playing = -1, ns = nsl();
    for (int s = 0; s < 16; s++) {
        if (s == first)
            offset = 0;
        int on = u->on[s] == 1, sl = run ? natural(s, first, offset, playing) : cover_at(s);
        if (on) {
            int z = u->mask >> s & 1 ? bm_p2_zone(u->p2[s] >> 4, ns) : 0;
            sl = z ? z - 1 : cover_at(s);
            if (run)
                offset = wrap_n(sl - cover_at(s), ns);
        }
        playing = sl;
        l->on[s] = (uint8_t)(run ? (on || starts_at(s) >= 0) : on);
        l->slice[s] = (uint8_t)sl;
        l->kind[s] = (uint8_t)(on ? bm_vel_kind(u->vel[s]) : BM_V_PLAIN);
    }
}

static void read_line(int v, uint8_t *blk, line_t *l)
{
    snap_t u;
    snap_take(&u, blk);
    read_snap(v, &u, l);
}

/* Keep rhythm: the steps that are on stay on, as they are (ghost, rolled ...), each with another
 * slice: of its kind, or any, the wilder the character the more often. Slices in a row within a
 * beat move together (a piece stays a piece). */
static void keep_rhythm(int v, uint8_t *blk, int chr)
{
    static const uint8_t ANY[BM_NCHAR] = {0, 0, 10, 10, 15, 40, 20, 70};
    line_t now;
    int prev = -1, from = 0, to = 0, ns = nsl(), run = algo_run(v);
    read_line(v, blk, &now);
    uint32_t pm = pk_irq_off();
    for (int s = 0; s < 16; s++) {
        uint8_t *r = blk + FW_STEP_SIZE * s;
        if (r[0] != 1)
            continue;
        int cur = now.slice[s];
        int joined = prev >= 0 && prev / 4 == s / 4 && starts_at(s) >= 0 &&
                     starts_at(s) == starts_at(prev) + 1 && cur == from + 1;
        to = joined ? wrap_n(to + 1, ns) : pick_other(cur, run ? cover_at(s) : -1, chance(ANY[chr]));
        put_step(blk, s, 1, to, r[7]);
        from = cur;
        prev = s;
    }
    pk_irq_restore(pm);
}

/* Vary: 4 to 6 of the steps that play (half of them at most), each another slice, of its kind if
 * there is one, played as the character might */
static void vary_line(int v, const snap_t *from, int chr)
{
    line_t l, now;
    int idx[16], n = 0;
    make(&l, chr);
    read_snap(v, from, &now);
    for (int s = 0; s < 16; s++)
        if (now.on[s])
            idx[n++] = s;
    int todo = 4 + rr(3), most = (n + 1) / 2;
    for (int i = todo < most ? todo : most; i > 0; i--) {
        int j = rr(n), s = idx[j];
        idx[j] = idx[--n];
        now.slice[s] = (uint8_t)pick_other(now.slice[s], -1, 0);
        now.kind[s] = l.kind[s];
    }
    write_line(v, &now);
}

/* ---- auto-change ------------------------------------------------------------------------------- */

/* we changed the track ourselves (its sum was `was`): undo still goes back to before the patterns tried */
static void still_browsing(const uint8_t *blk, uint32_t was)
{
    if (undo.kind == 1 && undo.browse && undo.s.blk == blk && undo.left == was)
        undo.left = track_sum(blk);
}

/* the pattern being varied back on its track, unless the track has changed since */
static void auto_back(int v)
{
    snap_t *b = &auto_base[v];
    if (b->blk && track_sum(b->blk) == auto_left[v]) {
        snap_put(b);
        still_browsing(b->blk, auto_left[v]);
    }
    b->blk = 0;
}

static void auto_change(int v)
{
    uint8_t *blk = track_block(v);
    snap_t *b = &auto_base[v];
    if (!blk)
        return;
    if (b->blk != blk)                  /* another pattern plays: the last one as it was */
        auto_back(v);
    uint32_t was = track_sum(blk);
    if (!b->blk || was != auto_left[v])
        snap_take(b, blk);
    seed();
    vary_line(v, b, bm_cur[1 + v] & 7);
    auto_left[v] = track_sum(blk);
    still_browsing(blk, was);
}

/* ---- the pattern memories --------------------------------------------------------------------------- */

static void mem_store(int v, uint8_t *blk, int i)
{
    line_t l;
    mem_t *m = &bm_mem[i];
    read_line(v, blk, &l);
    for (int s = 0; s < 16; s++)
        m->step[s] = (uint8_t)(l.slice[s] | l.kind[s] << 4 | l.on[s] << 7);
    m->chr = bm_cur[1 + v] & 7;
    m->ns = (uint8_t)nsl();
    mem_dirty = 1;
}

static void mem_recall(int v, int i)
{
    const mem_t *m = &bm_mem[i];
    line_t l;
    for (int s = 0; s < 16; s++) {
        int sl = m->step[s] & 15, kind = m->step[s] >> 4 & 7;
        l.on[s] = m->step[s] >> 7;
        l.slice[s] = (uint8_t)(m->ns == nsl() ? sl : cover_at((sl * 16 / m->ns) & 15));    /* another cut: the same place */
        l.kind[s] = (uint8_t)(kind < BM_NVEL ? kind : BM_V_PLAIN);
    }
    write_line(v, &l);
    bm_cur[1 + v] = (uint8_t)((bm_cur[1 + v] & ~7) | (m->chr & 7));
    mark(v);
}

static void action(int v, int a, int i)
{
    uint8_t *blk = track_block(v);
    if (a >= A_RECALL && a <= A_ERASE && mem_bank != bank_now + 1)
        mem_load();
    if (a == A_AUTO_OFF) {
        auto_back(v);
        return;
    }
    if (a == A_ERASE) {
        if (bm_mem[i].ns) {
            bm_mem[i].ns = 0;
            mem_dirty = 1;
        }
        return;
    }
    if (a == A_STORE) {
        if (blk) {
            mem_store(v, blk, i);
            mem_sel[v] = (uint8_t)(i + 1);
            mem_blk[v] = blk;
        }
        return;
    }
    if (a == A_RECALL && !bm_mem[i].ns)
        return;
    mem_sel[v] = 0;
    if (a == A_UNDO) {
        if (undo.kind == 1 && undo.voice == v && undo.s.blk == blk) {
            snap_put(&undo.s);
            bm_cur[1 + v] = (uint8_t)((bm_cur[1 + v] & ~7) | undo.chr);
            mark(v);
        }
        undo.kind = 0;
        return;
    }
    if (!blk)
        return;
    seed();
    int chr = bm_cur[1 + v] & 7, any = 0;
    for (int s = 0; s < 16; s++)
        any |= blk[FW_STEP_SIZE * s] == 1;
    if (a == A_RHYTHM && !any)          /* no rhythm to keep */
        a = A_NEW;
    /* patterns tried in a row (characters, memories): undo keeps the track from before the first */
    int browse = a == A_NEW || a == A_RECALL;
    if (!(browse && undo.kind == 1 && undo.browse && undo.voice == v && undo.s.blk == blk &&
          undo.left == track_sum(blk)))
        save_undo(v, blk, chr_was[v]);
    undo.browse = (uint8_t)browse;
    if (a == A_CLEAR) {                 /* every step off (RUN: the break as it is; CHOP: silent) */
        uint32_t pm = pk_irq_off();
        for (int s = 0; s < 16; s++)
            put_step(blk, s, 0, -1, 0);
        pk_irq_restore(pm);
    } else if (a == A_RHYTHM) {
        keep_rhythm(v, blk, chr);
    } else if (a == A_VARY) {
        snap_t now;
        snap_take(&now, blk);
        vary_line(v, &now, chr);
    } else if (a == A_RECALL) {
        mem_recall(v, i);
        mem_sel[v] = (uint8_t)(i + 1);
        mem_blk[v] = blk;
    } else {
        line_t l;
        make(&l, chr);
        write_line(v, &l);
    }
    undo.left = track_sum(blk);
}

/* ---- the main loop --------------------------------------------------------------------------- */

void PK_NEXT(pk_bm_main_loop)(void);

void pk_bm_main_loop(void)
{
    PK_NEXT(pk_bm_main_loop)();
    if (pending) {
        uint32_t p = pending - 1;
        pending = 0;
        action((int)(p >> 8), (int)(p & 15), (int)(p >> 4 & 15));
    }
    if (auto_due) {
        uint32_t pm = pk_irq_off(), d = auto_due;
        auto_due = 0;
        pk_irq_restore(pm);
        for (int v = 0; v < 4; v++)
            if ((d >> v & 1) && auto_n[v])
                auto_change(v);
    }
    int any = 0;
    for (int v = 0; v < 4; v++) {
        any |= ours(v);
        if (auto_n[v] && !ours(v)) {    /* the voice runs another engine now */
            auto_n[v] = 0;
            auto_back(v);
        }
    }
    if (mem_dirty)
        mem_save();
    if (any && mem_bank != bank_now + 1)
        mem_load();
    if (dirty)
        flush();
    if (avail_bank != bank_now + 1 && lstate == L_IDLE)
        refresh_avail();
    load_step();
    int want_cut = (bm_cur[0] >> 4) & 3;     /* the cut changed (page, kit): the break in RAM cut again */
    if (lstate == L_IDLE && BM->ready && loaded == (bm_cur[0] & 15) + 256 * (int32_t)bank_now + 1 &&
        BM->cut != want_cut)
        cut_break(want_cut);
    if (seq()[FW_SEQ_PLAY] != 1)        /* stopped (the ticks may not run): tell the M7 */
        for (int v = 0; v < 4; v++)
            if (sent_play[v]) {
                sent_play[v] = 0;
                last_step[v] = -1;
                send_step(v, 0, 0);
            }
}

/* ---- the configuration page ------------------------------------------------------------------- */

static void ask(int v, int a, int i)          /* i: the memory */
{
    uint32_t pm = pk_irq_off();
    pending = 1u + ((uint32_t)v << 8 | (uint32_t)i << 4 | (uint32_t)a);
    pk_irq_restore(pm);
}

int pk_bm_page_key(const uint8_t *evt)
{
    if (evt[1] != FW_EV_DOWN && evt[1] != FW_EV_UP)
        return 0;
    int k = evt[0], down = evt[1] == FW_EV_DOWN, v = (int)editing;
    if (k < 0x40) {
        int row = k / 16, col = k % 16;
        if ((row == 1 && col < BM_NPAD) || (row == 3 && col == 11)) {   /* a pad, the fill: while held */
            uint16_t b = (uint16_t)(1u << (row == 1 ? col : BM_PAD_FILL));
            bm_pads[v] = down ? (uint16_t)(bm_pads[v] | b) : (uint16_t)(bm_pads[v] & ~b);
            mark(v);
            return 1;
        }
        if (row == 3 && col >= 12) {            /* an action: on release; held: undo */
            if (down) {
                act_key = (uint32_t)k + 1;
                act_at = fw_get_tick();
                act_done = 0;
            } else if ((uint32_t)k + 1 == act_key) {
                if (!act_done) {
                    chr_was[v] = bm_cur[1 + v] & 7;
                    ask(v, col - 12, 0);
                }
                act_key = 0;
            }
            return 1;
        }
        if (!down)
            return 1;
        if (row == 0) {                         /* the break */
            bm_cur[0] = (uint8_t)col;
        } else if (row == 1) {                  /* auto-change: every 1, 2, 4, 8, 16 bars; again: off */
            int n = col - BM_NPAD + 1;
            auto_bars[v] = 0;
            if (auto_n[v] == n) {
                auto_n[v] = 0;
                ask(v, A_AUTO_OFF, 0);
            } else {
                auto_n[v] = (uint8_t)n;
            }
        } else if (row == 2) {                  /* a memory: played; with REC stored, with CLEAR emptied */
            chr_was[v] = bm_cur[1 + v] & 7;
            ask(v, fw_key_held(FW_KEY_REC) ? A_STORE : fw_key_held(FW_KEY_CLEAR) ? A_ERASE : A_RECALL, col);
        } else if (col < 8) {                   /* the character: a new pattern in it */
            chr_was[v] = bm_cur[1 + v] & 7;
            bm_cur[1 + v] = (uint8_t)((bm_cur[1 + v] & ~7) | col);
            mark(v);
            ask(v, A_NEW, 0);
        } else if (col < 10) {                  /* pitch: repitch / keep length */
            bm_cur[1 + v] = (uint8_t)((bm_cur[1 + v] & 7) | (col == 9 ? 8 : 0));
            mark(v);
        } else if (col == 10) {                 /* the cut: 16, 8, 4, Mix, 16 ... (the main loop cuts) */
            int c = ((bm_cur[0] >> 4) + 1) & 3;
            bm_cur[0] = (uint8_t)((bm_cur[0] & 15) | c << 4);
        }
        return 1;
    }
    if (k == FW_KEY_REC || k == FW_KEY_CLEAR)   /* held for the memories: nothing of their own here */
        return 1;
    if (k == FW_KEY_SHUFFLE) {
        if (down)
            fw_set_mode(FW_MODE_MAIN);
        return 1;
    }
    if (k == FW_KEY_SHIFT || k == FW_KEY_KIT || k == FW_KEY_MOD) {
        if (down)
            fw_set_mode(PK_PAGE_ENGINES);
        return 1;
    }
    return 0;                                   /* the trigger keys play; other page buttons leave */
}

void pk_bm_page_enter(void)
{
    if (fw_get_mode() == PK_PAGE_BREAK_MAKER && pk_vm_settings_voice < 4)
        editing = pk_vm_settings_voice;
    if (editing > 3)
        editing = 0;
    active = 1;
    act_key = 0;
}

void pk_bm_page_draw(void)
{
    if (act_key && !act_done && fw_get_tick() - act_at >= UNDO_MS) {
        act_done = 1;
        ask((int)editing, A_UNDO, 0);
    }
    int v = (int)editing;
    for (int k = 0; k < 0x40; k++) {
        int row = k / 16, col = k % 16, lv = 0;
        if (row == 0)
            lv = col == (bm_cur[0] & 15) ? LED_ON : (avail >> col & 1 ? LED_DIM : 0);
        else if (row == 1 && col < BM_NPAD)
            lv = bm_pads[v] >> col & 1 ? LED_ON : LED_DIM;
        else if (row == 1)
            lv = auto_n[v] == col - BM_NPAD + 1 ? LED_ON : LED_DIM;
        else if (row == 2)
            lv = mem_bank != bank_now + 1 || !bm_mem[col].ns ? 0
                 : mem_sel[v] == col + 1 && mem_blk[v] == track_block(v) ? LED_ON : LED_DIM;
        else if (col < 8)
            lv = col == (bm_cur[1 + v] & 7) ? LED_ON : LED_DIM;
        else if (col < 10)
            lv = (col == 9) == ((bm_cur[1 + v] >> 3) & 1) ? LED_ON : LED_DIM;
        else if (col == 10) {                   /* the cut: 16 bright, 8 medium, 4 dim, Mix blinking */
            static const uint8_t CUT_LED[3] = {LED_ON, LED_MID, LED_DIM};
            int c = (bm_cur[0] >> 4) & 3;
            lv = c < 3 ? CUT_LED[c] : ((fw_get_tick() >> 8) & 1 ? LED_ON : 0);
        }
        else if (col == 11)
            lv = bm_pads[v] >> BM_PAD_FILL & 1 ? LED_ON : LED_DIM;
        else if (col >= 12)
            lv = (uint32_t)k + 1 == act_key ? LED_ON : LED_DIM;
        fw_set_led(k, (uint8_t)lv);
    }
}

void pk_bm_page_leave(void)
{
    active = 0;
    int v = (int)editing;
    if (bm_pads[v]) {                      /* a pad still held: let go */
        bm_pads[v] = 0;
        mark(v);
    }
    int bank = FW_U8(SYM_bank_number), kit = current_kit();
    if (kit < 0 || kit >= NKITS)
        return;
    for (int i = 0; i < NREC; i++)
        if (bm_kit_rec[kit][i] != bm_cur[i] || !(kit_ok[kit / 32] >> (kit % 32) & 1)) {
            pk_store_save_kit(bank, kit);
            return;
        }
}
