/* Host-only unit tests for trainer/. No framework: plain asserts, a pass/fail counter, exit code
 * 0 iff everything passed. Run with trainer/tests/run_tests.sh. */
#include <stdio.h>
#include <string.h>
#include "../trainer_rng.h"
#include "../trainer_interval.h"
#include "../trainer_chord.h"
#include "../trainer_degree.h"
#include "../trainer_melody.h"
#include "../trainer_progression.h"
#include "../trainer_scale.h"
#include "../trainer_pitch.h"
#include "../trainer_question.h"
#include "../trainer_session.h"
#include "../trainer_stats.h"

static int g_fail = 0, g_count = 0;
#define CHECK(cond) do { \
        g_count++; \
        if (!(cond)) { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

static void test_rng(void)
{
    trainer_rng_t a, b;
    uint32_t i;
    trainer_rng_seed(&a, 42);
    trainer_rng_seed(&b, 42);
    for (i = 0; i < 100; i++)
        CHECK(trainer_rng_next(&a) == trainer_rng_next(&b));

    trainer_rng_seed(&a, 1);
    trainer_rng_seed(&b, 2);
    CHECK(trainer_rng_next(&a) != trainer_rng_next(&b));

    trainer_rng_seed(&a, 7);
    for (i = 0; i < 1000; i++)
        CHECK(trainer_rng_range(&a, 5) < 5);
}

static void test_interval_names(void)
{
    CHECK(strcmp(trainer_interval_name(1), "Minor 2nd") == 0);
    CHECK(strcmp(trainer_interval_name(12), "Octave") == 0);
    CHECK(strcmp(trainer_interval_name(24), "15th") == 0);
    CHECK(strcmp(trainer_interval_name(0), "?") == 0);
    CHECK(strcmp(trainer_interval_name(25), "?") == 0);
}

static void test_interval_generate(void)
{
    trainer_interval_config_t cfg;
    trainer_rng_t rng;
    trainer_question_t q;
    int i;

    memset(&cfg, 0, sizeof cfg);
    cfg.semitone_mask = TRAINER_SEMITONE_BIT(9);   /* major 6th only */
    cfg.dir_mask = TRAINER_DIR_BIT(TRAINER_DIR_ASC);
    cfg.root_min = cfg.root_max = 60;
    trainer_rng_seed(&rng, 1);

    for (i = 0; i < 20; i++) {
        CHECK(trainer_interval_generate(&cfg, &rng, &q));
        CHECK(q.type == TRAINER_EX_INTERVAL);
        CHECK(q.event_count == 2);
        CHECK(q.answer.interval.semitones == 9);
        CHECK(q.answer.interval.dir == TRAINER_DIR_ASC);
        CHECK(q.events[0].note == 60);
        CHECK(q.events[1].note == 69);
        CHECK(q.events[0].start_step == 0 && q.events[1].start_step == 1);
        CHECK(q.item_id == TRAINER_INTERVAL_ITEM_ID(9, TRAINER_DIR_ASC));
    }

    cfg.dir_mask = TRAINER_DIR_BIT(TRAINER_DIR_DESC);
    CHECK(trainer_interval_generate(&cfg, &rng, &q));
    CHECK(q.events[1].note == 51);

    cfg.dir_mask = TRAINER_DIR_BIT(TRAINER_DIR_HARMONIC);
    CHECK(trainer_interval_generate(&cfg, &rng, &q));
    CHECK(q.events[0].start_step == 0 && q.events[1].start_step == 0);

    cfg.dir_mask = TRAINER_DIR_BIT(TRAINER_DIR_MIXED);
    for (i = 0; i < 30; i++) {
        CHECK(trainer_interval_generate(&cfg, &rng, &q));
        CHECK(q.answer.interval.dir == TRAINER_DIR_ASC || q.answer.interval.dir == TRAINER_DIR_DESC);
    }

    cfg.semitone_mask = 0;
    CHECK(!trainer_interval_generate(&cfg, &rng, &q));
}

static void test_interval_evaluate(void)
{
    trainer_question_t q;
    int8_t note;
    memset(&q, 0, sizeof q);
    q.type = TRAINER_EX_INTERVAL;
    q.answer.interval.ref_note = 60;
    q.answer.interval.answer_note = 69;
    q.answer.interval.semitones = 9;   /* root (60=C) + 9 semitones ascending = 69 */
    q.answer.interval.dir = TRAINER_DIR_ASC;

    note = 69;
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_CORRECT);
    note = 68;
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_WRONG);
    note = 69 + 12;
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_WRONG);
    CHECK(trainer_evaluate_played(&q, &note, 1, true) == TRAINER_CORRECT);

    /* transposed-to-C: a question rooted elsewhere (D, not C) still expects the interval applied
     * to C, not the literal note heard */
    q.answer.interval.ref_note = 62;        /* D: this question's actual root */
    q.answer.interval.answer_note = 66;     /* F#: the literal note heard (D + major 3rd) */
    q.answer.interval.semitones = 4;        /* major 3rd */
    q.answer.interval.dir = TRAINER_DIR_ASC;
    note = 64;                              /* E: major 3rd above C */
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_CORRECT);
    note = 66;                              /* F#: the literal note heard - no longer accepted */
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_WRONG);

    q.answer.interval.dir = TRAINER_DIR_DESC;
    note = (int8_t)(60 + 8);                /* Ab (pc 8): major 3rd below C, any-octave=false still
                                              * anchors to the octave starting on middle C */
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_CORRECT);

    q.item_id = 0xABCD;
    CHECK(trainer_evaluate_chosen(&q, 0xABCD) == TRAINER_CORRECT);
    CHECK(trainer_evaluate_chosen(&q, 0x1234) == TRAINER_WRONG);
}

