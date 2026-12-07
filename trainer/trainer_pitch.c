#include "trainer_pitch.h"

bool trainer_pitch_generate(const trainer_pitch_config_t *cfg, trainer_rng_t *rng,
                             trainer_question_t *out)
{
    uint32_t enabled[12], n = 0, i, pc;

    for (i = 0; i < 12u; i++)
        if (cfg->pitch_mask & (1u << i))
            enabled[n++] = i;
    if (!n)
        return false;
    pc = enabled[trainer_rng_range(rng, n)];

    out->event_count = 0;
    out->type = TRAINER_EX_PITCH;
    out->answer.pitch.note = (int8_t)(60 + pc);
    out->item_id = TRAINER_PITCH_ITEM_ID(pc);
    return true;
}
