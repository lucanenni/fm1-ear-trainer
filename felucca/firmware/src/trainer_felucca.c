/* SPDX-License-Identifier: GPL-3.0-only */
/* The ear-trainer overlay (MENU > TRAINER, menu_items.c MI_TRAINER / ui_menu.c menu_input): while
 * ui.trainer is set, ui_draw_page() calls draw_trainer() instead of the normal UI and ui_input()
 * calls trainer_input() instead of the normal input handling (both touch-points are one `if`
 * each, next to the same thing UBOOT already does). Everything here is new, project-specific code:
 * it only calls the base through trainer_bridge.c (note on/off), panel.c/gfx.c (input labels,
 * text drawing) and plain globals (fm1_in, fm1_ms, ui, panel) that the base already exposes to
 * every page. The actual exercise logic (question generation, answer checking, the session state
 * machine, adaptive stats) is entirely in ../../../trainer/, compiled and tested on its own. */
#include "../../../trainer/trainer_types.h"
#include "../../../trainer/trainer_rng.h"
#include "../../../trainer/trainer_interval.h"
#include "../../../trainer/trainer_chord.h"
#include "../../../trainer/trainer_degree.h"
#include "../../../trainer/trainer_melody.h"
#include "../../../trainer/trainer_progression.h"
#include "../../../trainer/trainer_scale.h"
#include "../../../trainer/trainer_pitch.h"
#include "../../../trainer/trainer_question.h"
#include "../../../trainer/trainer_session.h"
#include "../../../trainer/trainer_stats.h"

/* -------------------------------------------------------------- storage --- */
/* storage.c/storage_hw.c are included later in this translation unit (felucca.c/felucca_web.c are
 * unity builds), so forward-declare just enough of their static API to save/load the Trainer's own
 * object (OBJ_TRAINER, storage.c) across power cycles, the same way project.c does for settings.
 * TRAINER_OBJ_ID must match storage.c's OBJ_TRAINER value (10, right after OBJ_AUTOSAVE). flash_ok
 * is storage_hw.c's own flag (tentative redeclaration: a plain C static merges into the same
 * object), set true in project.c's persist_boot() once the flash chip is recognized. */
#if FELUCCA_FLASH
#define TRAINER_OBJ_ID 10u
static uint8_t flash_ok;
static int st_save(uint32_t obj, const void *src, uint32_t len);
static int st_load(uint32_t obj, void *dst, uint32_t max);
#endif

/* ---------------------------------------------------------------- levels --- */
/* Predefined levels per exercise (spec 3.5's own example for intervals: "L1 = 3a M, 5a G, 8a; L2
 * = aggiunge 4a G, 6a M"). Chord and degree levels follow the same idea: start with the easiest
 * handful, grow it. The last chord/degree level is the "livello avanzato" spec 3.1.2/3.1.3 calls
 * out by name: sevenths, and chromatic (non-diatonic) degrees. */
static const uint8_t TR_IV_L1[] = {4, 7, 12};                        /* M3, P5, P8 */
static const uint8_t TR_IV_L2[] = {4, 5, 7, 9, 12};                  /* + P4, M6 */
static const uint8_t TR_IV_L3[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};   /* every interval in an octave */
static const uint8_t TR_IV_L4[] = {                                  /* spec 3.1.1: "optionally up to the
                                                                       * 15th" - every interval in two octaves */
    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24,
};
static const struct { const uint8_t *semitones; uint8_t n; } TR_IV_LEVEL[] = {
    {TR_IV_L1, (uint8_t)NELEM(TR_IV_L1)}, {TR_IV_L2, (uint8_t)NELEM(TR_IV_L2)}, {TR_IV_L3, (uint8_t)NELEM(TR_IV_L3)},
    {TR_IV_L4, (uint8_t)NELEM(TR_IV_L4)},
};

static const uint8_t TR_CH_L1[] = {TRAINER_CHORD_MAJOR, TRAINER_CHORD_MINOR};
static const uint8_t TR_CH_L2[] = {TRAINER_CHORD_MAJOR, TRAINER_CHORD_MINOR, TRAINER_CHORD_DIM, TRAINER_CHORD_AUG};
static const uint8_t TR_CH_L3[] = {TRAINER_CHORD_MAJOR, TRAINER_CHORD_MINOR, TRAINER_CHORD_DIM, TRAINER_CHORD_AUG,
                                    TRAINER_CHORD_SUS2, TRAINER_CHORD_SUS4};
static const uint8_t TR_CH_L4[] = {TRAINER_CHORD_MAJOR, TRAINER_CHORD_MINOR, TRAINER_CHORD_DIM, TRAINER_CHORD_AUG,
                                    TRAINER_CHORD_SUS2, TRAINER_CHORD_SUS4, TRAINER_CHORD_MAJ7, TRAINER_CHORD_DOM7,
                                    TRAINER_CHORD_MIN7, TRAINER_CHORD_M7B5, TRAINER_CHORD_DIM7};
static const struct { const uint8_t *quality; uint8_t n; } TR_CH_LEVEL[] = {
    {TR_CH_L1, (uint8_t)NELEM(TR_CH_L1)}, {TR_CH_L2, (uint8_t)NELEM(TR_CH_L2)}, {TR_CH_L3, (uint8_t)NELEM(TR_CH_L3)},
    {TR_CH_L4, (uint8_t)NELEM(TR_CH_L4)},
};

static const uint8_t TR_DG_L1[] = {TRAINER_SCALE_MAJOR};
static const uint8_t TR_DG_L2[] = {TRAINER_SCALE_MAJOR, TRAINER_SCALE_NATURAL_MINOR};
static const uint8_t TR_DG_L3[] = {TRAINER_SCALE_CHROMATIC};
static const struct { const uint8_t *scale; uint8_t n; } TR_DG_LEVEL[] = {
    {TR_DG_L1, (uint8_t)NELEM(TR_DG_L1)}, {TR_DG_L2, (uint8_t)NELEM(TR_DG_L2)}, {TR_DG_L3, (uint8_t)NELEM(TR_DG_L3)},
};

/* Multi-note melodic dictation (trainer_melody.h): level just grows the sequence length, since
 * there's nothing else to pick among at a given length (unlike the other exercises' levels,
 * which unlock more item_ids for trainer_stats_pick_weighted to choose from). */
static const uint8_t TR_ML_LEVEL[] = {2, 3, 4};

/* Harmonic progression recognition (trainer_progression.h, spec 3.2 post-MVP). */
static const uint8_t TR_PROG_L1[] = {TRAINER_PROG_I_IV_V_I, TRAINER_PROG_I_V_VI_IV};
static const uint8_t TR_PROG_L2[] = {
    TRAINER_PROG_I_IV_V_I, TRAINER_PROG_I_V_VI_IV, TRAINER_PROG_I_VI_IV_V,
    TRAINER_PROG_II_V_I, TRAINER_PROG_VI_IV_I_V,
};
static const struct { const uint8_t *prog; uint8_t n; } TR_PROG_LEVEL[] = {
    {TR_PROG_L1, (uint8_t)NELEM(TR_PROG_L1)}, {TR_PROG_L2, (uint8_t)NELEM(TR_PROG_L2)},
};

/* Scale/mode recognition (trainer_scale.h, spec 3.2 post-MVP). */
static const uint8_t TR_SCL_L1[] = {TRAINER_MODE_IONIAN, TRAINER_MODE_AEOLIAN};
static const uint8_t TR_SCL_L2[] = {
    TRAINER_MODE_IONIAN, TRAINER_MODE_DORIAN, TRAINER_MODE_PHRYGIAN, TRAINER_MODE_LYDIAN,
    TRAINER_MODE_MIXOLYDIAN, TRAINER_MODE_AEOLIAN, TRAINER_MODE_LOCRIAN,
};
static const struct { const uint8_t *mode; uint8_t n; } TR_SCL_LEVEL[] = {
    {TR_SCL_L1, (uint8_t)NELEM(TR_SCL_L1)}, {TR_SCL_L2, (uint8_t)NELEM(TR_SCL_L2)},
};

/* Pitch reference (trainer_pitch.h, spec 3.2 post-MVP, "optional"). */
static const uint8_t TR_PITCH_L1[] = {0, 2, 4, 5, 7, 9, 11};                   /* natural notes: C D E F G A B */
static const uint8_t TR_PITCH_L2[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};   /* all 12 */
static const struct { const uint8_t *pc; uint8_t n; } TR_PITCH_LEVEL[] = {
    {TR_PITCH_L1, (uint8_t)NELEM(TR_PITCH_L1)}, {TR_PITCH_L2, (uint8_t)NELEM(TR_PITCH_L2)},
};

/* spec 3.5: "plus a 'custom' level" for every exercise except MELODY (TR_ML_LEVEL's own comment:
 * there's nothing to toggle, its level just picks a sequence length) — one extra slot past the
 * predefined ones, tr_cfg.custom_*_mask's bits picked by the player via B_EDIT (trainer_input). */
static uint32_t tr_level_count(trainer_exercise_t ex)
{
    switch (ex) {
    case TRAINER_EX_INTERVAL:    return (uint32_t)NELEM(TR_IV_LEVEL) + 1u;
    case TRAINER_EX_CHORD:       return (uint32_t)NELEM(TR_CH_LEVEL) + 1u;
    case TRAINER_EX_MELODY:      return (uint32_t)NELEM(TR_ML_LEVEL);
    case TRAINER_EX_PROGRESSION: return (uint32_t)NELEM(TR_PROG_LEVEL) + 1u;
    case TRAINER_EX_SCALE:       return (uint32_t)NELEM(TR_SCL_LEVEL) + 1u;
    case TRAINER_EX_PITCH:       return (uint32_t)NELEM(TR_PITCH_LEVEL) + 1u;
    default:                     return (uint32_t)NELEM(TR_DG_LEVEL) + 1u;    /* TRAINER_EX_DEGREE */
    }
}
static bool tr_level_is_custom(trainer_exercise_t ex, uint32_t level)
{
    return ex != TRAINER_EX_MELODY && level == tr_level_count(ex) - 1u;
}