static void test_chord_generate_and_evaluate(void)
{
    trainer_chord_config_t cfg;
    trainer_rng_t rng;
    trainer_question_t q;
    int8_t played[4];

    memset(&cfg, 0, sizeof cfg);
    cfg.quality_mask = TRAINER_CHORD_QUALITY_BIT(TRAINER_CHORD_MAJOR);
    cfg.voicing_mask = TRAINER_VOICING_BIT(TRAINER_VOICING_BLOCK);
    cfg.root_min = cfg.root_max = 60;
    trainer_rng_seed(&rng, 5);

    CHECK(trainer_chord_generate(&cfg, &rng, &q));
    CHECK(q.event_count == 3);
    CHECK(q.events[0].note == 60 && q.events[1].note == 64 && q.events[2].note == 67);
    CHECK(q.events[0].start_step == 0 && q.events[1].start_step == 0 && q.events[2].start_step == 0);
    CHECK(q.answer.chord.inversion == 0);

    played[0] = 67; played[1] = 60 + 12; played[2] = 64;
    CHECK(trainer_evaluate_played(&q, played, 3, false) == TRAINER_CORRECT);
    played[2] = 65;
    CHECK(trainer_evaluate_played(&q, played, 3, false) == TRAINER_WRONG);

    cfg.inversion_mask = 1u << 1;   /* first inversion only */
    CHECK(trainer_chord_generate(&cfg, &rng, &q));
    CHECK(q.answer.chord.inversion == 1);
    CHECK(q.events[0].note == 64 && q.events[1].note == 67 && q.events[2].note == 72);

    cfg.voicing_mask = TRAINER_VOICING_BIT(TRAINER_VOICING_ARPEGGIO_UP);
    cfg.inversion_mask = 1u;
    CHECK(trainer_chord_generate(&cfg, &rng, &q));
    CHECK(q.events[0].start_step == 0 && q.events[1].start_step == 1 && q.events[2].start_step == 2);

    cfg.quality_mask = TRAINER_CHORD_QUALITY_BIT(TRAINER_CHORD_DOM7);
    CHECK(trainer_chord_generate(&cfg, &rng, &q));
    CHECK(q.event_count == 4);
    CHECK(q.item_id == TRAINER_CHORD_ITEM_ID(TRAINER_CHORD_DOM7, TRAINER_VOICING_ARPEGGIO_UP));
}

