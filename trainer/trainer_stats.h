/* Persistent per-item statistics and adaptive item selection (spec sec. 3.5). This module never
 * touches flash or any hardware: it only serializes to/from a flat byte buffer; the firmware's own
 * storage layer (see docs/RECON.md sec. 3) is responsible for writing that buffer to flash
 * robustly across power loss, the same way it already does for its own settings. */
#ifndef TRAINER_STATS_H
#define TRAINER_STATS_H

#include <stddef.h>
#include "trainer_types.h"
#include "trainer_rng.h"

/* Max distinct item_ids tracked, all exercises sharing one table: interval (24 semitones x 3
 * resolved directions = 72) + chord (11 qualities x 3 voicings = 33) + degree (major + minor +
 * chromatic = 7+7+12 = 26) + melody (4 coarse note-count buckets) + progression (~5) + scale (~7)
 * + pitch reference (12 pitch classes) = ~160, rounded up with headroom. */
#define TRAINER_STATS_MAX_ITEMS 192

typedef struct { uint32_t item_id, attempts, correct; } trainer_item_stat_t;

typedef struct {
    trainer_item_stat_t items[TRAINER_STATS_MAX_ITEMS];
    uint32_t count;
    uint32_t rating[TRAINER_EX_COUNT];   /* trainer_stats_rating_update() below */
} trainer_stats_t;

void trainer_stats_init(trainer_stats_t *st);

/* Adds one attempt at item_id (creating its entry if new; silently ignored if the table is full
 * and the item is unseen — practically unreachable given TRAINER_STATS_MAX_ITEMS above). */
void trainer_stats_record(trainer_stats_t *st, uint32_t item_id, bool correct);

/* Adaptive weight, documented scheme (spec 3.5: "pesatura semplice, documentata"): an item never
 * attempted has the baseline weight 1; one that is wrong `wrong` times out of `attempts` gets
 * weight 1 + TRAINER_ADAPTIVE_WRONG_BOOST * wrong / attempts (integer division), so it is
 * boosted towards (1 + TRAINER_ADAPTIVE_WRONG_BOOST) the more often it is missed, but never
 * excluded (weight is always >= 1): every enabled item can still come up. */
#define TRAINER_ADAPTIVE_WRONG_BOOST 4u
uint32_t trainer_stats_weight(const trainer_stats_t *st, uint32_t item_id);

/* Weighted pick among item_ids[0..count), using trainer_stats_weight() as each one's share.
 * count must be > 0. Returns the index into item_ids that was picked. */
uint32_t trainer_stats_pick_weighted(const trainer_stats_t *st, const uint32_t *item_ids,
                                      uint32_t count, trainer_rng_t *rng);

/* A per-exercise, Elo-like skill rating (not literature Elo: no logarithms, just the same shape,
 * kept simple and documented like trainer_stats_weight() above). A question's level stands in for
 * an opponent's rating (TRAINER_RATING_BASE + level * TRAINER_RATING_LEVEL_STEP); the player's
 * rating is nudged towards or away from it by TRAINER_RATING_K times how much the result differs
 * from what that gap predicted — clamped to a +-400 gap, same as standard Elo, so a mismatched
 * level (very easy or very hard for the current rating) never swings it by more than one K. Floor
 * of 100 so a long losing streak can't wrap or go negative. */
#define TRAINER_RATING_BASE 1000u
#define TRAINER_RATING_LEVEL_STEP 200u
#define TRAINER_RATING_K 32u
#define TRAINER_RATING_MIN 100u
void trainer_stats_rating_update(trainer_stats_t *st, trainer_exercise_t ex, uint32_t level, bool correct);

/* Flat, versioned serialization for the firmware's flash storage layer to write/read as an opaque
 * blob (little-endian, architecture-independent). Returns the number of bytes written/needed;
 * 0 if buf_size is too small for serialize, or the buffer is not recognized for deserialize
 * (st is left as trainer_stats_init() on a failed deserialize). */
size_t trainer_stats_serialize(const trainer_stats_t *st, uint8_t *buf, size_t buf_size);
bool trainer_stats_deserialize(trainer_stats_t *st, const uint8_t *buf, size_t buf_size);

#endif
