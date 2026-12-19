/* eight-lanes: lanes 5-8 in kits. A stock kit holds every voice's knob and
 * switch values (11 slots each) and is applied on kit load (also with kit-link on pattern
 * switch). Lanes: the 6 slots a lane uses (TUNE, DECAY, P1, P2, range, octave) per kit,
 * saved and loaded with the stock kit, in the host's kit sidecar (KITS/PP.KIX, record
 * "EL8K"). A kit without one leaves the lanes as they are. In RAM (D3 SRAM) each value is
 * kept at 8 bits, as in the pattern store (the switches as they are, the knobs' top byte);
 * the sidecar keeps the 16-bit form of earlier builds. */
#include "el.h"

#define NKITS           64
#define KIT_SLOTS       11


PK_AUX static uint8_t kit_value[NKITS][NLANES][NSLOTS];
PK_AXI static uint8_t kit_valid[NKITS];

#define REC_SIZE        (NLANES * NSLOTS * 2)

static uint8_t to8(int i, uint16_t v)
{
    return el_slot_of[i] >= SLOT_RANGE ? (uint8_t)(v < 2 ? v : 2) : (uint8_t)(v >> 8);
}

static uint16_t from8(int i, uint8_t v)
{
    return el_slot_of[i] >= SLOT_RANGE ? v : (uint16_t)(v << 8 | v);
}

void el_kits_clear(void)
{
    for (int k = 0; k < NKITS; k++)
        kit_valid[k] = 0;
}

/* the host's kit sidecar (KITS/PP.KIX, record "EL8K"): the lanes' 6 slots x 4 */
uint32_t pk_el_kit_rec_save(int bank, int kit, uint8_t *buf, uint32_t max)
{
    (void)bank;
    if (!kit_valid[kit] || REC_SIZE > max)
        return 0;
    for (int l = 0; l < NLANES; l++)
        for (int i = 0; i < NSLOTS; i++) {
            uint16_t v = from8(i, kit_value[kit][l][i]);
            buf[2 * (l * NSLOTS + i)] = (uint8_t)v;
            buf[2 * (l * NSLOTS + i) + 1] = (uint8_t)(v >> 8);
        }
    return REC_SIZE;
}

void pk_el_kit_rec_load(int bank, int kit, const uint8_t *rec, uint32_t len)
{
    (void)bank;
    kit_valid[kit] = len == REC_SIZE;
    if (kit_valid[kit])
        for (int l = 0; l < NLANES; l++)
            for (int i = 0; i < NSLOTS; i++)
                kit_value[kit][l][i] = to8(i, (uint16_t)(rec[2 * (l * NSLOTS + i)] | rec[2 * (l * NSLOTS + i) + 1] << 8));
}

/* kit save (kit page): the voices' values into the kit and PP.KIT; the lanes' into the
 * kit's record (the host writes the sidecar after) */
int PK_NEXT(pk_el_kit_save)(int bank, int kit);

int pk_el_kit_save(int bank, int kit)
{
    int r = PK_NEXT(pk_el_kit_save)(bank, kit);    /* the kit page flashes the step on it */
    if (kit < 0 || kit >= NKITS)
        return r;
    for (int l = 0; l < NLANES; l++)
        for (int i = 0; i < NSLOTS; i++)
            kit_value[kit][l][i] = to8(i, FW_U16(el_state(FIRST_LANE + l) + FW_VS_BASE + 2 * el_slot_of[i]));
    kit_valid[kit] = 1;
    return r;
}

/* kit load: the voices take the kit's values (and when stopped, play them now); lanes
 * alike, with pot catch re-armed as stock does for the voices */
void PK_NEXT(pk_el_kit_load)(int kit);

void pk_el_kit_load(int kit)
{
    PK_NEXT(pk_el_kit_load)(kit);
    if (kit < 0 || kit >= NKITS || !kit_valid[kit])
        return;
    int playing = el_seq()[FW_SEQ_PLAY] == 1;
    uint8_t catch_on = FW_U8(SYM_device_config + FW_DC_POT_CATCH);
    for (int l = 0; l < NLANES; l++) {
        uint8_t *vs = el_state(FIRST_LANE + l);
        for (int i = 0; i < NSLOTS; i++) {
            uint16_t v = from8(i, kit_value[kit][l][i]);
            FW_U16(vs + FW_VS_BASE + 2 * el_slot_of[i]) = v;
            if (!playing)
                FW_U16(vs + FW_VS_VALUE + 2 * el_slot_of[i]) = v;
        }
        for (int i = 0; i < KIT_SLOTS; i++)
            vs[FW_VS_CATCH + i] = catch_on;
    }
}