static void test_degree_generate_and_evaluate(void)
{
    trainer_degree_config_t cfg;
    trainer_rng_t rng;
    trainer_question_t q;
    int8_t note;

    memset(&cfg, 0, sizeof cfg);
    cfg.scale_mask = TRAINER_SCALE_BIT(TRAINER_SCALE_MAJOR);
    cfg.cadence_mask = TRAINER_CADENCE_BIT(TRAINER_CADENCE_I_IV_V_I);
    cfg.degree_mask = 1u << (5 - 1);   /* degree 5 only */
    cfg.root_min = cfg.root_max = 60;
    trainer_rng_seed(&rng, 3);

    CHECK(trainer_degree_generate(&cfg, &rng, &q));
    CHECK(q.event_count == 13);
    CHECK(q.answer.degree.degree == 5);
    CHECK(q.answer.degree.target_note == 60 + 7);
    /* I */
    CHECK(q.events[0].note == 60 && q.events[1].note == 64 && q.events[2].note == 67);
    /* IV */
    CHECK(q.events[3].note == 65 && q.events[4].note == 69 && q.events[5].note == 72);
    /* V */
    CHECK(q.events[6].note == 67 && q.events[7].note == 71 && q.events[8].note == 74);
    /* I again */
    CHECK(q.events[9].note == 60 && q.events[10].note == 64 && q.events[11].note == 67);
    CHECK(q.events[12].note == 67 && q.events[12].start_step == 4);

    note = 67 + 24;
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_CORRECT);
    note = 66;
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_WRONG);

    /* transposed-to-C: a question rooted elsewhere (D, not C) still expects the degree applied
     * to C major, not the literal note heard */
    cfg.degree_mask = 1u << (3 - 1);   /* degree 3 (major 3rd = +4) only */
    cfg.root_min = cfg.root_max = 62;  /* D */
    CHECK(trainer_degree_generate(&cfg, &rng, &q));
    CHECK(q.answer.degree.target_note == 62 + 4);   /* F#: the literal note heard */
    note = 64;                                      /* E: major 3rd above C */
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_CORRECT);
    note = 62 + 4;                                  /* F#: the literal note - no longer accepted */
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_WRONG);
    cfg.degree_mask = 1u << (5 - 1);
    cfg.root_min = cfg.root_max = 60;

    cfg.cadence_mask = TRAINER_CADENCE_BIT(TRAINER_CADENCE_DRONE);
    CHECK(trainer_degree_generate(&cfg, &rng, &q));
    CHECK(q.event_count == 2);
    CHECK(q.events[0].note == 60 && q.events[0].dur_steps == 4);
    CHECK(q.events[1].note == 67 && q.events[1].start_step == 4);

    cfg.scale_mask = TRAINER_SCALE_BIT(TRAINER_SCALE_NATURAL_MINOR);
    CHECK(trainer_degree_generate(&cfg, &rng, &q));
    CHECK(q.answer.degree.target_note == 60 + 7);   /* natural minor's 5th degree is also +7 */
    CHECK(q.item_id == TRAINER_DEGREE_ITEM_ID(TRAINER_SCALE_NATURAL_MINOR, 5));
}

static void test_degree_chromatic(void)
{
    trainer_degree_config_t cfg;
    trainer_rng_t rng;
    trainer_question_t q;
    int8_t note;

    CHECK(trainer_degree_count(TRAINER_SCALE_MAJOR) == 7);
    CHECK(trainer_degree_count(TRAINER_SCALE_NATURAL_MINOR) == 7);
    CHECK(trainer_degree_count(TRAINER_SCALE_CHROMATIC) == 12);
    CHECK(strcmp(trainer_degree_name(TRAINER_SCALE_MAJOR, 3), "3") == 0);
    CHECK(strcmp(trainer_degree_name(TRAINER_SCALE_CHROMATIC, 2), "b2") == 0);
    CHECK(strcmp(trainer_degree_name(TRAINER_SCALE_CHROMATIC, 7), "#4") == 0);
    CHECK(strcmp(trainer_degree_name(TRAINER_SCALE_CHROMATIC, 12), "7") == 0);
    CHECK(strcmp(trainer_degree_name(TRAINER_SCALE_CHROMATIC, 13), "?") == 0);
    CHECK(strcmp(trainer_degree_name(TRAINER_SCALE_MAJOR, 8), "?") == 0);

    memset(&cfg, 0, sizeof cfg);
    cfg.scale_mask = TRAINER_SCALE_BIT(TRAINER_SCALE_CHROMATIC);
    cfg.cadence_mask = TRAINER_CADENCE_BIT(TRAINER_CADENCE_I_IV_V_I);
    cfg.degree_mask = 1u << (7 - 1);   /* chromatic degree 7 = #4, +6 semitones */
    cfg.root_min = cfg.root_max = 60;
    trainer_rng_seed(&rng, 5);

    CHECK(trainer_degree_generate(&cfg, &rng, &q));
    CHECK(q.answer.degree.scale_type == TRAINER_SCALE_CHROMATIC);
    CHECK(q.answer.degree.degree == 7);
    CHECK(q.answer.degree.target_note == 60 + 6);
    /* the I-IV-V-I cadence stays diatonic (plain C major) even though the target is chromatic */
    CHECK(q.events[0].note == 60 && q.events[1].note == 64 && q.events[2].note == 67);
    CHECK(q.events[3].note == 65 && q.events[4].note == 69 && q.events[5].note == 72);
    CHECK(q.events[6].note == 67 && q.events[7].note == 71 && q.events[8].note == 74);

    note = 60 + 6;
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_CORRECT);
    note = 60 + 5;
    CHECK(trainer_evaluate_played(&q, &note, 1, false) == TRAINER_WRONG);
    CHECK(q.item_id == TRAINER_DEGREE_ITEM_ID(TRAINER_SCALE_CHROMATIC, 7));
}

