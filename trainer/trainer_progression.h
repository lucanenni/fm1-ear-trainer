/* Harmonic progression recognition (spec sec. 3.2, post-MVP): the synth plays a short block-chord
 * progression in a random major key; the user names which progression it was. Scegliendo only —
 * there is no keybed "answer" for naming a progression the way there is for a single note or
 * chord, so this exercise declares no Suonando support (spec 3.3: "each exercise declares which
 * modes it supports"). */
#ifndef TRAINER_PROGRESSION_H
#define TRAINER_PROGRESSION_H

#include "trainer_types.h"
#include "trainer_rng.h"

typedef enum {
    TRAINER_PROG_I_IV_V_I = 0,
    TRAINER_PROG_I_V_VI_IV,
    TRAINER_PROG_I_VI_IV_V,
    TRAINER_PROG_II_V_I,
    TRAINER_PROG_VI_IV_I_V,
    TRAINER_PROG_COUNT
} trainer_progression_t;
#define TRAINER_PROGRESSION_BIT(p) (1u << (uint32_t)(p))

typedef struct {
    uint32_t progression_mask;   /* TRAINER_PROGRESSION_BIT(...) OR'd together; at least one required */
    int8_t root_min, root_max;
} trainer_progression_config_t;

/* "I-IV-V-I" etc.; "?" if p is out of range. */
const char *trainer_progression_name(trainer_progression_t p);

/* item_id layout: 0x5000 | progression */
#define TRAINER_PROGRESSION_ITEM_ID(p) (0x5000u | (uint32_t)(p))

/* Fills *out with a new question drawn from cfg using rng. Returns false (leaving *out untouched)
 * if cfg enables no progression. */
bool trainer_progression_generate(const trainer_progression_config_t *cfg, trainer_rng_t *rng,
                                   trainer_question_t *out);

#endif
