#include "trainer_progression.h"

static const char *const NAMES[TRAINER_PROG_COUNT] = {
    "I-IV-V-I", "I-V-vi-IV", "I-vi-IV-V", "ii-V-I", "vi-IV-I-V",
};
/* Each progression as 0-indexed major-scale degrees; stacking diatonic thirds on each (triad_at
 * below) yields the right quality on its own (I/IV/V major, ii/vi minor), the same technique
 * trainer_degree.c's cadence builder uses. */
static const uint8_t PROG_DEGREES[TRAINER_PROG_COUNT][4] = {
    {0, 3, 4, 0}, {0, 4, 5, 3}, {0, 5, 3, 4}, {1, 4, 0, 0}, {5, 3, 0, 4},
};
static const uint8_t PROG_LEN[TRAINER_PROG_COUNT] = {4, 4, 4, 3, 4};

static const int8_t MAJOR_STEPS[7] = {0, 2, 4, 5, 7, 9, 11};

static void triad_at(int8_t root, uint32_t d, int8_t out[3])
{
    int8_t ext[14];
    uint32_t i;
    for (i = 0; i < 14u; i++)
        ext[i] = (int8_t)(MAJOR_STEPS[i % 7u] + 12 * (int8_t)(i / 7u));
    out[0] = (int8_t)(root + ext[d]);
    out[1] = (int8_t)(root + ext[d + 2u]);
    out[2] = (int8_t)(root + ext[d + 4u]);
}

const char *trainer_progression_name(trainer_progression_t p)
{
    return (uint32_t)p < TRAINER_PROG_COUNT ? NAMES[p] : "?";
}

bool trainer_progression_generate(const trainer_progression_config_t *cfg, trainer_rng_t *rng,
                                   trainer_question_t *out)
{
    uint32_t enabled[TRAINER_PROG_COUNT], n = 0, i, c;
    uint32_t prog, root_span;
    int8_t root;

    for (i = 0; i < TRAINER_PROG_COUNT; i++)
        if (cfg->progression_mask & TRAINER_PROGRESSION_BIT(i))
            enabled[n++] = i;
    if (!n)
        return false;
    prog = enabled[trainer_rng_range(rng, n)];

    root_span = (uint32_t)(cfg->root_max - cfg->root_min) + 1u;
    root = (int8_t)(cfg->root_min + (int)trainer_rng_range(rng, root_span));

    out->event_count = 0;
    for (c = 0; c < PROG_LEN[prog]; c++) {
        int8_t triad[3];
        triad_at(root, PROG_DEGREES[prog][c], triad);
        for (i = 0; i < 3u; i++) {
            out->events[out->event_count].note = triad[i];
            out->events[out->event_count].start_step = (uint8_t)c;
            out->events[out->event_count].dur_steps = 1;
            out->event_count++;
        }
    }
    out->type = TRAINER_EX_PROGRESSION;
    out->answer.progression.progression = (uint8_t)prog;
    out->answer.progression.root_note = root;
    out->item_id = TRAINER_PROGRESSION_ITEM_ID(prog);
    return true;
}