static void test_melody_generate_and_evaluate(void)
{
    trainer_melody_config_t cfg;
    trainer_rng_t rng;
    trainer_question_t q;
    int8_t played[TRAINER_MELODY_MAX_NOTES];
    uint32_t i;

    cfg.note_count = 3;
    cfg.root_min = cfg.root_max = 60;
    trainer_rng_seed(&rng, 7);

    CHECK(trainer_melody_generate(&cfg, &rng, &q));
    CHECK(q.event_count == 4);                 /* tonic cue + 3 notes */
    CHECK(q.answer.melody.note_count == 3);
    CHECK(q.answer.melody.root_note == 60);
    CHECK(q.item_id == TRAINER_MELODY_ITEM_ID(3));
    CHECK(q.events[0].note == 60 && q.events[0].start_step == 0);
    for (i = 0; i < 3u; i++) {
        CHECK(q.answer.melody.degree_idx[i] <= 6u);
        CHECK(q.events[1u + i].start_step == 2u + i * 2u);
        played[i] = q.events[1u + i].note;      /* exactly what was played: must be accepted */
    }

    CHECK(trainer_evaluate_played(&q, played, 3, false) == TRAINER_CORRECT);
    /* an octave up for the first note: still a match (a degree has no octave of its own) */
    played[0] = (int8_t)(played[0] + 12);
    CHECK(trainer_evaluate_played(&q, played, 3, false) == TRAINER_CORRECT);
    played[0] = (int8_t)(played[0] - 12);

    /* wrong note at any position fails the whole sequence */
    played[1] = (int8_t)(played[1] + 1);
    CHECK(trainer_evaluate_played(&q, played, 3, false) == TRAINER_WRONG);
    played[1] = (int8_t)(played[1] - 1);

    /* too few or too many notes fails, even if the ones present are right */
    CHECK(trainer_evaluate_played(&q, played, 2, false) == TRAINER_WRONG);
}

