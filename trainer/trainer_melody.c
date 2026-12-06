#include "trainer_melody.h"
#include "trainer_degree.h"

bool trainer_melody_generate(const trainer_melody_config_t *cfg, trainer_rng_t *rng,
                              trainer_question_t *out)
{
    uint32_t root_span, i, n;
    int8_t root;
    if (!cfg->note_count || cfg->note_count > TRAINER_MELODY_MAX_NOTES)
        return false;

    root_span = (uint32_t)(cfg->root_max - cfg->root_min) + 1u;
    root = (int8_t)(cfg->root_min + (int)trainer_rng_range(rng, root_span));

    out->events[0].note = root;
    out->events[0].start_step = 0;
    out->events[0].dur_steps = 2;      /* tonic cue, establishes the key */
    n = 1;
    for (i = 0; i < cfg->note_count; i++) {
        uint32_t degree_idx = trainer_rng_range(rng, 7u);
        int8_t step = (int8_t)trainer_degree_pc_from_c(TRAINER_SCALE_MAJOR, (uint8_t)(degree_idx + 1u));
        out->answer.melody.degree_idx[i] = (uint8_t)degree_idx;
        out->events[n].note = (int8_t)(root + step);
        out->events[n].start_step = (uint8_t)(2u + i * 2u);
        out->events[n].dur_steps = 2;
        n++;
    }

    out->type = TRAINER_EX_MELODY;
    out->event_count = (uint8_t)n;
    out->answer.melody.note_count = (uint8_t)cfg->note_count;
    out->answer.melody.root_note = root;
    out->item_id = TRAINER_MELODY_ITEM_ID(cfg->note_count);
    return true;
}
