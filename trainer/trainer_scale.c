#include "trainer_scale.h"

static const char *const NAMES[TRAINER_MODE_COUNT] = {
    "Ionian", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Aeolian", "Locrian",
};
/* Each mode's own interval pattern (semitones from its own tonic), not a rotation of a fixed
 * parent scale's root: this is what actually sounds different to the ear, which is the point. */
static const int8_t STEPS[TRAINER_MODE_COUNT][7] = {
    {0, 2, 4, 5, 7, 9, 11},    /* Ionian (major) */
    {0, 2, 3, 5, 7, 9, 10},    /* Dorian */
    {0, 1, 3, 5, 7, 8, 10},    /* Phrygian */
    {0, 2, 4, 6, 7, 9, 11},    /* Lydian */
    {0, 2, 4, 5, 7, 9, 10},    /* Mixolydian */
    {0, 2, 3, 5, 7, 8, 10},    /* Aeolian (natural minor) */
    {0, 1, 3, 5, 6, 8, 10},    /* Locrian */
};

const char *trainer_scale_mode_name(trainer_scale_mode_t m)
{
    return (uint32_t)m < TRAINER_MODE_COUNT ? NAMES[m] : "?";
}

bool trainer_scale_generate(const trainer_scale_config_t *cfg, trainer_rng_t *rng,
                             trainer_question_t *out)
{
    uint32_t enabled[TRAINER_MODE_COUNT], n = 0, i, mode, root_span;
    int8_t root;

    for (i = 0; i < TRAINER_MODE_COUNT; i++)
        if (cfg->mode_mask & TRAINER_MODE_BIT(i))
            enabled[n++] = i;
    if (!n)
        return false;
    mode = enabled[trainer_rng_range(rng, n)];

    root_span = (uint32_t)(cfg->root_max - cfg->root_min) + 1u;
    root = (int8_t)(cfg->root_min + (int)trainer_rng_range(rng, root_span));

    for (i = 0; i < 7u; i++) {
        out->events[i].note = (int8_t)(root + STEPS[mode][i]);
        out->events[i].start_step = (uint8_t)i;
        out->events[i].dur_steps = 1;
    }
    out->events[7].note = (int8_t)(root + 12);          /* the octave, to make the pattern unambiguous */
    out->events[7].start_step = 7;
    out->events[7].dur_steps = 2;
    out->event_count = 8;
    out->type = TRAINER_EX_SCALE;
    out->answer.scale.mode = (uint8_t)mode;
    out->answer.scale.root_note = root;
    out->item_id = TRAINER_SCALE_ITEM_ID(mode);
    return true;
}