static void test_progression_generate(void)
{
    trainer_progression_config_t cfg;
    trainer_rng_t rng;
    trainer_question_t q;
    int i;

    CHECK(strcmp(trainer_progression_name(TRAINER_PROG_I_IV_V_I), "I-IV-V-I") == 0);
    CHECK(strcmp(trainer_progression_name((trainer_progression_t)99), "?") == 0);

    cfg.progression_mask = TRAINER_PROGRESSION_BIT(TRAINER_PROG_II_V_I);
    cfg.root_min = cfg.root_max = 60;
    trainer_rng_seed(&rng, 3);
    for (i = 0; i < 10; i++) {
        CHECK(trainer_progression_generate(&cfg, &rng, &q));
        CHECK(q.type == TRAINER_EX_PROGRESSION);
        CHECK(q.answer.progression.progression == TRAINER_PROG_II_V_I);
        CHECK(q.answer.progression.root_note == 60);
        CHECK(q.item_id == TRAINER_PROGRESSION_ITEM_ID(TRAINER_PROG_II_V_I));
        CHECK(q.event_count == 9);                  /* ii-V-I: 3 triads x 3 notes */
        /* ii (D minor: D F A), stacked on degree 1 (0-indexed) from C */
        CHECK(q.events[0].note == 62 && q.events[1].note == 65 && q.events[2].note == 69);
    }

    /* trainer_evaluate_chosen (the only answer mode this exercise supports) grades by item_id */
    CHECK(trainer_evaluate_chosen(&q, TRAINER_PROGRESSION_ITEM_ID(TRAINER_PROG_II_V_I)) == TRAINER_CORRECT);
    CHECK(trainer_evaluate_chosen(&q, TRAINER_PROGRESSION_ITEM_ID(TRAINER_PROG_I_IV_V_I)) == TRAINER_WRONG);

    cfg.progression_mask = 0;
    CHECK(!trainer_progression_generate(&cfg, &rng, &q));
}

static void test_scale_generate(void)
{
    trainer_scale_config_t cfg;
    trainer_rng_t rng;
    trainer_question_t q;
    int i;

    CHECK(strcmp(trainer_scale_mode_name(TRAINER_MODE_DORIAN), "Dorian") == 0);
    CHECK(strcmp(trainer_scale_mode_name((trainer_scale_mode_t)99), "?") == 0);

    cfg.mode_mask = TRAINER_MODE_BIT(TRAINER_MODE_DORIAN);
    cfg.root_min = cfg.root_max = 60;
    trainer_rng_seed(&rng, 5);
    for (i = 0; i < 10; i++) {
        CHECK(trainer_scale_generate(&cfg, &rng, &q));
        CHECK(q.type == TRAINER_EX_SCALE);
        CHECK(q.answer.scale.mode == TRAINER_MODE_DORIAN);
        CHECK(q.answer.scale.root_note == 60);
        CHECK(q.item_id == TRAINER_SCALE_ITEM_ID(TRAINER_MODE_DORIAN));
        CHECK(q.event_count == 8);
        CHECK(q.events[0].note == 60);
        CHECK(q.events[2].note == 63);                /* Dorian's minor 3rd: 3 semitones above the tonic */
        CHECK(q.events[7].note == 72);                 /* the octave */
    }

    cfg.mode_mask = 0;
    CHECK(!trainer_scale_generate(&cfg, &rng, &q));
}

static void test_pitch_generate_and_evaluate(void)
{
    trainer_pitch_config_t cfg;
    trainer_rng_t rng;
    trainer_question_t q;
    int8_t played[1];
    int i;

    cfg.pitch_mask = 1u << 9;                       /* A only */
    trainer_rng_seed(&rng, 11);
    for (i = 0; i < 10; i++) {
        CHECK(trainer_pitch_generate(&cfg, &rng, &q));
        CHECK(q.type == TRAINER_EX_PITCH);
        CHECK(q.event_count == 0);                  /* nothing to play: the name alone is the prompt */
        CHECK(q.item_id == TRAINER_PITCH_ITEM_ID(9));
    }

    played[0] = q.answer.pitch.note;
    CHECK(trainer_evaluate_played(&q, played, 1, true) == TRAINER_CORRECT);
    played[0] = (int8_t)(q.answer.pitch.note + 12);  /* any octave accepted */
    CHECK(trainer_evaluate_played(&q, played, 1, true) == TRAINER_CORRECT);
    played[0] = (int8_t)(q.answer.pitch.note + 1);
    CHECK(trainer_evaluate_played(&q, played, 1, true) == TRAINER_WRONG);

    cfg.pitch_mask = 0;
    CHECK(!trainer_pitch_generate(&cfg, &rng, &q));
}

