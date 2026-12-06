#include "trainer_stats.h"
#include <string.h>

#define TRAINER_STATS_MAGIC 0x54535432u   /* "TST2": TST1 + the rating array (a saved TST1 blob is not
                                           * recognized and falls back to trainer_stats_init(), the same
                                           * safe reset any unrecognized buffer already gets) */

void trainer_stats_init(trainer_stats_t *st)
{
    uint32_t i;
    memset(st, 0, sizeof *st);
    for (i = 0; i < TRAINER_EX_COUNT; i++)
        st->rating[i] = TRAINER_RATING_BASE;
}

static trainer_item_stat_t *find(trainer_stats_t *st, uint32_t item_id)
{
    uint32_t i;
    for (i = 0; i < st->count; i++)
        if (st->items[i].item_id == item_id)
            return &st->items[i];
    return NULL;
}

static const trainer_item_stat_t *find_c(const trainer_stats_t *st, uint32_t item_id)
{
    uint32_t i;
    for (i = 0; i < st->count; i++)
        if (st->items[i].item_id == item_id)
            return &st->items[i];
    return NULL;
}

void trainer_stats_record(trainer_stats_t *st, uint32_t item_id, bool correct)
{
    trainer_item_stat_t *it = find(st, item_id);
    if (!it) {
        if (st->count >= TRAINER_STATS_MAX_ITEMS)
            return;
        it = &st->items[st->count++];
        it->item_id = item_id;
        it->attempts = it->correct = 0;
    }
    it->attempts++;
    if (correct)
        it->correct++;
}

uint32_t trainer_stats_weight(const trainer_stats_t *st, uint32_t item_id)
{
    const trainer_item_stat_t *it = find_c(st, item_id);
    uint32_t attempts = it ? it->attempts : 0u;
    uint32_t wrong = it ? (it->attempts - it->correct) : 0u;
    uint32_t denom = attempts ? attempts : 1u;
    return 1u + (TRAINER_ADAPTIVE_WRONG_BOOST * wrong) / denom;
}

uint32_t trainer_stats_pick_weighted(const trainer_stats_t *st, const uint32_t *item_ids,
                                      uint32_t count, trainer_rng_t *rng)
{
    uint32_t total = 0, i, r, acc = 0;
    if (!count)
        return 0;
    for (i = 0; i < count; i++)
        total += trainer_stats_weight(st, item_ids[i]);
    r = trainer_rng_range(rng, total);
    for (i = 0; i < count; i++) {
        acc += trainer_stats_weight(st, item_ids[i]);
        if (r < acc)
            return i;
    }
    return count - 1u;
}

void trainer_stats_rating_update(trainer_stats_t *st, trainer_exercise_t ex, uint32_t level, bool correct)
{
    int32_t player = (int32_t)st->rating[ex];
    int32_t opponent = (int32_t)(TRAINER_RATING_BASE + level * TRAINER_RATING_LEVEL_STEP);
    int32_t gap = opponent - player, expected_permille, delta;
    if (gap > 400) gap = 400;
    if (gap < -400) gap = -400;
    expected_permille = 500 - gap * 500 / 400;           /* the logistic curve's shape, linearized: a
                                                           * harder level (gap > 0) means a lower
                                                           * expected score for the player */
    delta = (int32_t)TRAINER_RATING_K * ((correct ? 1000 : 0) - expected_permille) / 1000;
    player += delta;
    if (player < (int32_t)TRAINER_RATING_MIN)
        player = (int32_t)TRAINER_RATING_MIN;
    st->rating[ex] = (uint32_t)player;
}

static void put_u32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)(v & 0xFF);
    b[1] = (uint8_t)((v >> 8) & 0xFF);
    b[2] = (uint8_t)((v >> 16) & 0xFF);
    b[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint32_t get_u32(const uint8_t *b)
{
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

#define TRAINER_RATING_BYTES (4u * (uint32_t)TRAINER_EX_COUNT)

size_t trainer_stats_serialize(const trainer_stats_t *st, uint8_t *buf, size_t buf_size)
{
    size_t needed = 8u + (size_t)st->count * 12u + TRAINER_RATING_BYTES;
    uint32_t i;
    uint8_t *rp;
    if (buf_size < needed)
        return 0;
    put_u32(buf, TRAINER_STATS_MAGIC);
    put_u32(buf + 4, st->count);
    for (i = 0; i < st->count; i++) {
        uint8_t *p = buf + 8u + (size_t)i * 12u;
        put_u32(p, st->items[i].item_id);
        put_u32(p + 4, st->items[i].attempts);
        put_u32(p + 8, st->items[i].correct);
    }
    rp = buf + 8u + (size_t)st->count * 12u;
    for (i = 0; i < (uint32_t)TRAINER_EX_COUNT; i++)
        put_u32(rp + (size_t)i * 4u, st->rating[i]);
    return needed;
}

bool trainer_stats_deserialize(trainer_stats_t *st, const uint8_t *buf, size_t buf_size)
{
    uint32_t count, i;
    const uint8_t *rp;
    if (buf_size < 8u || get_u32(buf) != TRAINER_STATS_MAGIC)
        return false;
    count = get_u32(buf + 4);
    if (count > TRAINER_STATS_MAX_ITEMS || buf_size < 8u + (size_t)count * 12u + TRAINER_RATING_BYTES)
        return false;
    trainer_stats_init(st);
    st->count = count;
    for (i = 0; i < count; i++) {
        const uint8_t *p = buf + 8u + (size_t)i * 12u;
        st->items[i].item_id = get_u32(p);
        st->items[i].attempts = get_u32(p + 4);
        st->items[i].correct = get_u32(p + 8);
    }
    rp = buf + 8u + (size_t)count * 12u;
    for (i = 0; i < (uint32_t)TRAINER_EX_COUNT; i++)
        st->rating[i] = get_u32(rp + (size_t)i * 4u);
    return true;
}