static struct {
    trainer_exercise_t ex; uint32_t level; uint32_t total_questions;
    uint32_t timbre, tempo, fb_vel;             /* indices into TR_TIMBRE/TR_TEMPO_MS/TR_FB_VEL */
    uint32_t lang;                               /* trainer_lang_t; 0 = TR_LANG_EN (defined further
                                                  * down, after this struct: the field just needs
                                                  * to be wide enough) */
    uint32_t custom_iv_mask;   /* bit (semitone - 1), semitone 1..24 (spec 3.1.1's "up to the 15th"):
                                * the custom level's (spec 3.5) enabled intervals */
    uint32_t custom_ch_mask;   /* TRAINER_CHORD_QUALITY_BIT(...) OR'd together */
    uint32_t custom_dg_mask;   /* TRAINER_SCALE_BIT(...) OR'd together */
    uint32_t answer_mode;      /* tr_answer_mode_t (spec 3.3): 0 = Suonando, 1 = Scegliendo. Never
                                * used for MELODY, which stays Suonando-only (tr_switch_exercise
                                * resets it back to 0 on entering MELODY) */
    uint32_t note_names;       /* tr_note_names_t (spec 3.8): 0 = letters (C D E...), 1 = solfège
                                * (Do Re Mi...), shown next to a feedback answer's absolute note */
    uint32_t custom_prog_mask; /* TRAINER_PROGRESSION_BIT(...) OR'd together */
    uint32_t custom_scale_mask; /* TRAINER_MODE_BIT(...) OR'd together */
    uint32_t custom_pitch_mask; /* bit = pitch class 0..11 */
    uint32_t advance_mode;     /* tr_advance_mode_t (spec 3.4 step 5): 0 = auto (fixed pause), 1 =
                                * manual (FX advances FEEDBACK to the next question) */
} tr_cfg = {TRAINER_EX_INTERVAL, 0, 0, 2u, 2u, 2u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
typedef enum { TR_ANSWER_PLAYED = 0, TR_ANSWER_CHOSEN } tr_answer_mode_t;
typedef enum { TR_NOTES_LETTERS = 0, TR_NOTES_SOLFEGE } tr_note_names_t;
typedef enum { TR_ADVANCE_AUTO = 0, TR_ADVANCE_MANUAL } tr_advance_mode_t;

/* ----------------------------------------------------------- generation --- */
/* The item_ids the current level (predefined or custom) allows for ex, for tr_generate_* below to
 * weight-pick among (spec 3.5) and for "Scegliendo" (spec 3.3, tr_choose_poll) to list and grade
 * against: both need exactly the same enumeration, so it lives in one place. 72 is the largest any
 * exercise ever needs (interval's custom level, up to the 15th: 24 semitones x 3 directions). */
#define TR_ENUM_MAX 72u
static uint32_t tr_enum_items(trainer_exercise_t ex, uint32_t level, uint32_t *ids)
{
    uint32_t n = 0, i, d, s;
    switch (ex) {
    case TRAINER_EX_INTERVAL:
        if (tr_level_is_custom(ex, level)) {
            for (i = 1; i <= TRAINER_INTERVAL_MAX_SEMITONES; i++)
                if (tr_cfg.custom_iv_mask & (1u << (i - 1u)))
                    for (d = 0; d < 3u; d++)
                        ids[n++] = TRAINER_INTERVAL_ITEM_ID(i, d);
        } else {
            for (i = 0; i < TR_IV_LEVEL[level].n; i++)
                for (d = 0; d < 3u; d++)                            /* ASC, DESC, HARMONIC (MIXED never stored) */
                    ids[n++] = TRAINER_INTERVAL_ITEM_ID(TR_IV_LEVEL[level].semitones[i], d);
        }
        break;
    case TRAINER_EX_CHORD:
        if (tr_level_is_custom(ex, level)) {
            for (i = 0; i < (uint32_t)TRAINER_CHORD_QUALITY_COUNT; i++)
                if (tr_cfg.custom_ch_mask & (1u << i))
                    ids[n++] = TRAINER_CHORD_ITEM_ID(i, TRAINER_VOICING_BLOCK);
        } else {
            for (i = 0; i < TR_CH_LEVEL[level].n; i++)
                ids[n++] = TRAINER_CHORD_ITEM_ID(TR_CH_LEVEL[level].quality[i], TRAINER_VOICING_BLOCK);
        }
        break;
    case TRAINER_EX_PROGRESSION:
        if (tr_level_is_custom(ex, level)) {
            for (i = 0; i < (uint32_t)TRAINER_PROG_COUNT; i++)
                if (tr_cfg.custom_prog_mask & (1u << i))
                    ids[n++] = TRAINER_PROGRESSION_ITEM_ID(i);
        } else {
            for (i = 0; i < TR_PROG_LEVEL[level].n; i++)
                ids[n++] = TRAINER_PROGRESSION_ITEM_ID(TR_PROG_LEVEL[level].prog[i]);
        }
        break;
    case TRAINER_EX_SCALE:
        if (tr_level_is_custom(ex, level)) {
            for (i = 0; i < (uint32_t)TRAINER_MODE_COUNT; i++)
                if (tr_cfg.custom_scale_mask & (1u << i))
                    ids[n++] = TRAINER_SCALE_ITEM_ID(i);
        } else {
            for (i = 0; i < TR_SCL_LEVEL[level].n; i++)
                ids[n++] = TRAINER_SCALE_ITEM_ID(TR_SCL_LEVEL[level].mode[i]);
        }
        break;
    case TRAINER_EX_PITCH:
        if (tr_level_is_custom(ex, level)) {
            for (i = 0; i < 12u; i++)
                if (tr_cfg.custom_pitch_mask & (1u << i))
                    ids[n++] = TRAINER_PITCH_ITEM_ID(i);
        } else {
            for (i = 0; i < TR_PITCH_LEVEL[level].n; i++)
                ids[n++] = TRAINER_PITCH_ITEM_ID(TR_PITCH_LEVEL[level].pc[i]);
        }
        break;
    default:                                                        /* TRAINER_EX_DEGREE (never MELODY) */
        if (tr_level_is_custom(ex, level)) {
            for (s = 0; s < (uint32_t)TRAINER_SCALE_TYPE_COUNT; s++)
                if (tr_cfg.custom_dg_mask & (1u << s))
                    for (d = 1; d <= trainer_degree_count((trainer_scale_type_t)s); d++)
                        ids[n++] = TRAINER_DEGREE_ITEM_ID(s, d);
        } else {
            for (s = 0; s < TR_DG_LEVEL[level].n; s++)
                for (d = 1; d <= trainer_degree_count((trainer_scale_type_t)TR_DG_LEVEL[level].scale[s]); d++)
                    ids[n++] = TRAINER_DEGREE_ITEM_ID(TR_DG_LEVEL[level].scale[s], d);
        }
        break;
    }
    return n;
}
/* Each of these lets trainer_stats.h pick one of tr_enum_items()'s ids (spec 3.5: wrong-more-often
 * items come up more often), then narrows the real generator's config to that single item so the
 * tested trainer/ code still does the actual construction (root note, event list, item_id) — this
 * file never builds a trainer_question_t by hand. */
static bool tr_generate_interval(uint32_t level, trainer_rng_t *rng, const trainer_stats_t *st, trainer_question_t *out)
{
    uint32_t ids[TR_ENUM_MAX], n, pick, chosen;
    trainer_interval_config_t cfg;
    n = tr_enum_items(TRAINER_EX_INTERVAL, level, ids);
    if (!n) return false;                                           /* custom mask emptied: no item to ask */
    pick = trainer_stats_pick_weighted(st, ids, n, rng);
    chosen = ids[pick];
    cfg.semitone_mask = TRAINER_SEMITONE_BIT((chosen >> 4) & 0xFFu);
    cfg.dir_mask = TRAINER_DIR_BIT(chosen & 0xFu);
    cfg.root_min = 48; cfg.root_max = 64;                           /* C3..E4: room for a 12-semitone interval */
    return trainer_interval_generate(&cfg, rng, out);
}
static bool tr_generate_chord(uint32_t level, trainer_rng_t *rng, const trainer_stats_t *st, trainer_question_t *out)
{
    uint32_t ids[TR_ENUM_MAX], n, pick, chosen;
    trainer_chord_config_t cfg;
    n = tr_enum_items(TRAINER_EX_CHORD, level, ids);
    if (!n) return false;
    pick = trainer_stats_pick_weighted(st, ids, n, rng);
    chosen = ids[pick];
    cfg.quality_mask = TRAINER_CHORD_QUALITY_BIT((chosen >> 4) & 0xFFu);
    cfg.voicing_mask = TRAINER_VOICING_BIT(chosen & 0xFu);
    cfg.inversion_mask = 1u;                                        /* root position only for the MVP */
    cfg.root_min = 48; cfg.root_max = 60;
    return trainer_chord_generate(&cfg, rng, out);
}
static bool tr_generate_degree(uint32_t level, trainer_rng_t *rng, const trainer_stats_t *st, trainer_question_t *out)
{
    uint32_t ids[TR_ENUM_MAX], n, pick, chosen;
    trainer_degree_config_t cfg;
    n = tr_enum_items(TRAINER_EX_DEGREE, level, ids);
    if (!n) return false;
    pick = trainer_stats_pick_weighted(st, ids, n, rng);
    chosen = ids[pick];
    cfg.scale_mask = TRAINER_SCALE_BIT((chosen >> 4) & 0xFFu);
    cfg.cadence_mask = TRAINER_CADENCE_BIT(TRAINER_CADENCE_I_IV_V_I) | TRAINER_CADENCE_BIT(TRAINER_CADENCE_DRONE);
    cfg.degree_mask = 1u << (chosen & 0xFu);
    cfg.root_min = 48; cfg.root_max = 60;
    return trainer_degree_generate(&cfg, rng, out);
}
static bool tr_generate_melody(uint32_t level, trainer_rng_t *rng, const trainer_stats_t *st, trainer_question_t *out)
{
    trainer_melody_config_t cfg;
    (void)st;    /* nothing to weight-pick among: TR_ML_LEVEL fixes note_count directly */
    cfg.note_count = TR_ML_LEVEL[level];
    cfg.root_min = 48; cfg.root_max = 60;
    return trainer_melody_generate(&cfg, rng, out);
}
static bool tr_generate_progression(uint32_t level, trainer_rng_t *rng, const trainer_stats_t *st, trainer_question_t *out)
{
    uint32_t ids[TR_ENUM_MAX], n, pick, chosen;
    trainer_progression_config_t cfg;
    n = tr_enum_items(TRAINER_EX_PROGRESSION, level, ids);
    if (!n) return false;
    pick = trainer_stats_pick_weighted(st, ids, n, rng);
    chosen = ids[pick];
    cfg.progression_mask = TRAINER_PROGRESSION_BIT(chosen & 0xFu);
    cfg.root_min = 48; cfg.root_max = 60;
    return trainer_progression_generate(&cfg, rng, out);
}
static bool tr_generate_scale(uint32_t level, trainer_rng_t *rng, const trainer_stats_t *st, trainer_question_t *out)
{
    uint32_t ids[TR_ENUM_MAX], n, pick, chosen;
    trainer_scale_config_t cfg;
    n = tr_enum_items(TRAINER_EX_SCALE, level, ids);
    if (!n) return false;
    pick = trainer_stats_pick_weighted(st, ids, n, rng);
    chosen = ids[pick];
    cfg.mode_mask = TRAINER_MODE_BIT(chosen & 0xFu);
    cfg.root_min = 48; cfg.root_max = 60;
    return trainer_scale_generate(&cfg, rng, out);
}
static bool tr_generate_pitch(uint32_t level, trainer_rng_t *rng, const trainer_stats_t *st, trainer_question_t *out)
{
    uint32_t ids[TR_ENUM_MAX], n, pick, chosen;
    trainer_pitch_config_t cfg;
    n = tr_enum_items(TRAINER_EX_PITCH, level, ids);
    if (!n) return false;
    pick = trainer_stats_pick_weighted(st, ids, n, rng);
    chosen = ids[pick];
    cfg.pitch_mask = 1u << (chosen & 0xFu);
    return trainer_pitch_generate(&cfg, rng, out);
}

/* ------------------------------------------------------------------ state --- */
typedef struct { int8_t note; uint32_t on_ms, off_ms; uint8_t on_done, off_done; } tr_sched_ev_t;

#define TR_VEL 100u                    /* spec 3.6: fixed velocity for questions, no hints from dynamics */
#define TR_FEEDBACK_MS 1400u           /* spec 3.4 step 5: "automatically"; a fixed pause while feedback shows */

/* spec 3.6's sound settings: a few FM6 presets "suited for listening", the note/cadence tempo,
 * and the feedback replay's own volume (separate from the question's, which stays TR_VEL fixed so
 * its dynamics never hint at the answer). Cycled with EN_PRESET/EN_K1/EN_K2 (trainer_input); each
 * table's index 2 is this feature's pre-existing default, so a freshly-flashed board sounds and
 * times exactly as it did before these settings existed. */
static const struct { uint8_t preset; const char *name; } TR_TIMBRE[] = {
    {0u, "E.PIANO"}, {6u, "ORGAN"}, {5u, "PIANO"}, {4u, "PAD"},
};
static const uint32_t TR_TEMPO_MS[] = {160u, 240u, 320u, 480u};   /* ms per abstract step */
static const uint32_t TR_FB_VEL[] = {40u, 70u, 100u, 127u};

/* spec 3.8: English by default, with a structure that allows adding Italian. Cycled with EN_K3.
 * Covers this file's own UI text (exercise names, hints, status words); the pure trainer/ core's
 * interval/chord/degree names (trainer_interval_name() etc.) stay as their short music-notation
 * symbols (M3, Sus4, b2...) in both languages, same as sheet music would. */
typedef enum { TR_LANG_EN = 0, TR_LANG_IT, TR_LANG_COUNT } trainer_lang_t;
static const char *const TR_EX_NAME[TR_LANG_COUNT][TRAINER_EX_COUNT] = {
    {"INTERVAL", "CHORD", "DEGREE", "MELODY", "PROGRESSION", "SCALE", "PITCH"},
    {"INTERVALLO", "ACCORDO", "GRADO", "MELODIA", "PROGRESSIONE", "SCALA", "INTONAZIONE"},
};
static const char *const TR_EX_HINT[TR_LANG_COUNT][TRAINER_EX_COUNT] = {
    {
        "PLAY THE INTERVAL FROM C",
        "PLAY ALL CHORD NOTES TOGETHER",
        "PLAY THE DEGREE FROM C",
        "PLAY EACH NOTE IN ORDER",
        "CHOOSE THE PROGRESSION YOU HEAR",
        "CHOOSE THE SCALE YOU HEAR",
        "PLAY OR CHOOSE THE NOTE SHOWN",
    }, {
        "SUONA L'INTERVALLO DA DO",
        "SUONA L'ACCORDO INSIEME",
        "SUONA IL GRADO DA DO",
        "SUONA LE NOTE IN ORDINE",
        "SCEGLI LA PROGRESSIONE CHE SENTI",
        "SCEGLI LA SCALA CHE SENTI",
        "SUONA O SCEGLI LA NOTA INDICATA",
    },
};
typedef enum {
    TR_S_SESSION_DONE, TR_S_CORRECT, TR_S_WRONG, TR_S_LISTENING, TR_S_YOUR_ANSWER,
    TR_S_DONE_FOOTER, TR_S_ASKING_FOOTER, TR_S_MISS, TR_S_AVG, TR_S_DEGREE, TR_S_DEG_ABBR, TR_S_LEN, TR_S_INF,
    TR_S_RESET_CONFIRM, TR_S_RESET_DONE,
    TR_S_CUSTOM, TR_S_CUSTOM_SHORT, TR_S_ON, TR_S_OFF, TR_S_EDIT_FOOTER,
    TR_S_CHOOSE, TR_S_CHOOSE_FOOTER, TR_S_CHOOSE_FOOTER_LOCKED, TR_S_DIR_UP, TR_S_DIR_DOWN, TR_S_DIR_TOGETHER,
    TR_S_FEEDBACK_FOOTER_MANUAL,
    TR_S_COUNT
} tr_str_id_t;
static const char *const TR_STR[TR_LANG_COUNT][TR_S_COUNT] = {
    {
        "SESSION DONE", "CORRECT", "WRONG", "LISTEN...", "YOUR ANSWER",
        "PLAY=NEW SESSION  HOME=EXIT", "PLAY=AGAIN  REC=ANSWER  HOME=EXIT", "MISS ", "AVG ", "DEGREE ", "DEG ", "LEN:", "INF",
        "RESET STATS? PRESS SAVE AGAIN", "STATS RESET",
        "CUSTOM LEVEL", "CUSTOM", "ON", "OFF", "KNOB4=ITEM  FX=TOGGLE  EDIT=DONE",
        "CHOOSE:", "KNOB4=ITEM  FX=SELECT  GLO=SUONANDO", "KNOB4=ITEM  FX=SELECT", " UP", " DOWN", " TOGETHER",
        "FX=NEXT  REC=ANSWER  HOME=EXIT",
    }, {
        "SESSIONE FINITA", "GIUSTO", "SBAGLIATO", "ASCOLTA...", "RISPOSTA",
        "PLAY=NUOVA SESSIONE  HOME=ESCI", "PLAY=RIPETI  REC=RISPOSTA  HOME=ESCI", "ERRORE ", "MEDIA ", "GRADO ", "GR ", "LUNGH:", "INF",
        "AZZERARE STATISTICHE? PREMI SAVE", "STATISTICHE AZZERATE",
        "LIVELLO PERSONALIZZATO", "PERSONAL.", "ON", "OFF", "MANOPOLA4=VOCE  FX=ATTIVA/DISATTIVA  EDIT=FINE",
        "SCEGLI:", "MANOPOLA4=VOCE  FX=SCEGLI  GLO=SUONANDO", "MANOPOLA4=VOCE  FX=SCEGLI", " SU", " GIU", " INSIEME",
        "FX=AVANTI  REC=RISPOSTA  HOME=ESCI",
    },
};

static trainer_rng_t tr_rng;
static trainer_stats_t tr_stats;
static trainer_session_t tr_sess;

/* Session length (spec 3.5: "sessione di N domande (10/20/50/infinita)"), cycled with the
 * ALGORITHM encoder (free while the Trainer overlay is up: ui_input.c's ui.trainer check returns
 * before the normal UI ever reads it). 0 = infinite, same as before this existed. */
static const uint32_t TR_SESSION_LENGTHS[] = {0, 10, 20, 50};
static uint32_t tr_session_length_index(void)
{
    uint32_t i;
    for (i = 0; i < NELEM(TR_SESSION_LENGTHS); i++)
        if (TR_SESSION_LENGTHS[i] == tr_cfg.total_questions)
            return i;
    return 0;
}
static void tr_session_length_step(int32_t dir)
{
    int32_t idx = (int32_t)tr_session_length_index() + (dir > 0 ? 1 : -1);
    if (idx < 0) idx = 0;
    if (idx >= (int32_t)NELEM(TR_SESSION_LENGTHS)) idx = (int32_t)NELEM(TR_SESSION_LENGTHS) - 1;
    tr_cfg.total_questions = TR_SESSION_LENGTHS[(uint32_t)idx];   /* the next session's length: the
                                                                    * current one plays out as started */
}
/* Clamped (not wrapping, like tr_session_length_step) step of an index in [0, count), for the
 * PRESETS/KNOB 1/KNOB 2 encoders below: timbre, tempo and feedback volume all just pick among a
 * short fixed list, same shape as the session length does. */
static uint32_t tr_index_step(uint32_t idx, int32_t dir, uint32_t count)
{
    int32_t v = (int32_t)idx + (dir > 0 ? 1 : -1);
    if (v < 0) v = 0;
    if (v >= (int32_t)count) v = (int32_t)count - 1;
    return (uint32_t)v;
}
static uint32_t tr_fmt_u32(char *b, uint32_t v)
{
    char tmp[10]; uint32_t n = 0, i;
    if (!v) { b[0] = '0'; return 1; }
    while (v && n < NELEM(tmp)) { tmp[n++] = (char)('0' + v % 10u); v /= 10u; }
    for (i = 0; i < n; i++) b[i] = tmp[n - 1u - i];
    return n;
}
static uint32_t tr_copy_str(char *dst, const char *src)
{
    uint32_t n = 0;
    while (src[n]) { dst[n] = src[n]; n++; }
    return n;
}
static const char *tr_str(tr_str_id_t id) { return TR_STR[tr_cfg.lang][id]; }
/* spec 3.8: "selectable note names" — letters or (fixed-do) solfège, independent of tr_cfg.lang
 * (Italian speakers may still want letters, English speakers may still want solfège). Used next to
 * a feedback answer's absolute note (tr_answer_name), not by the pure trainer/ core, which only
 * ever deals in relative degree/interval names. */
static const char *const TR_NOTE_LETTERS[12] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
};
static const char *const TR_NOTE_SOLFEGE[12] = {
    "DO", "DO#", "RE", "RE#", "MI", "FA", "FA#", "SOL", "SOL#", "LA", "LA#", "SI",
};
static uint32_t tr_note_name_from(int8_t note, char *buf)
{
    int v = (int)note % 12;
    uint8_t pc = (uint8_t)(v < 0 ? v + 12 : v);
    return tr_copy_str(buf, tr_cfg.note_names == TR_NOTES_SOLFEGE ? TR_NOTE_SOLFEGE[pc] : TR_NOTE_LETTERS[pc]);
}
static void tr_apply_timbre(void)
{
    apply_preset_to(&trk[TRAINER_TRACK], TR_TIMBRE[tr_cfg.timbre].preset);
    trk[TRAINER_TRACK].p[P_VOICE] = V_POLY;           /* chords (block voicing) need more than one voice */
}
static uint32_t tr_feedback_t0;
static uint32_t tr_len_shown_t0;   /* 0 = not showing; the ALGO knob has no other feedback (draw_trainer) */
static uint32_t tr_set_shown_t0;   /* same idea, for whichever of PRESETS/KNOB 1/KNOB 2 turned last */
static char tr_set_shown_buf[20];  /* the longest it holds: "FEEDBACK VOL " (13) + up to 3 digits + NUL */
/* Reset statistics (spec 3.5), on SAVE (unused elsewhere while ui.trainer: ui_input.c's B_SAVE
 * hold/UNDO handling sits after the ui.trainer early-return). First press arms a confirmation
 * shown in the hint slot for TR_RESET_ARM_MS; a second press within that window resets, any later
 * one re-arms instead. No separate cancel: the arm just expires. */
