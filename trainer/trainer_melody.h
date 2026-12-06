/* Multi-note melodic dictation (copych-inspired "multi-note exercise", generalizing the single
 * target note of trainer_degree.h to a short sequence): the synth plays a tonic cue then 1..4
 * notes drawn from the major scale, in melodic (one-after-another) order; the user plays them
 * back in the same order, checked note-by-note against the matching degree transposed to C (the
 * same "no octave of its own" rule as trainer_degree.h) as each one comes in, so the interface
 * layer can highlight progress live instead of only grading once the whole sequence is in. */
#ifndef TRAINER_MELODY_H
#define TRAINER_MELODY_H

#include "trainer_types.h"
#include "trainer_rng.h"

#define TRAINER_MELODY_MAX_NOTES 4

typedef struct {
    uint32_t note_count;   /* 1..TRAINER_MELODY_MAX_NOTES */
    int8_t root_min, root_max;
} trainer_melody_config_t;

/* item_id layout: 0x4000 | note_count. Coarse on purpose: unlike interval/chord/degree, which
 * enumerate every distinct item up front for adaptive weighting, a full degree-sequence space
 * (7^4 combinations at 4 notes) would blow past TRAINER_STATS_MAX_ITEMS, so "a melody of N
 * notes" is the item, not the exact sequence. */
#define TRAINER_MELODY_ITEM_ID(note_count) (0x4000u | (uint32_t)(note_count))

bool trainer_melody_generate(const trainer_melody_config_t *cfg, trainer_rng_t *rng,
                              trainer_question_t *out);

#endif