static void test_session_fixed(void)
{
    trainer_session_t s;
    trainer_interval_config_t cfg;
    trainer_rng_t rng;
    trainer_question_t q;
    trainer_session_summary_t sum;
    int8_t note;
    uint32_t t = 0;

    memset(&cfg, 0, sizeof cfg);
    cfg.semitone_mask = TRAINER_SEMITONE_BIT(7);
    cfg.dir_mask = TRAINER_DIR_BIT(TRAINER_DIR_ASC);
    cfg.root_min = cfg.root_max = 60;
    trainer_rng_seed(&rng, 9);

    trainer_session_start(&s, TRAINER_EX_INTERVAL, 3);
    CHECK(trainer_interval_generate(&cfg, &rng, &q));
    trainer_session_set_question(&s, &q, t);
    CHECK(s.state == TRAINER_SESSION_ASKING);

    trainer_session_replay(&s);
    trainer_session_replay(&s);
    CHECK(s.current_replays == 2 && s.replays_total == 2);

    note = (int8_t)(60 + 7);
    t += 1000;
    CHECK(trainer_session_answer_played(&s, &note, 1, false, t) == TRAINER_CORRECT);
    CHECK(s.state == TRAINER_SESSION_FEEDBACK && s.asked == 1 && s.correct == 1);
    CHECK(trainer_session_advance(&s));

    CHECK(trainer_interval_generate(&cfg, &rng, &q));
    t += 500;
    trainer_session_set_question(&s, &q, t);
    note = (int8_t)(60 + 7 + 1);   /* wrong */
    t += 2000;
    CHECK(trainer_session_answer_played(&s, &note, 1, false, t) == TRAINER_WRONG);
    CHECK(trainer_session_advance(&s));

    CHECK(trainer_interval_generate(&cfg, &rng, &q));
    t += 100;
    trainer_session_set_question(&s, &q, t);
    CHECK(trainer_session_answer_chosen(&s, q.item_id, t + 1500) == TRAINER_CORRECT);
    CHECK(!trainer_session_advance(&s));
    CHECK(s.state == TRAINER_SESSION_DONE);

    trainer_session_summary(&s, &sum);
    CHECK(sum.asked == 3 && sum.correct == 2);
    CHECK(sum.pct_correct_permille == 666);
    CHECK(sum.has_worst_item && sum.worst_item_wrong_count == 1);
}

static void test_session_infinite(void)
{
    trainer_session_t s;
    trainer_question_t q;
    int i;
    memset(&q, 0, sizeof q);
    q.type = TRAINER_EX_DEGREE;

    trainer_session_start(&s, TRAINER_EX_DEGREE, 0);
    for (i = 0; i < 10; i++) {
        trainer_session_set_question(&s, &q, (uint32_t)i * 100u);
        CHECK(trainer_session_answer_chosen(&s, q.item_id + 1, (uint32_t)i * 100u + 50u) == TRAINER_WRONG);
        CHECK(trainer_session_advance(&s));
        CHECK(s.state != TRAINER_SESSION_DONE);
    }
    CHECK(s.asked == 10);
}

static void test_stats_weight_and_pick(void)
{
    trainer_stats_t st;
    trainer_rng_t rng;
    uint32_t ids[2] = {100, 200};
    uint32_t counts[2] = {0, 0};
    uint32_t i;

    trainer_stats_init(&st);
    CHECK(trainer_stats_weight(&st, 100) == 1);

    trainer_stats_record(&st, 100, true);
    trainer_stats_record(&st, 100, true);
    CHECK(trainer_stats_weight(&st, 100) == 1);   /* always correct: baseline */

    trainer_stats_record(&st, 200, false);
    trainer_stats_record(&st, 200, false);
    trainer_stats_record(&st, 200, true);
    /* 2 wrong / 3 attempts: 1 + 4*2/3 (int div) = 1 + 2 = 3 */
    CHECK(trainer_stats_weight(&st, 200) == 3);

    trainer_rng_seed(&rng, 123);
    for (i = 0; i < 4000; i++)
        counts[trainer_stats_pick_weighted(&st, ids, 2, &rng)]++;
    CHECK(counts[1] > counts[0]);   /* item 200 (weight 3) should come up more than item 100 (weight 1) */
}