#define TR_RESET_ARM_MS 3000u
static uint32_t tr_reset_armed_t0; /* 0 = not armed */
static uint32_t tr_reset_done_t0;  /* 0 = not showing the post-reset flash */
static uint8_t tr_editing;         /* custom level editing (spec 3.5): B_EDIT toggles this on/off */
static uint32_t tr_edit_item;      /* index into tr_custom_universe_count(tr_cfg.ex), EN_K4-scrolled */
static uint32_t tr_choose_idx;      /* Scegliendo (spec 3.3): index into tr_enum_items(), EN_K4-scrolled */
static uint32_t tr_prev_held_mask;
static tr_sched_ev_t tr_sched[TRAINER_MAX_EVENTS];
static uint8_t tr_sched_n;
static uint8_t tr_sched_vel;       /* TR_VEL for a question, TR_FB_VEL[tr_cfg.fb_vel] for a feedback replay */
static uint32_t tr_sched_t0;
static uint8_t tr_playing;

/* Melody (TRAINER_EX_MELODY) answer capture: unlike the other exercises' "whatever is held when
 * every key is let go" (tr_answer_poll below), a melody is played one note at a time, so each
 * key-down is graded against the matching degree as soon as it happens (tr_mel_mark: 0 pending,
 * 1 correct, 2 wrong) and shown live (draw_trainer); the question is only graded as a whole
 * (trainer_session_answer_played) once every note is in, or the first wrong one ends it early. */
