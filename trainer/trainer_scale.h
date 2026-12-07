/* Scale and mode recognition (spec sec. 3.2, post-MVP): the synth plays one octave ascending from
 * a random tonic; the user names which mode it was. Scegliendo only, like trainer_progression.h —
 * there is no keybed "answer" for naming a scale. */
#ifndef TRAINER_SCALE_H
#define TRAINER_SCALE_H

#include "trainer_types.h"
#include "trainer_rng.h"

/* The seven modes of the major scale, each by its own interval pattern from its own tonic (not a
 * rotation of a fixed parent-scale root): Ionian is the plain major scale, Aeolian the natural
 * minor. L1 (trainer_felucca.c) only enables Ionian/Aeolian; the rest are the "advanced level". */
typedef enum {
    TRAINER_MODE_IONIAN = 0,
    TRAINER_MODE_DORIAN,
    TRAINER_MODE_PHRYGIAN,
    TRAINER_MODE_LYDIAN,
    TRAINER_MODE_MIXOLYDIAN,
    TRAINER_MODE_AEOLIAN,
    TRAINER_MODE_LOCRIAN,
    TRAINER_MODE_COUNT
} trainer_scale_mode_t;
#define TRAINER_MODE_BIT(m) (1u << (uint32_t)(m))

typedef struct {
    uint32_t mode_mask;   /* TRAINER_MODE_BIT(...) OR'd together; at least one required */
    int8_t root_min, root_max;
} trainer_scale_config_t;

/* "Ionian", "Dorian", ... (the standard mode names, kept in both languages like trainer_interval.h
 * and trainer_chord.h's own names); "?" if m is out of range. */
const char *trainer_scale_mode_name(trainer_scale_mode_t m);

/* item_id layout: 0x6000 | mode */
#define TRAINER_SCALE_ITEM_ID(m) (0x6000u | (uint32_t)(m))

/* Fills *out with a new question drawn from cfg using rng. Returns false (leaving *out untouched)
 * if cfg enables no mode. */
bool trainer_scale_generate(const trainer_scale_config_t *cfg, trainer_rng_t *rng,
                             trainer_question_t *out);

#endif