static void test_stats_serialize_roundtrip(void)
{
    trainer_stats_t a, b;
    uint8_t buf[64];
    size_t n;

    trainer_stats_init(&a);
    trainer_stats_record(&a, 10, true);
    trainer_stats_record(&a, 10, false);
    trainer_stats_record(&a, 20, true);

    trainer_stats_rating_update(&a, TRAINER_EX_INTERVAL, 0u, true);

    n = trainer_stats_serialize(&a, buf, sizeof buf);
    CHECK(n == 8u + 2u * 12u + 4u * (size_t)TRAINER_EX_COUNT);
    CHECK(trainer_stats_serialize(&a, buf, n - 1u) == 0);

    CHECK(trainer_stats_deserialize(&b, buf, n));
    CHECK(b.count == a.count);
    CHECK(trainer_stats_weight(&b, 10) == trainer_stats_weight(&a, 10));
    CHECK(trainer_stats_weight(&b, 20) == trainer_stats_weight(&a, 20));
    CHECK(b.rating[TRAINER_EX_INTERVAL] == a.rating[TRAINER_EX_INTERVAL]);
    CHECK(b.rating[TRAINER_EX_CHORD] == a.rating[TRAINER_EX_CHORD]);

    buf[0] ^= 0xFFu;
    CHECK(!trainer_stats_deserialize(&b, buf, n));
}

static void test_stats_rating_update(void)
{
    trainer_stats_t a;

    trainer_stats_init(&a);
    CHECK(a.rating[TRAINER_EX_INTERVAL] == TRAINER_RATING_BASE);

    /* an even match (level's opponent rating == the player's): a win nudges it up, a loss down,
     * by the same amount either way (the gap is 0, so expected is exactly half) */
    trainer_stats_rating_update(&a, TRAINER_EX_INTERVAL, 0u, true);
    CHECK(a.rating[TRAINER_EX_INTERVAL] == TRAINER_RATING_BASE + TRAINER_RATING_K / 2u);
    trainer_stats_init(&a);
    trainer_stats_rating_update(&a, TRAINER_EX_INTERVAL, 0u, false);
    CHECK(a.rating[TRAINER_EX_INTERVAL] == TRAINER_RATING_BASE - TRAINER_RATING_K / 2u);

    /* a much harder level (gap clamped to +400): winning swings it up by a full K, no more (an
     * even harder level still only clamps at the same +400 gap) */
    trainer_stats_init(&a);
    trainer_stats_rating_update(&a, TRAINER_EX_INTERVAL, 10u, true);
    CHECK(a.rating[TRAINER_EX_INTERVAL] == TRAINER_RATING_BASE + TRAINER_RATING_K);

    /* heavily favored (gap clamped to -400 the other way): losing costs the same full K */
    trainer_stats_init(&a);
    a.rating[TRAINER_EX_INTERVAL] = TRAINER_RATING_BASE + 1000u;
    trainer_stats_rating_update(&a, TRAINER_EX_INTERVAL, 0u, false);
    CHECK(a.rating[TRAINER_EX_INTERVAL] == TRAINER_RATING_BASE + 1000u - TRAINER_RATING_K);

    /* exercises keep separate ratings */
    trainer_stats_init(&a);
    trainer_stats_rating_update(&a, TRAINER_EX_CHORD, 0u, true);
    CHECK(a.rating[TRAINER_EX_INTERVAL] == TRAINER_RATING_BASE);
    CHECK(a.rating[TRAINER_EX_CHORD] == TRAINER_RATING_BASE + TRAINER_RATING_K / 2u);

    /* never underflows below the floor even after many losses (each step's own gap clamp already
     * limits it to TRAINER_RATING_K; TRAINER_RATING_MIN is just the hard backstop) */
    trainer_stats_init(&a);
    {
        int i;
        for (i = 0; i < 500; i++)
            trainer_stats_rating_update(&a, TRAINER_EX_DEGREE, 0u, false);
    }
    CHECK(a.rating[TRAINER_EX_DEGREE] >= TRAINER_RATING_MIN);
}

int main(void)
{
    test_rng();
    test_interval_names();
    test_interval_generate();
    test_interval_evaluate();
    test_chord_generate_and_evaluate();
    test_degree_generate_and_evaluate();
    test_degree_chromatic();
    test_melody_generate_and_evaluate();
    test_progression_generate();
    test_scale_generate();
    test_pitch_generate_and_evaluate();
    test_session_fixed();
    test_session_infinite();
    test_stats_weight_and_pick();
    test_stats_serialize_roundtrip();
    test_stats_rating_update();

    printf("%d/%d checks passed\n", g_count - g_fail, g_count);
    return g_fail ? 1 : 0;
}