static int8_t tr_mel_ans[TRAINER_MELODY_MAX_NOTES];
static uint8_t tr_mel_mark[TRAINER_MELODY_MAX_NOTES];
static uint8_t tr_mel_n;
static uint32_t tr_mel_prev_held;

static bool tr_generate(trainer_question_t *out)
{
    switch (tr_cfg.ex) {
    case TRAINER_EX_INTERVAL: return tr_generate_interval(tr_cfg.level, &tr_rng, &tr_stats, out);
    case TRAINER_EX_CHORD:    return tr_generate_chord(tr_cfg.level, &tr_rng, &tr_stats, out);
    case TRAINER_EX_MELODY:   return tr_generate_melody(tr_cfg.level, &tr_rng, &tr_stats, out);
    case TRAINER_EX_PROGRESSION: return tr_generate_progression(tr_cfg.level, &tr_rng, &tr_stats, out);
    case TRAINER_EX_SCALE:    return tr_generate_scale(tr_cfg.level, &tr_rng, &tr_stats, out);
    case TRAINER_EX_PITCH:    return tr_generate_pitch(tr_cfg.level, &tr_rng, &tr_stats, out);
    default:                  return tr_generate_degree(tr_cfg.level, &tr_rng, &tr_stats, out);
    }
}
static void tr_schedule_play(const trainer_question_t *q, uint32_t vel)
{
    uint32_t step_ms = TR_TEMPO_MS[tr_cfg.tempo];
    uint8_t i;
    trainer_bridge_all_off();
    tr_sched_n = q->event_count < TRAINER_MAX_EVENTS ? q->event_count : TRAINER_MAX_EVENTS;
    tr_sched_vel = (uint8_t)vel;
    for (i = 0; i < tr_sched_n; i++) {
        tr_sched[i].note = q->events[i].note;
        tr_sched[i].on_ms = (uint32_t)q->events[i].start_step * step_ms;
        tr_sched[i].off_ms = tr_sched[i].on_ms + (uint32_t)q->events[i].dur_steps * step_ms - step_ms / 4u;
        tr_sched[i].on_done = tr_sched[i].off_done = 0;
    }
    tr_sched_t0 = fm1_ms;
    tr_playing = tr_sched_n != 0;
}
static void tr_sched_poll(void)
{
    uint32_t t, i; uint8_t all_done = 1;
    if (!tr_playing)
        return;
    t = fm1_ms - tr_sched_t0;
    for (i = 0; i < tr_sched_n; i++) {
        if (!tr_sched[i].on_done && t >= tr_sched[i].on_ms) {
            trainer_bridge_note_on((uint32_t)tr_sched[i].note, tr_sched_vel);
            tr_sched[i].on_done = 1;
        }
        if (tr_sched[i].on_done && !tr_sched[i].off_done && t >= tr_sched[i].off_ms) {
            trainer_bridge_note_off((uint32_t)tr_sched[i].note);
            tr_sched[i].off_done = 1;
        }
        all_done &= tr_sched[i].off_done;
    }
    if (all_done)
        tr_playing = 0;
}
static void tr_melody_reset(void)
{
    uint8_t i;
    tr_mel_n = 0;
    tr_mel_prev_held = 0;
    for (i = 0; i < TRAINER_MELODY_MAX_NOTES; i++)
        tr_mel_mark[i] = 0;
}
static void tr_next_question(void)
{
    trainer_question_t q;
    if (tr_generate(&q)) {
        trainer_session_set_question(&tr_sess, &q, fm1_ms);
        tr_schedule_play(&tr_sess.current, TR_VEL);
    }
    tr_prev_held_mask = 0;
    tr_melody_reset();
    tr_choose_idx = 0;
}
/* Re-arms the question just answered wrong, instead of generating a new one: the player keeps
 * hearing and answering the same prompt until they get it right, rather than it quietly rotating
 * away. tr_sess.current is copied onto itself (trainer_session_set_question() takes a pointer to
 * the question to ask), which only resets the replay count and re-enters TRAINER_SESSION_ASKING. */
static void tr_retry_question(void)
{
    trainer_session_set_question(&tr_sess, &tr_sess.current, fm1_ms);
    tr_schedule_play(&tr_sess.current, TR_VEL);
    tr_prev_held_mask = 0;
    tr_melody_reset();
    tr_choose_idx = 0;
}
static void tr_advance(void)
{
    if (!trainer_session_advance(&tr_sess))             /* total_questions reached: TRAINER_SESSION_DONE,
                                                          * the summary screen until PLAY starts a new one */
        return;
    if (tr_sess.last_result == TRAINER_CORRECT)
        tr_next_question();
    else
        tr_retry_question();
}

#if FELUCCA_FLASH
/* Flat wrapper around trainer_stats_serialize()/deserialize() (trainer_stats.h) plus the current
 * exercise/level, written to/read from OBJ_TRAINER as one opaque blob, the same scheme
 * settings_persist.c uses for Felucca's own settings (a magic tag so an unrecognized or
 * leftover-shaped block is ignored rather than misread). Loaded once per power-on (tr_enter(),
 * alongside the RNG seeding), saved once on exit (tr_exit()): no periodic flash writes while
 * playing, matching spec 3.6's "no storage access on the audio path". */
static const uint8_t TR_PERSIST_TAG[4] = {'T', 'R', 'P', '1'};
#define TR_PERSIST_HDR 24u             /* tag(4) + ex, level, session-length idx, timbre, tempo, fb_vel, lang
                                        * (11) + custom_iv_mask(3, up to 24 semitones) + custom_ch_mask(2)
                                        * + custom_dg_mask(1) + answer_mode(1) + note_names(1)
                                        * + custom_prog_mask(1) + custom_scale_mask(1) + custom_pitch_mask(2)
                                        * + advance_mode(1) */
#define TR_PERSIST_MAX (TR_PERSIST_HDR + 8u + (uint32_t)TRAINER_STATS_MAX_ITEMS * 12u + 4u * (uint32_t)TRAINER_EX_COUNT)

