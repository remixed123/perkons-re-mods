/* Stone: a fifths pad through a gritty tape delay (M7).
 *
 * An extra voice-map engine ("stone"): voice-map builds one in an output's arena with
 * pk_st_build(). The object is cVoice-compatible, as Zibens: the fields the firmware
 * writes sit at the stock offsets, and the vtable has trigger, init, update and render.
 *
 *   TUNE (param 0)    root note in semitones, 4 octaves from C1
 *   DECAY (param 1)   amplitude decay, the stock voices' curve (max = no decay); the
 *                     attack lengthens with it, so long notes swell in
 *   PARAM1 (param 2)  harmonics: a low-pass over the saws, near-sines to full saws
 *   PARAM2 (param 3)  bloom: feedback, wow and drift, darker repeats; the right half
 *                     ring-modulates the repeats at the root and self-oscillates
 *   ALGO              voicing: 5th / 5th + octave / 5th + 9th (positions 1 / 2 / 3)
 *   MODE              delay time: 1/8 / dotted 1/8 / 1/4 of the tempo (positions 1 / 2 / 3)
 *   trigger note      transposes: + (note - 36) semitones, as on the stock voices
 *
 * Each chord tone is two detuned saws, drifting slowly against each other. The tape is
 * an 8-bit companded line at 12 kHz in the arena (~1.3 s), read with modulation and fed
 * back through a soft saturator and a darkening low-pass. The M4 sends the tempo
 * (pk_st_tempo); a delay too long for the line halves until it fits. */
#include <stdint.h>
#include "fw_m7.h"
#include "pk7_host.h"

#define SR              48000.0f
#define DL_DIV          4                   /* the tape runs at SR / 4 */
#define DSR             (SR / DL_DIV)
#define DL_LEN          15616               /* tape samples: ~1.3 s */
#define DL_MARGIN       160                 /* modulation room at the long end */
#define NOTE_REF        36
#define BASE_NOTE       24                  /* TUNE at minimum: C1 */
#define SEMIS           48
#define HYST            0.2f
#define LEVEL           8000.0f
#define PI              3.14159265f
#define MAGIC           0x53544f4eu         /* 'STON' */
#define MAX_SAWS        6
#define GRIT            1.8f                /* tape saturation drive (unity for small signals) */
#define WET             0.5f
#define MU_BIAS         132
#define MU_CLIP         32635

enum { POS1 = 1, POS2 = 0, POS3 = 2 };
enum { IDLE, ATTACK, DECAY, TAIL };

/* the tempo the M4 sent (BPM; 0 = none yet: 120) */
static volatile float st_bpm;

typedef struct {
    float a, z1;
} pole_t;

typedef struct {
    float g, k, s1, s2;                     /* TPT state-variable low-pass */
} svf_t;

typedef struct {
    const cVoice_vtbl *vtbl;            /* +0x00 */
    uint8_t algo, mode, velocity, note; /* +0x04 .. +0x07 (written by the firmware) */
    uint32_t magic;                     /* +0x08 */
    int32_t *param[4];                  /* +0x0c TUNE, DECAY, PARAM1, PARAM2 */
    uint8_t base_pad[0xb8 - 0x1c];
    uint8_t mute;                       /* +0xb8 (written by the firmware) */
    uint8_t pad[3];
    int32_t gain;                       /* +0xbc mute fade, cVoice_tick_mute_fade */
    /* ---- ours: the pad ---- */
    float phase[MAX_SAWS], base_inc[MAX_SAWS], inc[MAX_SAWS], mix[MAX_SAWS];
    int32_t saws;
    float env, att, dec, amp;
    float step_pos;
    int32_t stage;
    svf_t f1, f2;
    float chorus;                       /* detune LFO phase */
    /* ---- the tape ---- */
    float dly, dly_target;              /* delay in tape samples (gliding to the target) */
    float wow_ph, flt_ph, wow_d, flt_d, drift_d;
    float drift_tgt, drift1, drift2;
    int32_t drift_n;
    float feedback, fb_a;
    float ring, car_ph, car_inc;        /* ring modulation in the feedback, its carrier */
    float tin1, tin2;                   /* tape input low-pass (48 kHz) */
    float fb_lp, fb_hp;                 /* feedback low-pass, high-pass state */
    float wy0, wy1, wlp;                /* tape output, upsampled */
    int32_t quiet;                      /* tape samples since anything audible went by */
    int32_t sub, w;
    uint32_t rng;
    int8_t line[DL_LEN];
} st_t;

