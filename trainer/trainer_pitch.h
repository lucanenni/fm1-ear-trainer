/* Pitch reference (spec sec. 3.2, post-MVP, "optional: play an A"): no question is played — the
 * target pitch class is shown as a note name (tr_note_name_from, firmware), and the user finds
 * and plays it (any octave) or picks its name from a list, same as every other exercise's two
 * answer modes. */
#ifndef TRAINER_PITCH_H
#define TRAINER_PITCH_H

#include "trainer_types.h"
#include "trainer_rng.h"

typedef struct {
    uint32_t pitch_mask;   /* bit = pitch class 0..11 (C..B); at least one required */
} trainer_pitch_config_t;

/* item_id layout: 0x7000 | pitch class */
#define TRAINER_PITCH_ITEM_ID(pc) (0x7000u | (uint32_t)(pc))

/* Fills *out with a new question drawn from cfg using rng (event_count left at 0: nothing to
 * play). Returns false (leaving *out untouched) if cfg enables no pitch class. */
bool trainer_pitch_generate(const trainer_pitch_config_t *cfg, trainer_rng_t *rng,
                             trainer_question_t *out);

#endif