static void tr_load_persisted(void)
{
    uint8_t buf[TR_PERSIST_MAX];
    int n;
    if (!flash_ok)
        return;
    n = st_load(TRAINER_OBJ_ID, buf, sizeof buf);
    if (n < (int)TR_PERSIST_HDR || memcmp(buf, TR_PERSIST_TAG, 4) != 0)
        return;
    if (buf[4] < TRAINER_EX_COUNT &&
        trainer_stats_deserialize(&tr_stats, buf + TR_PERSIST_HDR, (size_t)n - TR_PERSIST_HDR)) {
        tr_cfg.ex = (trainer_exercise_t)buf[4];
        tr_cfg.level = buf[5] < tr_level_count(tr_cfg.ex) ? buf[5] : 0u;
        tr_cfg.total_questions = buf[6] < NELEM(TR_SESSION_LENGTHS) ? TR_SESSION_LENGTHS[buf[6]] : 0u;
        tr_cfg.timbre = buf[7] < NELEM(TR_TIMBRE) ? buf[7] : 2u;
        tr_cfg.tempo = buf[8] < NELEM(TR_TEMPO_MS) ? buf[8] : 2u;
        tr_cfg.fb_vel = buf[9] < NELEM(TR_FB_VEL) ? buf[9] : 2u;
        tr_cfg.lang = buf[10] < (uint32_t)TR_LANG_COUNT ? buf[10] : TR_LANG_EN;
        tr_cfg.custom_iv_mask = (uint32_t)buf[11] | ((uint32_t)buf[12] << 8) | ((uint32_t)buf[13] << 16);
        tr_cfg.custom_ch_mask = (uint32_t)buf[14] | ((uint32_t)buf[15] << 8);
        tr_cfg.custom_dg_mask = buf[16];
        if (tr_cfg.ex == TRAINER_EX_MELODY)
            tr_cfg.answer_mode = TR_ANSWER_PLAYED;
        else if (tr_cfg.ex == TRAINER_EX_PROGRESSION || tr_cfg.ex == TRAINER_EX_SCALE)
            tr_cfg.answer_mode = TR_ANSWER_CHOSEN;
        else
            tr_cfg.answer_mode = buf[17] <= (uint8_t)TR_ANSWER_CHOSEN ? buf[17] : 0u;
        tr_cfg.note_names = buf[18] <= (uint8_t)TR_NOTES_SOLFEGE ? buf[18] : 0u;
        tr_cfg.custom_prog_mask = buf[19];
        tr_cfg.custom_scale_mask = buf[20];
        tr_cfg.custom_pitch_mask = (uint32_t)buf[21] | ((uint32_t)buf[22] << 8);
        tr_cfg.advance_mode = buf[23] <= (uint8_t)TR_ADVANCE_MANUAL ? buf[23] : 0u;
    }
}
static void tr_save_persisted(void)
{
    uint8_t buf[TR_PERSIST_MAX];
    size_t blob;
    if (!flash_ok)
        return;
    memcpy(buf, TR_PERSIST_TAG, 4);
    buf[4] = (uint8_t)tr_cfg.ex;
    buf[5] = (uint8_t)tr_cfg.level;
    buf[6] = (uint8_t)tr_session_length_index();
    buf[7] = (uint8_t)tr_cfg.timbre;
    buf[8] = (uint8_t)tr_cfg.tempo;
    buf[9] = (uint8_t)tr_cfg.fb_vel;
    buf[10] = (uint8_t)tr_cfg.lang;
    buf[11] = (uint8_t)(tr_cfg.custom_iv_mask & 0xFFu);
    buf[12] = (uint8_t)((tr_cfg.custom_iv_mask >> 8) & 0xFFu);
    buf[13] = (uint8_t)((tr_cfg.custom_iv_mask >> 16) & 0xFFu);
    buf[14] = (uint8_t)(tr_cfg.custom_ch_mask & 0xFFu);
    buf[15] = (uint8_t)((tr_cfg.custom_ch_mask >> 8) & 0xFFu);
    buf[16] = (uint8_t)(tr_cfg.custom_dg_mask & 0xFFu);
    buf[17] = (uint8_t)tr_cfg.answer_mode;
    buf[18] = (uint8_t)tr_cfg.note_names;
    buf[19] = (uint8_t)(tr_cfg.custom_prog_mask & 0xFFu);
    buf[20] = (uint8_t)(tr_cfg.custom_scale_mask & 0xFFu);
    buf[21] = (uint8_t)(tr_cfg.custom_pitch_mask & 0xFFu);
    buf[22] = (uint8_t)((tr_cfg.custom_pitch_mask >> 8) & 0xFFu);
    buf[23] = (uint8_t)tr_cfg.advance_mode;
    blob = trainer_stats_serialize(&tr_stats, buf + TR_PERSIST_HDR, sizeof(buf) - TR_PERSIST_HDR);
    if (blob)
        st_save(TRAINER_OBJ_ID, buf, (uint32_t)(TR_PERSIST_HDR + blob));
}
#endif

/* A fresh session at the current exercise/level, length from tr_cfg.total_questions (spec 3.5:
 * "sessione di N domande (10/20/50/infinita)"): tr_enter(), the DONE summary's PLAY, and changing
 * exercise or level once the previous session is DONE (nothing to add a question to otherwise). */
static void tr_restart_session(void)
{
    trainer_session_start(&tr_sess, tr_cfg.ex, tr_cfg.total_questions);
    tr_next_question();
}
/* Custom level (spec 3.5): which exercise's mask B_EDIT/EN_K4/B_FX (trainer_input) operate on, how
 * many items it spans, and what to call each one — all keyed the same way tr_generate_* already
 * reads the mask. MELODY is never passed here (tr_level_is_custom is false for it). */
static uint32_t *tr_custom_mask_ptr(trainer_exercise_t ex)
{
    switch (ex) {
    case TRAINER_EX_INTERVAL:    return &tr_cfg.custom_iv_mask;
    case TRAINER_EX_CHORD:       return &tr_cfg.custom_ch_mask;
    case TRAINER_EX_PROGRESSION: return &tr_cfg.custom_prog_mask;
    case TRAINER_EX_SCALE:       return &tr_cfg.custom_scale_mask;
    case TRAINER_EX_PITCH:       return &tr_cfg.custom_pitch_mask;
    default:                     return &tr_cfg.custom_dg_mask;     /* TRAINER_EX_DEGREE */
    }
}
static uint32_t tr_custom_universe_count(trainer_exercise_t ex)
{
    switch (ex) {
    case TRAINER_EX_INTERVAL:    return TRAINER_INTERVAL_MAX_SEMITONES;
    case TRAINER_EX_CHORD:       return (uint32_t)TRAINER_CHORD_QUALITY_COUNT;
    case TRAINER_EX_PROGRESSION: return (uint32_t)TRAINER_PROG_COUNT;
    case TRAINER_EX_SCALE:       return (uint32_t)TRAINER_MODE_COUNT;
    case TRAINER_EX_PITCH:       return 12u;
    default:                     return (uint32_t)TRAINER_SCALE_TYPE_COUNT;
    }
}
static const char *tr_custom_item_name(trainer_exercise_t ex, uint32_t item_idx, char *buf)
{
    static const char *const SCALE_TYPE_NAME[TR_LANG_COUNT][TRAINER_SCALE_TYPE_COUNT] = {
        {"MAJOR", "MINOR", "CHROMATIC"}, {"MAGGIORE", "MINORE", "CROMATICO"},
    };
    switch (ex) {
    case TRAINER_EX_INTERVAL:    return trainer_interval_name((uint8_t)(item_idx + 1u));
    case TRAINER_EX_CHORD:       return trainer_chord_quality_name((trainer_chord_quality_t)item_idx);
    case TRAINER_EX_PROGRESSION: return trainer_progression_name((trainer_progression_t)item_idx);
    case TRAINER_EX_SCALE:       return trainer_scale_mode_name((trainer_scale_mode_t)item_idx);
    case TRAINER_EX_PITCH: {
        uint32_t len = tr_note_name_from((int8_t)item_idx, buf);
        buf[len] = 0;
        return buf;
    }
    default:                     return SCALE_TYPE_NAME[tr_cfg.lang][item_idx];
    }
}
/* First-run default for each exercise's custom mask: the same items as its L1 (the easiest
 * predefined level), so the custom level starts out usable rather than empty. Overwritten by
 * tr_load_persisted() right after, if a saved mask exists. */
static void tr_custom_mask_defaults(void)
{
    uint32_t i;
    for (i = 0; i < NELEM(TR_IV_L1); i++) tr_cfg.custom_iv_mask |= 1u << (TR_IV_L1[i] - 1u);
    for (i = 0; i < NELEM(TR_CH_L1); i++) tr_cfg.custom_ch_mask |= 1u << TR_CH_L1[i];
    for (i = 0; i < NELEM(TR_DG_L1); i++) tr_cfg.custom_dg_mask |= 1u << TR_DG_L1[i];
    for (i = 0; i < NELEM(TR_PROG_L1); i++) tr_cfg.custom_prog_mask |= 1u << TR_PROG_L1[i];
    for (i = 0; i < NELEM(TR_SCL_L1); i++) tr_cfg.custom_scale_mask |= 1u << TR_SCL_L1[i];
    for (i = 0; i < NELEM(TR_PITCH_L1); i++) tr_cfg.custom_pitch_mask |= 1u << TR_PITCH_L1[i];
}
static void tr_enter(void)
{
    if (!tr_rng.state) {                     /* trainer_rng_t's only field; 0 only before the first seed */
        trainer_rng_seed(&tr_rng, fm1_ms | 1u);
        trainer_stats_init(&tr_stats);       /* the default (and the fallback if nothing is restored
                                               * below): BSS zero-init is not good enough on its own
                                               * since trainer_stats_rating_update()'s baseline is
                                               * TRAINER_RATING_BASE, not 0 */
        tr_custom_mask_defaults();
#if FELUCCA_FLASH
        tr_load_persisted();                 /* once per power-on: restore stats + exercise/level */
#endif
    }
    set_engine_of(&trk[TRAINER_TRACK], ENGI_FM6);     /* spec 3.6: a plain, listenable tone (one of TR_TIMBRE's
                                                        * FM6 presets) regardless of whatever this track last had */
    tr_apply_timbre();
    tr_restart_session();
}
static void tr_exit(void)
{
    trainer_bridge_all_off();
#if FELUCCA_FLASH
    tr_save_persisted();
#endif
    tr_editing = 0;
    ui.trainer = 0;
    ui.force = 1;
}
static void tr_level_step(int32_t dir)
{
    int32_t lv = (int32_t)tr_cfg.level + (dir > 0 ? 1 : -1);
    uint32_t cnt = tr_level_count(tr_cfg.ex);
    if (lv < 0) lv = 0;
    if (lv >= (int32_t)cnt) lv = (int32_t)cnt - 1;
    tr_cfg.level = (uint32_t)lv;
    if (tr_sess.state == TRAINER_SESSION_DONE)
        tr_restart_session();
    else
        tr_next_question();
}
static void tr_switch_exercise(int32_t dir)
{
    int32_t ex = (int32_t)tr_cfg.ex + (dir > 0 ? 1 : -1);
    if (ex < 0) ex = TRAINER_EX_COUNT - 1;
    if (ex >= TRAINER_EX_COUNT) ex = 0;
    tr_cfg.ex = (trainer_exercise_t)ex;
    tr_cfg.level = 0;
    tr_editing = 0;
    tr_choose_idx = 0;
    if (tr_cfg.ex == TRAINER_EX_MELODY)
        tr_cfg.answer_mode = TR_ANSWER_PLAYED;              /* spec 3.3: MELODY is Suonando-only */
    else if (tr_cfg.ex == TRAINER_EX_PROGRESSION || tr_cfg.ex == TRAINER_EX_SCALE)
        tr_cfg.answer_mode = TR_ANSWER_CHOSEN;    /* no single-note "answer" for a whole progression/mode */
    tr_restart_session();                               /* a new exercise starts a new session (spec 3.5's
                                                          * summary is per exercise run, not mixed across them) */
}
/* Toggles whether item_idx is in ex's custom mask, refusing to clear the last enabled bit (an
 * empty mask would make tr_generate_* return false and freeze the question on screen). Re-rolls
 * the current question if ex's custom level is the one playing, so a just-disabled item can't
 * still be asked. */