_Static_assert(__builtin_offsetof(st_t, algo) == OFF_cVoice_algo, "algo");
_Static_assert(__builtin_offsetof(st_t, mode) == OFF_cVoice_mode, "mode");
_Static_assert(__builtin_offsetof(st_t, velocity) == OFF_cVoice_velocity, "velocity");
_Static_assert(__builtin_offsetof(st_t, note) == OFF_cVoice_accent, "note (accent)");
_Static_assert(__builtin_offsetof(st_t, param) == OFF_cVoice_param_ptrs, "param pointers");
_Static_assert(__builtin_offsetof(st_t, mute) == OFF_cVoice_mute, "mute");
_Static_assert(__builtin_offsetof(st_t, gain) == OFF_cVoice_gain, "gain");
_Static_assert(sizeof(st_t) <= 0x4000, "fits a voice-map arena");

/* ---- small maths (no libm) --------------------------------------------------------- */

static inline float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

/* 2^x, |x| < 100 (as Zibens) */
static float exp2f_(float x)
{
    float r = x + 0.5f;
    float fi = (float)(int32_t)r;
    if (fi > r)
        fi -= 1.0f;
    float f = x - fi;
    float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f +
              f * (0.00133336f + f * (0.00015404f + f * 0.00001525f))))));
    union { uint32_t u; float v; } e = {(uint32_t)((int32_t)fi + 127) << 23};
    return p * e.v;
}

/* sin(2*pi*p), p in [0, 1) */
static float sin2pi(float p)
{
    float x = p < 0.5f ? p : p - 1.0f;
    x *= 2.0f * PI;
    if (x > 0.5f * PI)
        x = PI - x;
    else if (x < -0.5f * PI)
        x = -PI - x;
    float x2 = x * x;
    return x * (1.0f - x2 * (1.0f / 6 - x2 * (1.0f / 120 - x2 * (1.0f / 5040))));
}

static inline float tanf_(float x)
{
    float x2 = x * x;
    return x * (15.0f - x2) / (15.0f - 6.0f * x2);
}