static void tr_custom_toggle(trainer_exercise_t ex, uint32_t item_idx)
{
    uint32_t *mask = tr_custom_mask_ptr(ex);
    uint32_t bit = 1u << item_idx;
    if ((*mask & bit) && *mask == bit)
        return;
    *mask ^= bit;
    if (ex == tr_cfg.ex && tr_level_is_custom(ex, tr_cfg.level))
        tr_next_question();
}
/* Suonando (spec 3.3): the answer is whatever is held on the keybed when every key is let go
 * again — one note for an interval or a degree, a cluster for a chord — read straight from
 * fm1_in.notes (bit k = key k, 0 = F3 .. 26 = G5; the same chromatic mapping seq.c's kb_pitch
 * uses for its F3 base, 53). Octave is always accepted (spec 3.3's option), fixed on for the MVP. */
static void tr_answer_poll(void)
{
    uint32_t held = fm1_in.notes;
    int8_t ans[27]; uint8_t n, k;
    trainer_eval_t r;
    if (held) { tr_prev_held_mask = held; return; }
    if (!tr_prev_held_mask) return;
    if (tr_sess.state != TRAINER_SESSION_ASKING || tr_playing) { tr_prev_held_mask = 0; return; }
    for (n = 0, k = 0; k < 27u; k++)
        if ((tr_prev_held_mask >> k) & 1u)
            ans[n++] = (int8_t)(53u + k);
    tr_prev_held_mask = 0;
    r = trainer_session_answer_played(&tr_sess, ans, n, true, fm1_ms);
    trainer_stats_record(&tr_stats, tr_sess.current.item_id, r == TRAINER_CORRECT);
    trainer_stats_rating_update(&tr_stats, tr_cfg.ex, tr_cfg.level, r == TRAINER_CORRECT);
    tr_feedback_t0 = fm1_ms;
    if (r != TRAINER_CORRECT)                            /* spec 3.4 step 4: wrong -> hear the correct answer,
                                                            * spec 3.6: at the feedback volume, not the question's */
        tr_schedule_play(&tr_sess.current, TR_FB_VEL[tr_cfg.fb_vel]);
}
/* Suonando, melody variant: one key-down at a time (not "whatever is held at release", since the
 * notes are played one after another, not together). Each new note is graded immediately against
 * the matching degree, transposed to C like trainer_degree.h (no octave of its own, so any octave
 * is always accepted) and marked for draw_trainer() to highlight; a second key pressed before the
 * first is released is treated as a chord by mistake and ignored (fm1_in.notes may show more than
 * one new bit, but only a single new key is a valid melody note). The question is graded as a
 * whole, the same way as every other exercise, once the sequence is complete or the first wrong
 * note ends it early. */
static void tr_melody_poll(void)
{
    uint32_t held = fm1_in.notes, newbits;
    uint8_t k, new_count = 0, new_bit = 0;
    trainer_eval_t r;
    if (tr_sess.state != TRAINER_SESSION_ASKING || tr_playing) { tr_mel_prev_held = held; return; }
    newbits = held & ~tr_mel_prev_held;
    tr_mel_prev_held = held;
    if (!newbits || tr_mel_n >= tr_sess.current.answer.melody.note_count)
        return;
    for (k = 0; k < 27u; k++)
        if ((newbits >> k) & 1u) { new_count++; new_bit = k; }
    if (new_count != 1u)
        return;
    {
        int8_t note = (int8_t)(53u + new_bit);
        uint8_t want_pc = trainer_degree_pc_from_c(TRAINER_SCALE_MAJOR,
            (uint8_t)(tr_sess.current.answer.melody.degree_idx[tr_mel_n] + 1u));
        int v = note % 12; uint8_t got_pc = (uint8_t)(v < 0 ? v + 12 : v);
        uint8_t ok = got_pc == want_pc;
        tr_mel_ans[tr_mel_n] = note;
        tr_mel_mark[tr_mel_n] = ok ? 1u : 2u;
        tr_mel_n++;
        if (ok && tr_mel_n < tr_sess.current.answer.melody.note_count)
            return;                                      /* correct so far, more notes to go */
        r = trainer_session_answer_played(&tr_sess, tr_mel_ans, tr_mel_n, true, fm1_ms);
        trainer_stats_record(&tr_stats, tr_sess.current.item_id, r == TRAINER_CORRECT);
        trainer_stats_rating_update(&tr_stats, tr_cfg.ex, tr_cfg.level, r == TRAINER_CORRECT);
        tr_feedback_t0 = fm1_ms;
        if (r != TRAINER_CORRECT)
            tr_schedule_play(&tr_sess.current, TR_FB_VEL[tr_cfg.fb_vel]);
    }
}
/* Scegliendo (spec 3.3): instead of playing the answer, EN_K4/B_FX (trainer_input) scroll and pick
 * among tr_enum_items()'s list for the current exercise/level and submit the highlighted one.
 * Never called for MELODY (trainer_input only calls this when tr_cfg.answer_mode is
 * TR_ANSWER_CHOSEN, which tr_switch_exercise forces back to Suonando for MELODY). */
static void tr_choose_poll(uint32_t item_id)
{
    trainer_eval_t r = trainer_session_answer_chosen(&tr_sess, item_id, fm1_ms);
    trainer_stats_record(&tr_stats, tr_sess.current.item_id, r == TRAINER_CORRECT);
    trainer_stats_rating_update(&tr_stats, tr_cfg.ex, tr_cfg.level, r == TRAINER_CORRECT);
    tr_feedback_t0 = fm1_ms;
    if (r != TRAINER_CORRECT)
        tr_schedule_play(&tr_sess.current, TR_FB_VEL[tr_cfg.fb_vel]);
}
/* ---------------------------------------------------------------- key lights --- */
/* Copych-inspired visual aid: ui_leds() (ui_input.c) calls trainer_led_mask() instead of its usual
 * scale/grid/arp picture while ui.trainer is up, which would be meaningless over this overlay.
 * Never the answer while it's still being asked, only: whatever is currently sounding while
 * LISTEN plays (the eye follows the same notes the ear does), and once FEEDBACK is up, every key
 * (any octave) whose pitch class is part of the correct answer. */
static uint32_t tr_feedback_pc_mask(const trainer_question_t *q)
{
    uint32_t mask = 0;
    uint8_t pcs[4], n, i;
    switch (q->type) {
    case TRAINER_EX_INTERVAL:
        mask = 1u << trainer_interval_pc_from_c(q->answer.interval.semitones,
                                                 (trainer_interval_dir_t)q->answer.interval.dir);
        break;
    case TRAINER_EX_CHORD:
        trainer_chord_pitch_classes((trainer_chord_quality_t)q->answer.chord.quality,
                                     q->answer.chord.root_note, pcs, &n);
        for (i = 0; i < n; i++)
            mask |= 1u << pcs[i];
        break;
    case TRAINER_EX_MELODY:
        for (i = 0; i < q->answer.melody.note_count; i++)
            mask |= 1u << trainer_degree_pc_from_c(TRAINER_SCALE_MAJOR,
                               (uint8_t)(q->answer.melody.degree_idx[i] + 1u));
        break;
    case TRAINER_EX_PROGRESSION:                          /* every chord tone actually played */
    case TRAINER_EX_SCALE:                                /* every scale tone actually played */
        for (i = 0; i < q->event_count; i++) {
            int v = (int)q->events[i].note % 12;
            mask |= 1u << (uint32_t)(v < 0 ? v + 12 : v);
        }
        break;
    case TRAINER_EX_PITCH: {
        int v = (int)q->answer.pitch.note % 12;
        mask = 1u << (uint32_t)(v < 0 ? v + 12 : v);
        break;
    }
    default:                                              /* TRAINER_EX_DEGREE */
        mask = 1u << trainer_degree_pc_from_c((trainer_scale_type_t)q->answer.degree.scale_type,
                                               q->answer.degree.degree);
        break;
    }
    return mask;
}
static uint32_t trainer_led_mask(void)
{
    uint32_t mask = 0, i;
    if (tr_playing) {
        for (i = 0; i < tr_sched_n; i++)
            if (tr_sched[i].on_done && !tr_sched[i].off_done &&
                tr_sched[i].note >= 53 && tr_sched[i].note <= 79)
                mask |= 1u << (uint32_t)(tr_sched[i].note - 53);
        return mask;
    }
    if (tr_sess.state == TRAINER_SESSION_FEEDBACK) {
        uint32_t pc_mask = tr_feedback_pc_mask(&tr_sess.current), k;
        for (k = 0; k < 27u; k++)
            if ((pc_mask >> ((53u + k) % 12u)) & 1u)
                mask |= 1u << k;
    }
    return mask;
}
static void trainer_input(uint32_t pressed, uint32_t notes)
{
    int done = tr_sess.state == TRAINER_SESSION_DONE;
    (void)notes;
    if ((pressed >> panel.btn[B_HOME]) & 1u) { tr_exit(); return; }
    if ((pressed >> panel.btn[B_SAVE]) & 1u) {          /* spec 3.5: reset statistics, with confirmation */
        if (tr_reset_armed_t0 && fm1_ms - tr_reset_armed_t0 < TR_RESET_ARM_MS) {
            trainer_stats_init(&tr_stats);
            tr_reset_armed_t0 = 0;
            tr_reset_done_t0 = fm1_ms;
        } else {
            tr_reset_armed_t0 = fm1_ms;
        }
    }
    if (tr_cfg.ex != TRAINER_EX_MELODY && tr_cfg.ex != TRAINER_EX_PROGRESSION && tr_cfg.ex != TRAINER_EX_SCALE &&
        (pressed >> panel.btn[B_GLO]) & 1u) {   /* spec 3.3: Suonando <-> Scegliendo */
        uint32_t len;
        tr_cfg.answer_mode = tr_cfg.answer_mode == TR_ANSWER_CHOSEN ? TR_ANSWER_PLAYED : TR_ANSWER_CHOSEN;
        tr_choose_idx = 0;
        len = tr_copy_str(tr_set_shown_buf, tr_cfg.answer_mode == TR_ANSWER_CHOSEN ? "MODE: CHOSEN" : "MODE: PLAYED");
        tr_set_shown_buf[len] = 0;
        tr_set_shown_t0 = fm1_ms;
    }
    if ((pressed >> panel.btn[B_SCL]) & 1u) {           /* spec 3.8: letters <-> solfège note names */
        uint32_t len;
        tr_cfg.note_names = tr_cfg.note_names == TR_NOTES_SOLFEGE ? TR_NOTES_LETTERS : TR_NOTES_SOLFEGE;
        len = tr_copy_str(tr_set_shown_buf, tr_cfg.note_names == TR_NOTES_SOLFEGE ? "NOTES: DO RE MI" : "NOTES: C D E");
        tr_set_shown_buf[len] = 0;
        tr_set_shown_t0 = fm1_ms;
    }
    if ((pressed >> panel.btn[B_ARP]) & 1u) {           /* spec 3.4 step 5: auto <-> manual advance */
        uint32_t len;
        tr_cfg.advance_mode = tr_cfg.advance_mode == TR_ADVANCE_MANUAL ? TR_ADVANCE_AUTO : TR_ADVANCE_MANUAL;
        len = tr_copy_str(tr_set_shown_buf, tr_cfg.advance_mode == TR_ADVANCE_MANUAL ? "ADVANCE: MANUAL" : "ADVANCE: AUTO");
        tr_set_shown_buf[len] = 0;
        tr_set_shown_t0 = fm1_ms;
    }
    { int32_t s = panel_enc(EN_ALGO);                   /* the *next* session's length (no other feedback for
                                                          * it: flash the value briefly, draw_trainer) */
      if (s) { tr_session_length_step(s); tr_len_shown_t0 = fm1_ms; } }
    { int32_t s = panel_enc(EN_PRESET);                 /* spec 3.6: timbre (free, like EN_ALGO above: the
                                                          * normal UI never reads these three while ui.trainer) */
      if (s) {
          uint32_t len;
          tr_cfg.timbre = tr_index_step(tr_cfg.timbre, s, (uint32_t)NELEM(TR_TIMBRE));
          tr_apply_timbre();
          len = tr_copy_str(tr_set_shown_buf, TR_TIMBRE[tr_cfg.timbre].name);
          tr_set_shown_buf[len] = 0;
          tr_set_shown_t0 = fm1_ms;
      } }
    { int32_t s = panel_enc(EN_K1);                     /* spec 3.6: note duration / tempo */
      if (s) {
          uint32_t len;
          tr_cfg.tempo = tr_index_step(tr_cfg.tempo, s, (uint32_t)NELEM(TR_TEMPO_MS));
          len = tr_copy_str(tr_set_shown_buf, "TEMPO ");
          len += tr_fmt_u32(tr_set_shown_buf + len, TR_TEMPO_MS[tr_cfg.tempo]);
          tr_set_shown_buf[len] = 0;
          tr_set_shown_t0 = fm1_ms;
      } }
    { int32_t s = panel_enc(EN_K2);                     /* spec 3.6: feedback-signal volume, separate from
                                                          * the question's (TR_VEL, always fixed) */
      if (s) {
          uint32_t len;
          tr_cfg.fb_vel = tr_index_step(tr_cfg.fb_vel, s, (uint32_t)NELEM(TR_FB_VEL));
          len = tr_copy_str(tr_set_shown_buf, "FEEDBACK VOL ");
          len += tr_fmt_u32(tr_set_shown_buf + len, TR_FB_VEL[tr_cfg.fb_vel]);
          tr_set_shown_buf[len] = 0;
          tr_set_shown_t0 = fm1_ms;
      } }
    { int32_t s = panel_enc(EN_K3);                     /* spec 3.8: English by default, Italian selectable */
      if (s) {
          uint32_t len;
          tr_cfg.lang = tr_index_step(tr_cfg.lang, s, (uint32_t)TR_LANG_COUNT);
          len = tr_copy_str(tr_set_shown_buf, tr_cfg.lang == TR_LANG_IT ? "LANG: IT" : "LANG: EN");
          tr_set_shown_buf[len] = 0;
          tr_set_shown_t0 = fm1_ms;
      } }
    if (tr_cfg.ex != TRAINER_EX_MELODY && (pressed >> panel.btn[B_EDIT]) & 1u) {   /* spec 3.5: custom
                                                                                     * level editing */
        if (tr_editing) {
            tr_editing = 0;
        } else {
            uint32_t custom_level = tr_level_count(tr_cfg.ex) - 1u;
            if (tr_cfg.level != custom_level) { tr_cfg.level = custom_level; tr_next_question(); }
            tr_editing = 1;
            tr_edit_item = 0;
        }
    }
    if (tr_editing) {                           /* EN_K4 scrolls the highlighted item, B_FX toggles it;
                                                  * everything else (gameplay, PLAY/REC/OCT/SELECT) waits */
        uint32_t universe = tr_custom_universe_count(tr_cfg.ex);
        int32_t s = panel_enc(EN_K4);
        if (s) tr_edit_item = (uint32_t)(((int32_t)tr_edit_item + s + (int32_t)universe) % (int32_t)universe);
        if ((pressed >> panel.btn[B_FX]) & 1u)
            tr_custom_toggle(tr_cfg.ex, tr_edit_item);
        return;
    }
    if (!done) {
        tr_sched_poll();
        if (tr_cfg.ex == TRAINER_EX_MELODY)
            tr_melody_poll();
        else if (tr_cfg.answer_mode == TR_ANSWER_PLAYED)
            tr_answer_poll();
    }
    if (!done && !tr_playing && tr_cfg.ex != TRAINER_EX_MELODY && tr_cfg.answer_mode == TR_ANSWER_CHOSEN) {
        uint32_t ids[TR_ENUM_MAX], n = tr_enum_items(tr_cfg.ex, tr_cfg.level, ids);
        if (n) {
            int32_t s = panel_enc(EN_K4);
            if (tr_choose_idx >= n) tr_choose_idx = 0;
            if (s) tr_choose_idx = (uint32_t)(((int32_t)tr_choose_idx + s + (int32_t)n) % (int32_t)n);
            if (tr_sess.state == TRAINER_SESSION_ASKING && (pressed >> panel.btn[B_FX]) & 1u)
                tr_choose_poll(ids[tr_choose_idx]);
        }
    }
    if ((pressed >> panel.btn[B_PLAY]) & 1u) {
        if (done) {
            tr_restart_session();
        } else {                                        /* spec 3.4 step 2: replay, counted */
            if (tr_sess.state == TRAINER_SESSION_ASKING)
                trainer_session_replay(&tr_sess);
            tr_schedule_play(&tr_sess.current, TR_VEL);
        }
    }
    if (!done && (pressed >> panel.btn[B_REC]) & 1u)    /* spec 3.4 step 4: hear/compare the correct answer,
                                                          * spec 3.6: at the feedback volume */
        tr_schedule_play(&tr_sess.current, TR_FB_VEL[tr_cfg.fb_vel]);
    if ((pressed >> panel.btn[B_OCTDN]) & 1u) tr_level_step(-1);
    if ((pressed >> panel.btn[B_OCTUP]) & 1u) tr_level_step(1);
    { int32_t s = panel_enc(EN_SELECT); if (s) tr_switch_exercise(s); }
    if (tr_sess.state == TRAINER_SESSION_FEEDBACK) {
        if (tr_cfg.advance_mode == TR_ADVANCE_MANUAL) {
            if ((pressed >> panel.btn[B_FX]) & 1u)
                tr_advance();
        } else if (fm1_ms - tr_feedback_t0 >= TR_FEEDBACK_MS) {
            tr_advance();
        }
    }
}

/* ------------------------------------------------------------------ draw --- */

static const char *tr_answer_name(const trainer_question_t *q, char *buf)
{
    switch (q->type) {
    case TRAINER_EX_INTERVAL: {
        uint32_t len = tr_copy_str(buf, trainer_interval_name(q->answer.interval.semitones));
        buf[len++] = ' '; buf[len++] = '(';
        len += tr_note_name_from(q->answer.interval.ref_note, buf + len);
        buf[len++] = ')'; buf[len] = 0;
        return buf;
    }
    case TRAINER_EX_CHORD: {
        uint32_t len = tr_note_name_from(q->answer.chord.root_note, buf);
        buf[len++] = ' ';
        len += tr_copy_str(buf + len, trainer_chord_quality_name((trainer_chord_quality_t)q->answer.chord.quality));
        buf[len] = 0;
        return buf;
    }
    case TRAINER_EX_MELODY: {
        uint32_t i, len = 0;
        for (i = 0; i < q->answer.melody.note_count; i++) {
            if (i) buf[len++] = '-';
            buf[len++] = (char)('1' + q->answer.melody.degree_idx[i]);
        }
        buf[len] = 0;
        return buf;
    }
    case TRAINER_EX_PROGRESSION: {
        uint32_t len = tr_copy_str(buf, trainer_progression_name((trainer_progression_t)q->answer.progression.progression));
        buf[len++] = ' '; buf[len++] = '(';
        len += tr_note_name_from(q->answer.progression.root_note, buf + len);
        buf[len++] = ')'; buf[len] = 0;
        return buf;
    }
    case TRAINER_EX_SCALE: {
        uint32_t len = tr_copy_str(buf, trainer_scale_mode_name((trainer_scale_mode_t)q->answer.scale.mode));
        buf[len++] = ' '; buf[len++] = '(';
        len += tr_note_name_from(q->answer.scale.root_note, buf + len);
        buf[len++] = ')'; buf[len] = 0;
        return buf;
    }
    case TRAINER_EX_PITCH: {
        uint32_t len = tr_note_name_from(q->answer.pitch.note, buf);
        buf[len] = 0;
        return buf;
    }
    default: {
        uint32_t len = tr_copy_str(buf, tr_str(TR_S_DEGREE));
        len += tr_copy_str(buf + len, trainer_degree_name((trainer_scale_type_t)q->answer.degree.scale_type,
                                                            q->answer.degree.degree));
        buf[len++] = ' '; buf[len++] = '(';
        len += tr_note_name_from(q->answer.degree.target_note, buf + len);
        buf[len++] = ')'; buf[len] = 0;
        return buf;
    }
    }
}
/* The same, keyed off a bare item_id (trainer_stats.h) rather than a live question: the DONE
 * summary's "most missed" item (trainer_session_summary_t.worst_item_id) only has that. Each
 * exercise's item_id layout is documented in its own header (TRAINER_*_ITEM_ID); melody's is too
 * coarse (note_count only, trainer_melody.h) to name more than the exercise itself. */