static inline float tanh_(float x)
{
    if (x > 3.0f)
        return 1.0f;
    if (x < -3.0f)
        return -1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

static inline float blep(float t, float dt)
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

static inline float knob(const st_t *z, int k)
{
    return clampf((float)*z->param[k] * (1.0f / 4095.0f), 0.0f, 1.0f);
}

static inline uint32_t xorshift(st_t *z)
{
    uint32_t x = z->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return z->rng = x;
}

/* ---- the tape's 8-bit words: G.711 mu-law magnitudes, signed (0 is silence) ------------ */

static inline int8_t mu_enc(float x)
{
    int32_t v = (int32_t)(x * 32767.0f);
    int neg = v < 0;
    uint32_t m = (uint32_t)(neg ? -v : v);
    if (m > MU_CLIP)
        m = MU_CLIP;
    m += MU_BIAS;
    int seg = 31 - __builtin_clz(m) - 7;
    int code = (seg << 4) | ((m >> (seg + 3)) & 15);
    return (int8_t)(neg ? -code : code);
}

static inline float mu_dec(int8_t c)
{
    int m = c < 0 ? -c : c;
    int seg = m >> 4;
    float v = (float)(((((m & 15) << 3) + MU_BIAS) << seg) - MU_BIAS) * (1.0f / 32767.0f);
    return c < 0 ? -v : v;
}

/* ---- control (per block) ------------------------------------------------------------ */

/* DECAY knob -> T60 seconds, the stock voices' curve (as Zibens); 0 = hold */
static float decay_t60(float d)
{
    static const float t0[4] = {0.077f, 0.39f, 2.0f, 12.0f};
    static const float oct[4] = {2.3405f, 2.3584f, 2.5850f, 4.0f};
    if (d >= 0.99f)
        return 0.0f;
    float x = d * 4.0f;
    int i = x >= 3.0f ? 3 : (int)x;
    float t = x - (float)i;
    if (i == 3)
        t = (d - 0.75f) / 0.24f;
    return t0[i] * exp2f_(t * oct[i]);
}

static void svf_set(svf_t *f, float fc, float q)
{
    f->g = tanf_(PI * fc / SR);
    f->k = 1.0f / q;
}

/* delay time for the tempo and MODE, halved until it fits the tape */
static float delay_target(const st_t *z)
{
    float bpm = st_bpm > 1.0f ? st_bpm : 120.0f;
    float beats = z->mode == POS1 ? 0.5f : (z->mode == POS3 ? 1.0f : 0.75f);
    float d = 60.0f / bpm * beats * DSR;
    while (d > (float)(DL_LEN - DL_MARGIN))
        d *= 0.5f;
    return d;
}

static void update(cVoice *v)
{
    st_t *z = (st_t *)v;
    if (z->magic != MAGIC)
        return;

    /* TUNE: semitones with hysteresis */
    float pos = knob(z, 0) * (float)SEMIS;
    if (z->step_pos < 0.0f || pos > z->step_pos + 0.5f + HYST || pos < z->step_pos - 0.5f - HYST)
        z->step_pos = (float)(int32_t)(pos + 0.5f);
    int note = z->note ? z->note : NOTE_REF;
    float root = (float)(BASE_NOTE + (int)z->step_pos + note - NOTE_REF);

    /* voicing: root, fifth and (positions 2, 3) the octave or the ninth */
    static const float level[3] = {1.0f, 0.8f, 0.55f};
    float top = z->algo == POS2 ? 12.0f : (z->algo == POS3 ? 14.0f : 0.0f);
    int tones = top > 0.0f ? 3 : 2;
    float norm = 0.0f;
    for (int t = 0; t < tones; t++) {
        float semi = t == 0 ? 0.0f : (t == 1 ? 7.0f : top);
        float hz = 440.0f * exp2f_((root + semi - 69.0f) * (1.0f / 12.0f));
        float inc = clampf(hz, 8.0f, 12000.0f) / SR;
        for (int s = 0; s < 2; s++) {
            z->base_inc[2 * t + s] = inc;
            z->mix[2 * t + s] = level[t];
            norm += level[t];
        }
    }
    for (int i = 0; i < 2 * tones; i++)
        z->mix[i] *= 2.0f / norm;
    z->saws = 2 * tones;

    /* PARAM1: the low-pass from just above the top tone to ~70x it */
    float top_hz = z->base_inc[2 * tones - 1] * SR;
    float fc = clampf(top_hz * 1.25f * exp2f_(knob(z, 2) * 6.2f), 30.0f, 0.35f * SR);
    svf_set(&z->f1, fc, 0.54f);
    svf_set(&z->f2, fc, 1.31f);                 /* the two make a 4-pole Butterworth */

    /* envelope: DECAY, and an attack that grows with it */
    float t60 = decay_t60(knob(z, 1));
    z->dec = t60 > 0.0f ? exp2f_(-9.965784f / (t60 * SR)) : 1.0f;
    float ta = t60 > 0.0f ? clampf(0.004f + 0.06f * t60, 0.004f, 0.8f) : 0.8f;
    z->att = 1.0f - exp2f_(-2.5849625f / (ta * SR));

    /* PARAM2: bloom. The left half: more repeats, a little more wow. The right half: the
     * repeats ring-modulated at the root (sidebands on the chord's harmonic grid), and
     * feedback past unity near the end: the tape rings on by itself, held by the saturator */
    float b = knob(z, 3);
    float b15 = b * b * 0.5f + b * 0.5f;
    z->feedback = b < 0.5f ? 0.42f + 0.56f * b : 0.70f + 1.40f * (b - 0.5f);
    z->ring = clampf((b - 0.5f) * 2.5f, 0.0f, 1.0f);
    z->car_inc = clampf(z->base_inc[0] * DL_DIV, 0.0f, 0.45f);    /* the root, at the tape's rate */
    z->wow_d = (0.15f + 1.85f * b15) * 0.001f * DSR;
    z->flt_d = (0.04f + 0.20f * b) * 0.001f * DSR;
    z->drift_d = (0.10f + 1.1f * b15) * 0.001f * DSR;
    float w = 2.0f * PI * 4200.0f * exp2f_(-1.2f * b) / DSR;
    z->fb_a = w / (1.0f + w);

    z->dly_target = delay_target(z);
}

static void trigger(cVoice *v)
{
    st_t *z = (st_t *)v;
    if (z->magic != MAGIC)
        return;
    if (z->stage == IDLE) {
        z->f1.s1 = z->f1.s2 = z->f2.s1 = z->f2.s2 = 0.0f;
        z->dly = z->dly_target = delay_target(z);   /* nothing on the tape to bend: no glide */
    }
    z->amp = (float)z->velocity * (1.0f / 127.0f);
    z->stage = ATTACK;                  /* from the current level, saws free-running */
}

static void init(cVoice *v)
{
    st_t *z = (st_t *)v;
    z->magic = MAGIC;
    z->env = 0.0f;
    z->stage = IDLE;
    z->amp = 1.0f;
    z->step_pos = -1.0f;
    z->rng = 0x9e3779b9u;
    for (int i = 0; i < MAX_SAWS; i++)
        z->phase[i] = (float)i * 0.37f - (float)(int32_t)((float)i * 0.37f);
    update(v);
    z->dly = z->dly_target;
}

/* ---- audio ---------------------------------------------------------------------------- */

static inline float svf_lp(svf_t *f, float x)
{
    float g = f->g, k = f->k;
    float hp = (x - (g + k) * f->s1 - f->s2) / (1.0f + g * (g + k));
    float bp = g * hp + f->s1;
    f->s1 = g * hp + bp;
    float lp = g * bp + f->s2;
    f->s2 = g * bp + lp;
    return lp;
}

/* one tape sample (12 kHz): the modulated read, then feedback and input written back */
static void tape_tick(st_t *z)
{
    z->dly += (z->dly_target - z->dly) * (1.0f / (0.15f * DSR));    /* the head glides */

    z->wow_ph += 0.5f / DSR;
    if (z->wow_ph >= 1.0f)
        z->wow_ph -= 1.0f;
    z->flt_ph += 5.7f / DSR;
    if (z->flt_ph >= 1.0f)
        z->flt_ph -= 1.0f;
    if (--z->drift_n <= 0) {                    /* a new drift target every 0.7..1.0 s */
        z->drift_n = 8400 + (int32_t)(xorshift(z) & 4095);
        z->drift_tgt = (float)(int32_t)xorshift(z) * (1.0f / 2147483648.0f);
    }
    z->drift1 += (z->drift_tgt - z->drift1) * (1.0f / 3000.0f);
    z->drift2 += (z->drift1 - z->drift2) * (1.0f / 3000.0f);

    float d = z->dly + z->wow_d * sin2pi(z->wow_ph) + z->flt_d * sin2pi(z->flt_ph) +
              z->drift_d * z->drift2;
    d = clampf(d, 2.0f, (float)(DL_LEN - 2));
    float rp = (float)z->w - d;
    if (rp < 0.0f)
        rp += (float)DL_LEN;
    int i = (int)rp;
    float f = rp - (float)i;
    int j = i + 1 >= DL_LEN ? 0 : i + 1;
    float a = mu_dec(z->line[i]);
    float y = a + (mu_dec(z->line[j]) - a) * f;

    z->fb_lp += (y - z->fb_lp) * z->fb_a;       /* repeats darken */
    z->fb_hp += (z->fb_lp - z->fb_hp) * (2.0f * PI * 90.0f / DSR);
    float fb = z->fb_lp - z->fb_hp;
    if (z->ring > 0.0f) {
        z->car_ph += z->car_inc;
        if (z->car_ph >= 1.0f)
            z->car_ph -= 1.0f;
        fb += (fb * sin2pi(z->car_ph) * 1.41421356f - fb) * z->ring;   /* same power */
    }
    float s = z->tin2 + fb * z->feedback;
    z->line[z->w] = mu_enc(tanh_(GRIT * s) * (1.0f / GRIT));
    if (++z->w >= DL_LEN)
        z->w = 0;

    z->wy0 = z->wy1;
    z->wy1 = fb;
    float m = (fb < 0.0f ? -fb : fb) + (s < 0.0f ? -s : s);
    z->quiet = m > 3e-5f ? 0 : z->quiet + 1;
}

static int16_t render(cVoice *v)
{
    st_t *z = (st_t *)v;
    fw_tick_mute_fade(v);
    if (z->magic != MAGIC || z->stage == IDLE)
        return 0;

    float dry = 0.0f;
    if (z->stage != TAIL) {
        if (z->stage == ATTACK) {
            z->env += (1.2f - z->env) * z->att;
            if (z->env >= 1.0f) {
                z->env = 1.0f;
                z->stage = DECAY;
            }
        } else {
            z->env *= z->dec;
            if (z->env < 1e-5f) {
                z->env = 0.0f;
                z->stage = TAIL;
            }
        }
        float x = 0.0f;
        for (int i = 0; i < z->saws; i++) {
            float p = z->phase[i], dt = z->inc[i];
            x += (2.0f * p - 1.0f - blep(p, dt)) * z->mix[i];
            p += dt;
            z->phase[i] = p >= 1.0f ? p - 1.0f : p;
        }
        dry = svf_lp(&z->f2, svf_lp(&z->f1, x)) * z->env * z->amp;
    }

    z->tin1 += (dry - z->tin1) * 0.42f;         /* ~4 kHz, twice: before the 12 kHz tape */
    z->tin2 += (z->tin1 - z->tin2) * 0.42f;
    if (++z->sub >= DL_DIV) {
        z->sub = 0;
        /* the chorus: each pair of saws drifts +-(4..8) cents against each other */
        z->chorus += 0.23f / DSR;
        if (z->chorus >= 1.0f)
            z->chorus -= 1.0f;
        float c1 = sin2pi(z->chorus), c2 = sin2pi(z->chorus < 0.75f ? z->chorus + 0.25f : z->chorus - 0.75f);
        for (int i = 0; i < z->saws; i++) {
            float c = (i & 2) ? c2 : c1;
            float cents = (i & 1 ? 6.0f : -6.0f) * (1.0f + 0.35f * c);
            z->inc[i] = z->base_inc[i] * (1.0f + 0.000578f * cents);
        }
        tape_tick(z);
        if (z->stage == TAIL && (float)z->quiet > z->dly + (float)DL_MARGIN) {   /* a pass of silence */
            z->stage = IDLE;
            z->wy0 = z->wy1 = z->wlp = 0.0f;
            return 0;
        }
    }
    float wet = z->wy0 + (z->wy1 - z->wy0) * ((float)z->sub * (1.0f / DL_DIV));
    z->wlp += (wet - z->wlp) * 0.5f;            /* smooths the 12 kHz steps */

    float out = clampf((dry + z->wlp * WET) * LEVEL, -32767.0f, 32767.0f);
    return (int16_t)(((int32_t)out * z->gain) >> 16);
}

/* ---- the tempo, from the M4 (M7 host config message) ------------------------------------ */

void pk_st_tempo(const uint8_t *buf, uint32_t len)
{
    if (len < 4)
        return;
    union { uint32_t u; float f; } t = {(uint32_t)buf[0] | (uint32_t)buf[1] << 8 |
                                        (uint32_t)buf[2] << 16 | (uint32_t)buf[3] << 24};
    if (t.f >= 10.0f && t.f <= 1000.0f)
        st_bpm = t.f;
}

/* ---- vtable and construction --------------------------------------------------------- */

static const char st_name[] = "6cStone";
static const struct { const void *vptr; const char *name; } st_typeinfo = {0, st_name};
static const struct {
    const void *typeinfo;
    cVoice_vtbl vtbl;
} st_vtable = {&st_typeinfo, {trigger, init, update, render}};

/* voice-map: build an Stone instance in `obj` (an output's arena) for output `out` */
void pk_st_build(uint8_t *obj, unsigned out)
{
    uint32_t *w = (uint32_t *)obj;
    for (unsigned i = 0; i < (sizeof(st_t) + 3) / 4; i++)
        w[i] = 0;
    st_t *z = (st_t *)obj;
    z->vtbl = &st_vtable.vtbl;
    for (int k = 0; k < 4; k++)
        z->param[k] = &FW_PARAMS[out][k];
    z->note = NOTE_REF;
    init((cVoice *)z);
}