static const char *tr_item_name(uint32_t id, char *buf)
{
    uint32_t top = id & 0xF000u;
    if (top == 0x1000u)
        return trainer_interval_name((id >> 4) & 0xFFu);
    if (top == 0x2000u)
        return trainer_chord_quality_name((trainer_chord_quality_t)((id >> 4) & 0xFFu));
    if (top == 0x4000u)
        return "MELODY";
    if (top == 0x5000u)
        return trainer_progression_name((trainer_progression_t)(id & 0xFu));
    if (top == 0x6000u)
        return trainer_scale_mode_name((trainer_scale_mode_t)(id & 0xFu));
    if (top == 0x7000u) {
        uint32_t len = tr_note_name_from((int8_t)(id & 0xFu), buf);
        buf[len] = 0;
        return buf;
    }
    {
        uint32_t len = tr_copy_str(buf, tr_str(TR_S_DEG_ABBR));
        len += tr_copy_str(buf + len, trainer_degree_name((trainer_scale_type_t)((id >> 4) & 0xFFu),
                                                            (uint8_t)((id & 0xFu) + 1u)));
        buf[len] = 0;
        return buf;
    }
}
/* Scegliendo (spec 3.3): tr_item_name() ignores an interval's direction (it only serves the DONE
 * summary's single "most missed" item, same name either way) but the choosing list needs to tell
 * its (semitones, dir) entries apart, so this appends the direction for TRAINER_EX_INTERVAL only. */
static const char *tr_choose_item_label(trainer_exercise_t ex, uint32_t id, char *buf)
{
    if (ex == TRAINER_EX_INTERVAL) {
        static const tr_str_id_t DIR_STR[3] = {TR_S_DIR_UP, TR_S_DIR_DOWN, TR_S_DIR_TOGETHER};
        uint32_t len = tr_copy_str(buf, trainer_interval_name((id >> 4) & 0xFFu));
        len += tr_copy_str(buf + len, tr_str(DIR_STR[id & 0xFu]));
        buf[len] = 0;
        return buf;
    }
    return tr_item_name(id, buf);
}
static void draw_trainer(void)
{
    char buf[32];
    uint32_t len;
    lcd_fill(0, 0, 240, 240, T_BG);
    if (tr_editing) {                           /* spec 3.5: custom level editing, a full-screen takeover
                                                  * like the DONE summary below */
        uint32_t mask = *tr_custom_mask_ptr(tr_cfg.ex);
        int on = (int)((mask >> tr_edit_item) & 1u);
        draw_text_box(0, 10, 240, &AF_M, TR_EX_NAME[tr_cfg.lang][tr_cfg.ex], T_TEXT, 1);
        draw_text_box(0, 70, 240, &AF_L, tr_str(TR_S_CUSTOM), T_THEME, 1);
        draw_text_box(0, 118, 240, &AF_M, tr_custom_item_name(tr_cfg.ex, tr_edit_item, buf), T_TEXT, 1);
        draw_text_box(0, 150, 240, &AF_M, tr_str(on ? TR_S_ON : TR_S_OFF), on ? T_OK : T_DIM, 1);
        draw_text_box(0, 218, 240, &AF_S, tr_str(TR_S_EDIT_FOOTER), T_DIM, 1);
        lcd_sync();
        return;
    }
    draw_text_box(0, 10, 240, &AF_M, TR_EX_NAME[tr_cfg.lang][tr_cfg.ex], T_TEXT, 1);
    if (tr_level_is_custom(tr_cfg.ex, tr_cfg.level)) {
        len = tr_copy_str(buf, tr_str(TR_S_CUSTOM_SHORT));
    } else {
        buf[0] = 'L'; buf[1] = (char)('1' + tr_cfg.level); len = 2u;
    }
    buf[len++] = ' '; buf[len++] = ' '; buf[len++] = ' '; buf[len++] = 'E'; buf[len++] = 'L'; buf[len++] = 'O'; buf[len++] = ' ';
    len += tr_fmt_u32(buf + len, tr_stats.rating[tr_cfg.ex]);
    buf[len] = 0;
    draw_text_box(0, 30, 240, &AF_S, buf, T_MID, 1);
    if (tr_sess.state == TRAINER_SESSION_DONE) {        /* spec 3.5: "riepilogo finale" once total_questions
                                                          * is reached (tr_cfg.total_questions, EN_ALGO) */
        trainer_session_summary_t sum;
        trainer_session_summary(&tr_sess, &sum);
        draw_text_box(0, 70, 240, &AF_L, tr_str(TR_S_SESSION_DONE), T_THEME, 1);
        len = tr_fmt_u32(buf, sum.correct);
        buf[len++] = '/';
        len += tr_fmt_u32(buf + len, sum.asked);
        buf[len++] = ' '; buf[len++] = ' ';
        len += tr_fmt_u32(buf + len, sum.pct_correct_permille / 10u);
        buf[len++] = '%'; buf[len] = 0;
        draw_text_box(0, 118, 240, &AF_M, buf, T_TEXT, 1);
        len = tr_copy_str(buf, tr_str(TR_S_AVG));
        len += tr_fmt_u32(buf + len, sum.avg_response_ms);
        buf[len++] = 'M'; buf[len++] = 'S'; buf[len] = 0;
        draw_text_box(0, 148, 240, &AF_S, buf, T_MID, 1);
        if (sum.has_worst_item) {
            char nb[8];
            const char *name = tr_item_name(sum.worst_item_id, nb);
            uint32_t k = 0;
            len = tr_copy_str(buf, tr_str(TR_S_MISS));
            while (name[k] && k < 20u) { buf[len + k] = name[k]; k++; }
            buf[len + k] = 0;
            draw_text_box(0, 172, 240, &AF_S, buf, T_WARN, 1);
        }
        draw_text_box(0, 218, 240, &AF_S, tr_str(TR_S_DONE_FOOTER), T_DIM, 1);
        lcd_sync();
        return;
    }
    if (tr_sess.state == TRAINER_SESSION_FEEDBACK) {
        int ok = tr_sess.last_result == TRAINER_CORRECT;
        draw_text_box(0, 84, 240, &AF_L, tr_str(ok ? TR_S_CORRECT : TR_S_WRONG), ok ? T_OK : T_WARN, 1);
        draw_text_box(0, 126, 240, &AF_M, tr_answer_name(&tr_sess.current, buf), T_THEME, 1);
    } else if (!tr_playing && tr_cfg.ex != TRAINER_EX_MELODY && tr_cfg.answer_mode == TR_ANSWER_CHOSEN) {
        uint32_t ids[TR_ENUM_MAX], n = tr_enum_items(tr_cfg.ex, tr_cfg.level, ids);
        draw_text_box(0, 100, 240, &AF_M, tr_str(TR_S_CHOOSE), T_TEXT, 1);
        if (n) {
            char lbuf[24];
            if (tr_choose_idx >= n) tr_choose_idx = 0;
            draw_text_box(0, 136, 240, &AF_M, tr_choose_item_label(tr_cfg.ex, ids[tr_choose_idx], lbuf), T_THEME, 1);
        }
        draw_text_box(0, 172, 240, &AF_S,
                      tr_str((tr_cfg.ex == TRAINER_EX_PROGRESSION || tr_cfg.ex == TRAINER_EX_SCALE)
                             ? TR_S_CHOOSE_FOOTER_LOCKED : TR_S_CHOOSE_FOOTER),
                      T_DIM, 1);
    } else {
        draw_text_box(0, 100, 240, &AF_M, tr_str(tr_playing ? TR_S_LISTENING : TR_S_YOUR_ANSWER), T_TEXT, 1);
        if (!tr_playing) {
            if (tr_reset_armed_t0 && fm1_ms - tr_reset_armed_t0 < TR_RESET_ARM_MS) {      /* spec 3.5: armed,
                                                                                            * waiting for the
                                                                                            * confirming 2nd SAVE */
                draw_text_box(0, 130, 240, &AF_S, tr_str(TR_S_RESET_CONFIRM), T_WARN, 1);
            } else if (tr_reset_done_t0 && fm1_ms - tr_reset_done_t0 < 1500u) {
                draw_text_box(0, 130, 240, &AF_S, tr_str(TR_S_RESET_DONE), T_THEME, 1);
            } else if (tr_len_shown_t0 && fm1_ms - tr_len_shown_t0 < 1500u) {   /* ALGO just turned: show its new
                                                                          * value instead of the usual hint */
                uint32_t n = TR_SESSION_LENGTHS[tr_session_length_index()];
                len = tr_copy_str(buf, tr_str(TR_S_LEN));
                buf[len++] = ' ';
                if (n) {
                    len += tr_fmt_u32(buf + len, n);
                } else {
                    len += tr_copy_str(buf + len, tr_str(TR_S_INF));
                }
                buf[len] = 0;
                draw_text_box(0, 130, 240, &AF_S, buf, T_THEME, 1);
            } else if (tr_set_shown_t0 && fm1_ms - tr_set_shown_t0 < 1500u) {   /* PRESETS/KNOB 1/KNOB 2 just
                                                                                  * turned: same idea */
                draw_text_box(0, 130, 240, &AF_S, tr_set_shown_buf, T_THEME, 1);
            } else {
                draw_text_box(0, 130, 240, &AF_S, TR_EX_HINT[tr_cfg.lang][tr_cfg.ex], T_MID, 1);
            }
            if (tr_cfg.ex == TRAINER_EX_MELODY) {           /* live per-note progress: . pending, O right, X wrong */
                uint32_t i, n = tr_sess.current.answer.melody.note_count, lc = 0;
                for (i = 0; i < n; i++) {
                    if (i) buf[lc++] = ' ';
                    buf[lc++] = i < tr_mel_n ? (tr_mel_mark[i] == 1u ? 'O' : 'X') : '.';
                }
                buf[lc] = 0;
                draw_text_box(0, 155, 240, &AF_M, buf, T_TEXT, 1);
            }
        }
    }
    len = tr_fmt_u32(buf, tr_sess.correct);
    buf[len++] = '/';
    len += tr_fmt_u32(buf + len, tr_sess.asked);
    buf[len] = 0;
    draw_text_box(0, 198, 240, &AF_S, buf, T_MID, 1);
    draw_text_box(0, 218, 240, &AF_S,
                  tr_str((tr_sess.state == TRAINER_SESSION_FEEDBACK && tr_cfg.advance_mode == TR_ADVANCE_MANUAL)
                         ? TR_S_FEEDBACK_FOOTER_MANUAL : TR_S_ASKING_FOOTER),
                  T_DIM, 1);
    lcd_sync();
}
