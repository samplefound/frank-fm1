/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception */
/* Modified 2026-10-23 for Frank for FM-1, beta 3: the FM-1 boots into Generate and has three
 * screens, GENERATE, KIT and FX, in the look Worn PK chose that day (Generate's screen: dark
 * green, mint and VT323). M-VAVE's pages are gone. What stays of its panel is the band painter,
 * the encoder acceleration, the health notices and the reset after a lost MIDI message.
 * Modified 2026-10-24 for beta 4: every screen is set in one VT323 face, at 25 px.
 *
 * All drawing and edits run on app_control, in the loop that fires Generate's hits, so drawing
 * stays small: the marking pass marks a part of the page only when what it shows changed, and a
 * band's pass composes just that band from the page's background up. */
#include "instrument.h"
#include "fm1_engine_control.h"
#include "drum808.h"
#include "generate/gen_play.h"
#include "kits.h"
#include "punch.h"
#include <stddef.h>
#include <string.h>
/* The screen's colors, BG to EXTRA, in the set the install page chose (palettes.h; Worn PK, 2026-12-28).
 * The startup screens keep their own: Frank's icon's two plums, #2f1237 and #e39af8, on his. */
#include "palettes.h"
enum { PLUM = 0x3087, COILS = 0xe4de };
static const uint8_t drum_colors[GEN_DRUMS] = {KICK, SNARE, HATS, GHOSTS};
/* Compose the final pixels before touching the LCD. Sixteen rows cost 7,680
 * bytes; unchanged bands and unchanged horizontal margins are not transferred.
 * A page change never exposes the temporary background clear on the panel. */
enum { PAINT_ROWS = 16, PAINT_BANDS = FM1_SCREEN_HEIGHT / PAINT_ROWS };
_Static_assert(FM1_SCREEN_WIDTH * PAINT_ROWS <= FM1_SCREEN_DMA_PIXELS, "LCD band capacity");
static uint16_t paint_pixels[FM1_SCREEN_WIDTH * PAINT_ROWS];
static uint8_t paint_left[PAINT_BANDS], paint_right[PAINT_BANDS];
static unsigned paint_rendering, paint_top, paint_next, paint_x, paint_end;
static uint32_t paint_priority;
static void paint_mark(unsigned x, unsigned y, unsigned w, unsigned h)
{
    for (unsigned b = y / PAINT_ROWS; b <= (y + h - 1) / PAINT_ROWS; ++b) {
        paint_priority |= 1U << b;
        if (x < paint_left[b]) paint_left[b] = (uint8_t)x;
        if (x + w > paint_right[b]) paint_right[b] = (uint8_t)(x + w);
    }
}
/* Many LCD pages share this bounded fill; keep a single native copy. */
static __attribute__((noinline)) void paint_fill(unsigned x, unsigned y, unsigned w, unsigned h, uint16_t color)
{
    if (!w || !h || x >= FM1_SCREEN_WIDTH || y >= FM1_SCREEN_HEIGHT) return;
    if (w > FM1_SCREEN_WIDTH - x) w = FM1_SCREEN_WIDTH - x;
    if (h > FM1_SCREEN_HEIGHT - y) h = FM1_SCREEN_HEIGHT - y;
    if (!paint_rendering) { paint_mark(x, y, w, h); return; }
    if (x >= paint_end || x + w <= paint_x) return;
    unsigned right = x + w < paint_end ? x + w : paint_end;
    if (x < paint_x) x = paint_x;
    color = shade(color);
    unsigned first = y < paint_top ? paint_top : y;
    unsigned end = y + h < paint_top + PAINT_ROWS ? y + h : paint_top + PAINT_ROWS;
    for (unsigned row = first; row < end; ++row)
        for (unsigned col = x; col < right; ++col)
            paint_pixels[(row - paint_top) * (paint_end - paint_x) + col - paint_x] = color;
}
/* The MPC plugin's lettering (tools/genfont): the text is IBM Plex Mono, 10 px to a letter, so the
 * line from x 8 to 232 holds 22, and the groove's name is Oswald. Text is placed by the top of its
 * capitals, 12 px tall in the text and 16 in the name. */
#include "letters.h"
enum { CAP = 12, NAME_CAP = 16 };
#ifdef FM1_HOST_TEST
/* tools/screens: every string drawn must end inside the box its caller gives it. */
static unsigned fit_failures;
static char fit_last[8][32];
static void fit_failed(const char *s)
{
    for (unsigned i = 0; i < 8 && i < fit_failures; ++i)
        if (!strncmp(fit_last[i], s, sizeof fit_last[i] - 1)) return;
    if (fit_failures < 8) strncpy(fit_last[fit_failures], s, sizeof fit_last[0] - 1);
    ++fit_failures;
}
#endif
/* Draws s with its capitals' top at `top` and returns its width; `right` is the edge of the box
 * it must fit. Band passes only: the marking pass marks a whole part of the page instead. */
static __attribute__((noinline)) unsigned vt(unsigned x, unsigned top, const char *s, uint16_t ink, unsigned right)
{
    unsigned w = lt_width(s);
#ifdef FM1_HOST_TEST
    if (x + w > right || right > FM1_SCREEN_WIDTH) fit_failed(s);
#else
    (void)right;
#endif
    lt_draw(x, top, s, shade(ink));
    return w;
}
/* Right-aligned at `right`, and kept clear of whatever ends at `left`. */
static unsigned vt_right(unsigned right, unsigned top, const char *s, uint16_t ink, unsigned left)
{
    unsigned w = lt_width(s), x = w > right ? 0 : right - w;
#ifdef FM1_HOST_TEST
    if (x < left) fit_failed(s);
#else
    (void)left;
#endif
    vt(x, top, s, ink, right);
    return x;
}
/* A part of the page. The marking pass marks its box when its signature changed; a band's pass
 * answers whether the box meets the band, that is, whether to draw it now. */
enum { SIG_BPM, SIG_PLAY, SIG_STAR, SIG_TABS, SIG_LINE, SIG_NAME, SIG_LANE, SIG_HEAD = SIG_LANE + GEN_DRUMS,
       SIG_TABLE, SIG_ROW, SIG_STRIP = SIG_ROW + 8, SIG_INTRO = SIG_STRIP + 4, SIGS };
struct draw_cache { unsigned shown_page; uint32_t sig[SIGS]; };
static struct draw_cache saved_cache, band_cache, *cache = &saved_cache;
static unsigned element(unsigned id, uint32_t sig, unsigned x, unsigned y, unsigned w, unsigned h)
{
    if (paint_rendering)
        return y < paint_top + PAINT_ROWS && y + h > paint_top && x < paint_end && x + w > paint_x;
    if (cache->sig[id] != sig) { cache->sig[id] = sig; paint_mark(x, y, w, h); }
    return 0;
}
static uint32_t signature(uint32_t seed, const void *bytes, unsigned n)
{
    const uint8_t *p = bytes;
    for (unsigned i = 0; i < n; ++i)
        seed = seed * 33U + p[i];
    return seed;
}
static uint32_t text_signature(uint32_t seed, const char *s) { return signature(seed, s, (unsigned)strlen(s)); }
/* Reuse the formatter across panel fields instead of duplicating it at every call. */
static __attribute__((noinline)) void decimal(char out[12], int value, unsigned digits)
{
    unsigned n = value < 0 ? (unsigned)-value : (unsigned)value, length;
    /* All displayed values are within -2040..2040; minimum width is optional. */
    length = 1;
    for (unsigned v = n; v >= 10; v /= 10)
        ++length;
    if (length < digits)
        length = digits;
    unsigned start = value < 0;
    if (start)
        out[0] = '-';
    out[start + length] = 0;
    while (length) {
        out[start + --length] = (char)('0' + n % 10);
        n /= 10;
    }
}
static char *put(char *at, const char *s)
{
    while (*s) *at++ = *s++;
    *at = 0;
    return at;
}
static char *put_number(char *at, int value)
{
    decimal(at, value, 1);
    return at + strlen(at);
}
/* The engine's names are mixed case; the screens are set in capitals. */
static char *put_upper(char *at, const char *s)
{
    for (; *s; ++s) *at++ = *s >= 'a' && *s <= 'z' ? (char)(*s - 'a' + 'A') : *s;
    *at = 0;
    return at;
}
/* PRESETS on KIT steps through the bank's kits, then the 808 (Worn PK, 2026-10-24). With no bank
 * there is one kit still, the KIT that has nothing to play. */
static unsigned kit_count(void)
{
    unsigned n = groove_samples_kits();
    return n ? n : 1;
}
/* A kit's name as the page wrote it, ten characters at most; KIT, or KIT and its number, for a
 * bank that names none; 808 past the last kit. */
static void kit_label(char out[16], unsigned k)
{
    const char *name = groove_samples_kit_name(k);
    if (k >= kit_count()) strcpy(out, "808");
    else if (name[0]) put_upper(out, name);
    else if (kit_count() == 1) strcpy(out, "KIT");
    else put_number(put(out, "KIT "), (int)k + 1);
}

/* The three screens and their keys (beta 3): HOME opens GENERATE, EDIT opens KIT, FX opens FX.
 * On GENERATE, ENV and LFO jump 10 grooves back and on, and ARP to a random one. SEL twice, on any screen,
 * starts Frank over.
 * PLAY starts at the 1 and stops, SEQ taps tempo, SAVE saves, white keys 1-8 play the kit's parts. */
enum { GEN, KIT, FX, INTRO_TITLE, INTRO_DATASET, INTRO_CREDIT };    /* the intro's are pages only */
enum { OCT_DOWN, OCT_UP, FX_KEY, SCL, ENV, LFO, EDIT, GLO, HOME, SAVE, ARP, SEQ, PLAY, REC };
#define BUTTON(b) (1U << (b))
static const uint8_t white_keys[8] = {0, 2, 4, 6, 7, 9, 11, 12};
/* FM1 EDIT key IDs 15,17,19,22 minus 14: the keys labeled OP1-OP4. */
static const uint8_t edit_keys[GEN_DRUMS] = {1, 3, 5, 8};
/* The kit's parts in key order, and what each plays on the 808. The 808's table shows four of
 * them, since its ghosts and pedal hat play its kick, snare and closed hat. */
enum { PARTS = 8, ROWS_808 = 4, NO_ROW = 255 };
static const char *const part_names[PARTS] = {"KICK", "GH KICK", "SNARE", "GH SNARE", "CL HAT", "OP HAT", "PD HAT", "EXTRA"};
static const uint8_t part_slots[PARTS] = {GEN_SLOT_KICK, GEN_SLOT_GHOST_KICK, GEN_SLOT_SNARE,
    GEN_SLOT_GHOST_SNARE, GEN_SLOT_CLOSED_HAT, GEN_SLOT_OPEN_HAT, GEN_SLOT_PEDAL_HAT, GEN_SLOT_EXTRA};
static const uint8_t part_drums[PARTS] = {D8_BD, D8_BD, D8_SD, D8_SD, D8_CH, D8_OH, D8_CH, D8_CP};
static const uint8_t part_velocity_808[PARTS] = {100, 40, 100, 40, 100, 100, 100, 100};
static const uint8_t part_colors[PARTS] = {KICK, KICK, SNARE, SNARE, HATS, HATS, HATS, EXTRA};
static const uint8_t row_parts_808[ROWS_808] = {0, 2, 4, 5};
static const uint8_t part_rows_808[PARTS] = {0, 0, 1, 1, 2, 3, 2, NO_ROW};
/* What the KIT table's columns and K1-K4 show, by sound and bank: a parameter found by its
 * name, the instrument's pan, or one of its sends. Every value is three characters at most, so
 * the four columns, 36 px apart, start 6 px after an eight-letter part name and end at 232 on
 * either sound. The strip under the table names them in the same order, so the table has no
 * heading row. */
enum { NOTHING, TONE, PAN, REVERB, DELAY, ROW_LABEL_X = 8, VALUE_X = 94, VALUE_PITCH = 36, VALUE_W = 30 };
static const struct column { const char *knob, *name; uint8_t kind; } columns[2][2][4] = {
    {{{"TUNE", "Tune", TONE}, {"LEVEL", "Level", TONE}, {"DECAY", "Decay", TONE}, {"PAN", "Pan", TONE}},
     {{"REV", "Rev", TONE}, {"DLY", "Dly", TONE}, {0}, {0}}},
    {{{"TUNE", "Tune", TONE}, {"LEVEL", "Level", TONE}, {"LEN", "Length", TONE}, {"PAN", 0, PAN}},
     {{"REV", 0, REVERB}, {"DLY", 0, DELAY}, {"CHOKE", "Choke", TONE}, {0}}}};
static const char *const fx_names[7] = {"REV TIME", "DLY TIME", "FEEDBACK", "RETURN", "DLY SYNC", "CLOCK", "TIMING"};
static const char *const fx_knobs[4] = {"REV", "DLY", "FDBK", "RETURN"};
/* Every fixed notice, none wider than the 224 px line (22 characters); tools/screens shows each. */
enum { N_SAVING, N_SAVED, N_OVERLOAD, N_MIDI_FULL, N_MIDI_OUT_FULL, N_CPU_GUARD, N_TAP_EXTERNAL,
       N_TAP_APPLIED, N_TAP_AGAIN, N_CLOCK_BPM, N_SAMPLE_SPACE, N_MEMORY, N_INVALID, N_FLASH_BUSY,
       N_FLASH_NOT_READY, N_FLASH_ERROR, N_EMPTY_SLOT, N_RESET_ARMED, N_RESET_KIT, N_RESET_808,
       N_RESET_UNDONE, N_PITCH_KIT, N_RESET_WET, N_OVER_ARMED, N_OVER, NOTICES };
static const char *const notices[NOTICES] = {
    "SAVING", "SAVED", "AUDIO OVERLOAD", "MIDI FULL: NOTES RESET", "MIDI OUT FULL: RESET",
    "VOICES ADAPTED FOR CPU", "TAP: EXT MIDI CLOCK", "TAP TEMPO APPLIED", "TAP AGAIN",
    "MIDI CLOCK SETS BPM", "REDUCE SAMPLE BANK", "NOT ENOUGH MEMORY", "INVALID PROJECT",
    "FLASH BUSY - RETRY", "FLASH NOT READY", "FLASH ERROR - RETRY", "EMPTY SLOT",
    "GLO AGAIN TO RESET", "KIT RESET: GLO X2 UNDO", "808 RESET: GLO X2 UNDO", "RESET UNDONE",
    "PITCH KEYS NEED A KIT", "FX RESET: GLO X2 UNDO",
    "SEL AGAIN: START OVER", "NEW START: NOT SAVED"};

static unsigned screen, gen_bank, kit_bank, kit_part, row_808, booted, sound_pending, intro, quiet;
static uint32_t intro_at, quiet_at;
static const char *notice;
static uint32_t notice_until;
static char master_notice[24], knob_notice[32];
static uint32_t previous_buttons, previous_keys, blocked_keys, frame_ms, tune_moves_seen;
static uint8_t key_track[PARTS], key_note[PARTS], retry_reset;
static uint32_t encoder_time[7];
static int8_t encoder_direction[7];
static uint8_t encoder_speed[7];
static unsigned ble_was_linked;
static uint32_t health_output;
static uint32_t health_at, health_underruns, health_dropped, health_adapted, health_dma;
static uint32_t layout_revision, layout_ms;
static unsigned layout_tried, layout_failed, pan_pending;
static uint32_t frame_time, led_cache;
static struct groove_view frame_view;
static int frame_step;
static unsigned frame_dirty;
static uint8_t frame_effects[4], frame_sends[GEN_KIT_TRACKS][2];
/* The table's values for each sound, copied from the engine only when they can have changed:
 * each copy of a different part pauses the audio for a moment, so at most two a pass. A row once
 * loaded keeps showing its last copy while a fresh one is pending, so a value never blanks. */
static uint8_t tones[2][PARTS][GROOVE_TONE_PARAMS];
static unsigned tones_loaded[2], tones_fresh[2];
/* What GLO's reset replaced, for GLO twice again to put back (kit_reset). Every track starts at
 * volume 100 (web/engine/sound.c, the project reset). */
enum { RESET_PARTS = GROOVE_DRUMS + 1, RESET_WINDOW_MS = 500, DEFAULT_VOLUME = 100 };
static struct {
    uint8_t tone[RESET_PARTS][GROOVE_TONE_PARAMS], sends[GEN_KIT_TRACKS][2], volume[GEN_KIT_TRACKS],
        pan[GEN_KIT_TRACKS], sound, ready;
} kept;
static uint32_t twice_at;
static uint8_t twice_armed;             /* the button whose first of two presses is in, as its bit: GLO or SEL */
enum { K3_KNOB = 4 };           /* c->encoders' K3; K4 follows it */
static uint32_t knob_rest_at[2];        /* K3's and K4's last detents, while each is turning for an effect */
static unsigned knob_turning[2];
static struct punch_knobs knobs_kept;   /* what GLO's reset of the effects replaced, for GLO twice again */
static unsigned knobs_kept_ready;

/* Generate's own settings record, in two of the 4 KB sectors the DX7 library used, which this
 * firmware leaves free (instrument.h, GROOVE_LIBRARY_OFFSET). SAVE writes the copy that isn't the
 * newest, so a power cut or a failed write mid-save leaves the last one whole, and writes nothing
 * when the newest already holds what would be saved. Boot reads the newest valid copy. */
enum { RECORD_MAGIC = 0x52474d46U, RECORD_VERSION = 2, RECORD_COPIES = 2, SAMPLE_BANK_MAGIC = 0x53314d46U };
_Static_assert(GROOVE_SAMPLE_OFFSET + GROOVE_SAMPLE_LIMIT <= GROOVE_LIBRARY_OFFSET,
               "no bank the workbench can write reaches the records");
_Static_assert(GROOVE_LIBRARY_OFFSET + RECORD_COPIES * FM1_FLASH_SECTOR_BYTES <= GROOVE_TUNING_OFFSET,
               "the records stay inside the DX7 library's sectors");
struct record {
    uint32_t magic, version, sequence, crc;
    int8_t value[GEN_PLAY_CONTROLS];        /* groove, Feel, Timing, then takes, densities, mutes */
    uint8_t sound, pan[GEN_KIT_TRACKS];     /* GEN_SOUND_*, then CC10 for the kit's four tracks */
    /* From 1.1 beta 4: the six wet amounts 1.2 knows (punch.h's PUNCH_WET_EFFECT), with a check of
     * their own and the spare bytes zero. They sit past the part `crc` covers, which is all 1.0 and
     * the betas before read, so going back to one keeps Generate's settings, and going back to 1.2
     * keeps the wet amounts too (in review, 2026-11-01). A record without them, or with a check that
     * fails, gives each its default. From 1.3 beta 5, every effect's K3 choice and K4 amount follow,
     * K3's then K4's in effect order and four spare bytes of zero, with a check of their own. 1.3 beta
     * 4's choices sat here in a shorter block, which fails it, and older firmware's SAVE erases the
     * sector and writes its shorter record, which reads as erased flash here: either way the knobs
     * take their defaults, apart from the six wet amounts, which come from their own block. */
    uint8_t wet[PUNCH_WETS], spare[2];
    uint32_t wet_crc;
    uint8_t knobs[2 * PUNCH_COUNT + 4];
    uint32_t knobs_crc;
    uint32_t color;                         /* COLOR_MARK plus the screen's color set; anything else is START_SET */
};
_Static_assert((2 * PUNCH_COUNT + 4) % 4 == 0, "the knobs and their spare bytes fill whole words");
/* The color set is the install page's to choose, often before any SAVE. A record with NO_SETTINGS for its
 * sound holds that choice alone: older firmware reads it as no record, and this one still starts from a
 * random groove and the kit. */
enum { COLOR_MARK = 0x434f4c00, NO_SETTINGS = 255 };
/* A unit that was never sent a color shows Neon, the MPC plugin's look (Worn PK, 2026-12-28). */
enum { START_SET = 1 };
enum { RECORD_CONTENT = offsetof(struct record, value), RECORD_BASE = offsetof(struct record, wet) };
_Static_assert(RECORD_BASE == 16 + GEN_PLAY_CONTROLS + 1 + GEN_KIT_TRACKS && RECORD_BASE % 4 == 0,
               "the part crc covers is the whole record 1.0 wrote, padding and all");
static struct record saved_record;          /* what the newest copy in flash holds, or zero */
static uint8_t pans[GEN_KIT_TRACKS] = {64, 64, 64, 64};
static uint32_t record_crc(const struct record *r)
{
    struct record copy = *r;
    copy.crc = 0;
    return ~groove_crc32(~0U, &copy, RECORD_BASE);
}
static uint32_t wet_crc(const struct record *r) { return ~groove_crc32(~RECORD_MAGIC, r->wet, sizeof r->wet + sizeof r->spare); }
static uint32_t knobs_crc(const struct record *r) { return ~groove_crc32(~RECORD_MAGIC, r->knobs, sizeof r->knobs); }
static void knobs_to(struct record *r, const struct punch_knobs *k)
{
    memcpy(r->knobs, k->k3, PUNCH_COUNT);
    memcpy(r->knobs + PUNCH_COUNT, k->k4, PUNCH_COUNT);
    memset(r->knobs + 2 * PUNCH_COUNT, 0, 4);
    for (unsigned w = 0; w < PUNCH_WETS; ++w) r->wet[w] = k->k4[PUNCH_WET_EFFECT[w]];
    r->spare[0] = r->spare[1] = 0;
    r->wet_crc = wet_crc(r);
    r->knobs_crc = knobs_crc(r);
}
static void knobs_from(const struct record *r, struct punch_knobs *k)
{
    memcpy(k->k3, r->knobs, PUNCH_COUNT);
    memcpy(k->k4, r->knobs + PUNCH_COUNT, PUNCH_COUNT);
}
/* A record's wet amounts and knobs as they apply: each block its own when it checks out, else the
 * defaults, the six wet amounts kept when only their block holds. */
static void record_wet(struct record *r)
{
    struct punch_knobs k;
    unsigned wets = r->wet_crc == wet_crc(r) && !r->spare[0] && !r->spare[1];
    for (unsigned w = 0; w < PUNCH_WETS; ++w) wets &= r->wet[w] <= 100;
    knobs_from(r, &k);
    unsigned valid = r->knobs_crc == knobs_crc(r) && punch_knobs_valid(&k);
    for (unsigned b = 2 * PUNCH_COUNT; b < sizeof r->knobs; ++b) valid &= !r->knobs[b];
    if (!valid) {
        k = PUNCH_KNOBS_DEFAULT;
        for (unsigned w = 0; wets && w < PUNCH_WETS; ++w) k.k4[PUNCH_WET_EFFECT[w]] = r->wet[w];
    }
    knobs_to(r, &k);
    if (r->color - COLOR_MARK >= PALETTES) r->color = COLOR_MARK + START_SET;
}
static void record_fill(struct record *r)
{
    memset(r, 0, sizeof *r);
    r->magic = RECORD_MAGIC;
    r->version = RECORD_VERSION;
    for (unsigned c = 0; c < GEN_PLAY_CONTROLS; ++c) r->value[c] = (int8_t)gen_play.value[c];
    r->sound = (uint8_t)gen_play.sound;
    memcpy(r->pan, pans, sizeof pans);
    struct punch_knobs k;
    punch_knobs_get(&k);
    knobs_to(r, &k);
    r->color = COLOR_MARK + palette;
}
static unsigned same_content(const struct record *a, const struct record *b)
{
    return !memcmp((const uint8_t *)a + RECORD_CONTENT, (const uint8_t *)b + RECORD_CONTENT,
                   sizeof *a - RECORD_CONTENT);
}
/* Positive when a legacy sample bank runs into either copy's sector, as project.c guards the
 * tuning sector; negative on a read error. */
static int bank_overlaps(void)
{
    uint32_t bank[3];
    if (fm1_flash_size() < GROOVE_FLASH_BYTES) return 1;
    int r = fm1_flash_read(GROOVE_SAMPLE_OFFSET, bank, sizeof bank);
    return r ? r : bank[0] == SAMPLE_BANK_MAGIC && bank[2] > GROOVE_SAMPLE_LIMIT;
}
/* Reads both copies into r; *newest is the index of the newest valid one, or -1. A copy that
 * can't be read counts as invalid and leaves the other standing; busy flash is tried again
 * later, and the error is returned only when neither copy could be read. */
static int records(struct record r[RECORD_COPIES], int *newest)
{
    int error = 0;
    unsigned unread = 0;
    *newest = -1;
    for (unsigned i = 0; i < RECORD_COPIES; ++i) {
        int e = fm1_flash_read(GROOVE_LIBRARY_OFFSET + i * FM1_FLASH_SECTOR_BYTES, &r[i], sizeof r[i]);
        if (e == FM1_FLASH_BUSY) return e;
        if (e) {
            error = e;
            ++unread;
            memset(&r[i], 0, sizeof r[i]);
            continue;
        }
        unsigned valid = r[i].magic == RECORD_MAGIC && r[i].version == RECORD_VERSION &&
                         r[i].crc == record_crc(&r[i]) && (r[i].sound <= GEN_SOUND_KIT || r[i].sound == NO_SETTINGS);
        for (unsigned t = 0; t < GEN_KIT_TRACKS; ++t) valid &= r[i].pan[t] <= 127;
        if (valid) record_wet(&r[i]);
        if (valid && (*newest < 0 || (int32_t)(r[i].sequence - r[*newest].sequence) > 0)) *newest = (int)i;
    }
    return unread == RECORD_COPIES ? error : 0;
}
/* SAVE's write, or with color_only the color set alone, over whatever else is saved. */
static int record_write(unsigned color_only)
{
    int r = bank_overlaps(), newest;
    if (r) return r < 0 ? r : GROOVE_PROJECT_TUNING_SPACE;
    struct record stored[RECORD_COPIES], next;
    r = records(stored, &newest);
    if (r) return r;
    record_fill(&next);
    if (color_only) {
        if (newest >= 0) next = stored[newest];
        else next.sound = NO_SETTINGS;
        next.color = COLOR_MARK + palette;
    }
    if (newest >= 0 && same_content(&next, &stored[newest])) { saved_record = stored[newest]; return 0; }
    unsigned target = newest == 0;
    next.sequence = newest >= 0 ? stored[newest].sequence + 1U : 1U;
    next.crc = record_crc(&next);
    uint32_t address = GROOVE_LIBRARY_OFFSET + target * FM1_FLASH_SECTOR_BYTES;
    r = fm1_flash_erase(address);
    if (!r) r = fm1_flash_write(address, &next, sizeof next);
    /* After an erase, nothing is saved until a write succeeds: the "*" says so. */
    if (r) memset(&saved_record, 0, sizeof saved_record);
    else saved_record = next;
    return r;
}

static __attribute__((noinline)) int clamp(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}
static unsigned encoder_active(const int16_t values[7])
{
    for (unsigned i = 0; i < 7; ++i)
        if (values[i])
            return 1;
    return 0;
}
static void read_encoders(const struct fm1_controls *controls, uint32_t now, unsigned boundary)
{
    /* Apply the first detent immediately. A continuing fast turn accelerates
     * only continuous parameters; page/option selectors retain raw detents.
     * Reversal, a pause or a new control context returns to fine adjustment. */
    if (boundary) memset(encoder_direction, 0, sizeof encoder_direction);
    for (unsigned i = 0; i < 7; ++i) {
        int direction = (controls->encoders[i] > 0) - (controls->encoders[i] < 0);
        if (!direction) continue;
        encoder_speed[i] = direction == encoder_direction[i] && now - encoder_time[i] <= 40U
            ? (uint8_t)clamp(encoder_speed[i] + 1, 1, 4) : 1;
        encoder_direction[i] = (int8_t)direction;
        encoder_time[i] = now;
    }
}
#ifdef FM1_HOST_TEST
static unsigned web_fine;
void groove_screen_web_fine(unsigned fine) { web_fine = fine; }
#endif
static int fm_encoder_delta(unsigned encoder, int16_t value)
{
#ifdef FM1_HOST_TEST
    if (web_fine) return value;
#endif
    int amount = value < 0 ? -(int)value : value;
    int gain = amount < 2 ? 1 : amount < 4 ? 2 : amount == 4 ? 3 : 4;
    if (gain < encoder_speed[encoder]) gain = encoder_speed[encoder];
    return value * gain;
}
static int post(uint8_t command, uint8_t a, uint8_t b, unsigned bytes)
{
    const uint8_t message[3] = {command, a, b};
    if (!groove_midi_local(message, bytes))
        return 1;
    retry_reset = 1;
    return 0;
}
static void set_notice(const char *text, uint32_t now, uint32_t ms) { notice = text; notice_until = now + ms; }

/* The kit's pans live in Generate's record, since the engine keeps no copy it can read back
 * and forgets them on a project load or a source change. CC10 goes straight to the engine's
 * input, which delivers it by channel as the keys' notes are, without groove_midi_local's echo to
 * MIDI out. A message the queue refuses is sent again on a later pass. */
static void send_pan(unsigned t)
{
    const uint8_t m[3] = {(uint8_t)(0xb0U | groove_midi_input_channel(t)), 10, pans[t]};
    if (fm1_midi_post(m, sizeof m)) pan_pending |= 1U << t;
    else pan_pending &= ~(1U << t);
}
static void send_pans(void)
{
    for (unsigned t = 0; t < GEN_KIT_TRACKS; ++t) send_pan(t);
}
static void release_part(unsigned part);
/* Held keys end their notes and stay silent until released. */
static void release_parts(void)
{
    for (unsigned part = 0; part < PARTS; ++part) release_part(part);
    blocked_keys |= previous_keys & ~PUNCH_KEYS;   /* the punch-in effects play on across screens */
}
/* Generate owns the project (beta 3): the kit on four sampler tracks, three tracks Off and the
 * 808 on the last, each track's own steps empty, so the sequencer plays nothing and Generate
 * plays everything live. Roles and channels go through the session settings, which persist, so
 * a later boot turns the three tracks Off before the project loads instead of building them and
 * tearing them down again. Mutes, solos, an arpeggiator and Local Control off left by an older
 * project or setting would silence or bend Generate with no page left to undo them, so they go
 * too. A track's MIDI-only mode stays: it keeps only sequenced and arpeggiated notes off the
 * track's own sound, and Generate's hits and the keys are live notes. With repair 0 it only says
 * whether anything differs. */
enum { NO_SOURCE = 255 };   /* a track that stays Off */
static unsigned track_source(unsigned t)
{
    return t < GEN_KIT_TRACKS ? GROOVE_SAMPLE : t == GEN_TRACK_808 ? GROOVE_808 : NO_SOURCE;
}
static unsigned layout_ok(void)
{
    for (unsigned t = 0; t < GROOVE_TRACKS; ++t) {
        unsigned want = track_source(t);
        if (want == NO_SOURCE ? groove_track_role(t) != GROOVE_TRACK_OFF
                                : groove_track_role(t) != GROOVE_TRACK_NORMAL || groove_source_type(t) != want)
            return 0;
    }
    return 1;
}
static __attribute__((cold)) unsigned layout_pass(unsigned repair)
{
    unsigned differs = 0, channels = 0, clash = 0;
    for (unsigned t = 0; t < GROOVE_TRACKS; ++t)       /* Off first, which frees memory */
        if (track_source(t) == NO_SOURCE && groove_track_role(t) != GROOVE_TRACK_OFF) {
            differs = 1;
            if (repair) (void)groove_settings_track(t, 0, GROOVE_TRACK_OFF - (int)groove_track_role(t));
        }
    for (unsigned t = 0; t < GROOVE_TRACKS; ++t) {
        unsigned want = track_source(t);
        if (want == NO_SOURCE) continue;
        if (groove_track_role(t) != GROOVE_TRACK_NORMAL) {
            differs = 1;
            if (repair) (void)groove_settings_track(t, 0, GROOVE_TRACK_NORMAL - (int)groove_track_role(t));
        }
        if (groove_source_type(t) != want) {
            differs = 1;
            if (repair) (void)groove_source_set(t, want);
        }
        struct groove_view v = {0};
        groove_get_view(t, 0, &v);
        differs |= v.active_steps || v.muted || v.solo || groove_arp_enabled(t);
        if (repair) {
            if (v.active_steps) (void)groove_edit_clear(t, 0, 2);
            if (v.muted) groove_mix_toggle(t, 0);
            if (v.solo) groove_mix_toggle(t, 1);
            if (groove_arp_enabled(t)) groove_arp_set(t, 0);
        }
        unsigned bit = 1U << groove_midi_input_channel(t);
        clash |= channels & bit;
        channels |= bit;
    }
    /* Each track needs its own input channel, or one hit would play on two tracks. */
    if (clash) {
        differs = 1;
        if (repair)
            for (unsigned t = 0; t < GROOVE_TRACKS; ++t)
                if (track_source(t) != NO_SOURCE)
                    (void)groove_settings_track(t, 1, (int)groove_channel(t) - (int)groove_midi_input_channel(t));
    }
    /* Local Control off would keep Generate and the keys from the engine. */
    if (!groove_midi_setting(0, 3)) {
        differs = 1;
        if (repair) groove_settings_midi(0, 3, 1);
    }
    /* Live out would send the engine's own notes beside the ones gen_play.c sends. */
    if (groove_midi_setting(0, 4)) {
        differs = 1;
        if (repair) groove_settings_midi(0, 4, -1);
    }
    return differs;
}
static __attribute__((cold)) void layout(void)
{
    if (layout_pass(0)) {
        release_parts();
        (void)layout_pass(1);
    }
    send_pans();
    tones_fresh[0] = tones_fresh[1] = 0;
    kept.ready = 0;     /* a new project's values aren't the ones the reset kept */
}

/* ---- Drawing ---- */
/* Where text sits, by the top of its capitals: the header, the line under it, and the rows of
 * KIT and FX, 17 px apart, which GENERATE's groove name and FEEL line share. Every page's knob
 * strip starts at STRIP_TOP. */
enum { HEAD_Y = 7, LINE_Y = 31, LINE_BOX = LINE_Y - 7, NAME_Y = 50, ROW_Y = 51, ROW_PITCH = 17, STRIP_TOP = 190,
       CHIP_W = 34 };
static unsigned row_y(unsigned r) { return ROW_Y + ROW_PITCH * r; }
/* A chip: lettered BG on INK when on, DIM on LANE when off. */
static void chip(unsigned x, unsigned y, unsigned h, unsigned top, const char *s, unsigned on)
{
    paint_fill(x, y, CHIP_W, h, on ? INK : LANE);
    vt(x + (CHIP_W - lt_width(s)) / 2, top, s, on ? BG : DIM, x + CHIP_W);
}
static void header(void)
{
    const struct groove_view *v = &frame_view;
    unsigned waiting = v->clock_mode && !v->tempo;
    if (element(SIG_BPM, v->tempo | waiting << 16, 0, 0, 86, 24)) {
        char n[12];
        if (waiting) strcpy(n, "---"); else decimal(n, v->tempo, 1);
        unsigned w = vt(8, HEAD_Y, n, INK, 48);
        vt(18 + w, HEAD_Y, "BPM", DIM, 86);         /* a space after the tempo */
    }
    if (element(SIG_PLAY, v->playing, 88, HEAD_Y, 10, CAP)) {
        if (v->playing)          /* the play triangle, drawn in rows as tall as the capitals */
            for (unsigned i = 0; i < CAP; ++i) paint_fill(88, HEAD_Y + i, (i < CAP - 1 - i ? i : CAP - 1 - i) + 1, 1, INK);
        else
            paint_fill(88, HEAD_Y + 1, 10, 10, INK);
    }
    if (element(SIG_STAR, frame_dirty, 104, 0, 10, 24) && frame_dirty) vt(104, HEAD_Y, "*", INK, 114);
    if (element(SIG_TABS, screen, 130, 2, 3 * CHIP_W + 4, 22)) {
        static const char *const tabs[3] = {"GEN", "KIT", "FX"};
        for (unsigned i = 0; i < 3; ++i) chip(130 + (CHIP_W + 2) * i, 2, 22, HEAD_Y, tabs[i], i == screen);
    }
}
/* The line under the header shows a notice for a moment, on every screen. Returns whether the
 * page's own line can be drawn. */
static unsigned notice_line(uint32_t sig)
{
    if (notice) sig = text_signature(0x6e6f74U, notice);
    if (!element(SIG_LINE, sig, 0, LINE_BOX, 240, 24)) return 0;
    if (notice) vt(8, LINE_Y, notice, INK, 232);
    return !notice;
}
#ifdef FM1_HOST_TEST
static char web_knobs[4][2][16];
#endif
/* The knob strip: beta 3's grid, four columns 58 px apart from x 6, each a 54 px bar, a label and a
 * value, the ink starting at x 7 near the other text's margin. The first three hold five letters,
 * which keeps a character clear of the next column's text; the last runs to the screen's edge, so
 * a six-letter label (58 px of ink) ends at x 238. A value too wide for its column loses its last
 * word (a unit). GENERATE's densities show a meter instead (meter 0..6, the value then NULL). */
enum { STRIP_X = 6, STRIP_W = 58, STRIP_BAR = 54, STRIP_LABEL = 6, STRIP_VALUE = 28 };
static void strip(unsigned col, unsigned top, const char *label, const char *value, int meter,
                  uint16_t bar, uint16_t label_color, uint16_t value_color)
{
#ifdef FM1_HOST_TEST
    memset(web_knobs[col], 0, sizeof web_knobs[col]);
    strncpy(web_knobs[col][0], label, 15);
    strncpy(web_knobs[col][1], value ? value : GEN_DENS_NAME[meter], 15);
#endif
    uint32_t sig = text_signature(text_signature(bar | (uint32_t)label_color << 8 | (uint32_t)value_color << 16, label),
                                  value ? value : "") * 33U + (uint32_t)meter;
    unsigned x = STRIP_X + STRIP_W * col, right = col < 3 ? x + STRIP_W - 8 : FM1_SCREEN_WIDTH;
    /* The box takes in the bar and the meter's last cell, which reach past the first three
     * columns' text box. */
    if (!element(SIG_STRIP + col, sig, x, top, col < 3 ? STRIP_BAR + 1 : right - x, 236 - top) || !label[0]) return;
    paint_fill(x + 1, top, STRIP_BAR, 3, bar);         /* over the label's ink, which starts at x + 1 */
    vt(x, top + STRIP_LABEL, label, label_color, right);
    if (!value) {               /* seven cells, the current one in the bar's color; As played a step brighter */
        for (int i = 0; i < GEN_DENSITIES; ++i)
            paint_fill(x + 1 + 8 * (unsigned)i, top + STRIP_VALUE, 6, CAP, i == meter ? bar : i == GEN_DENS_PLAYED ? BEAT : LANE);
        return;
    }
    char shown[16];
    strncpy(shown, value, sizeof shown - 1);
    shown[sizeof shown - 1] = 0;
    for (;;) {
        char *space = strrchr(shown, ' ');
        if (x + lt_width(shown) <= right || !space) { vt(x, top + STRIP_VALUE, shown, value_color, right); return; }
        *space = 0;
    }
}
static void strip_blank(unsigned col, unsigned top) { strip(col, top, "", "", 0, BG, BG, BG); }

/* Generate's pads drawn in each lane: Kick, Snare, Hats (both hi-hats, the ride and the pedal
 * hat) and Ghosts, as gen_engine.c groups them. A lane's label is centered on it, and the lanes
 * sit midway between the groove's name and the FEEL line. */
static const uint8_t lane_of_pad[GEN_PADS] = {3, 255, 2, 255, 0, 1, 2, 2, 3, 255, 255, 2, 255, 255, 255, 255};
enum { LANE_X = 72, LANE_Y = 74, LANE_H = 18, LANE_PITCH = 22, STEP_W = 5, FEEL_ROW = 7 };
_Static_assert(LANE_X + GEN_STEPS * STEP_W == 232, "the lanes end where the text does");
static __attribute__((noinline)) void lane(unsigned d)
{
    const struct gen_play *g = &gen_play;
    unsigned y = LANE_Y + LANE_PITCH * d, muted = (unsigned)g->value[GEN_PLAY_MUTE + d];
    if (!element(SIG_LANE + d, g->revision | muted << 31, 0, y, 240, LANE_H)) return;
    uint16_t color = muted ? DIM : drum_colors[d];
    char name[8];
    put_upper(name, GEN_DRUM_NAME[d]);
    vt(8, y + (LANE_H - CAP) / 2, name, color, LANE_X - 2);
    for (unsigned b = 0; b < GEN_STEPS / 4; ++b)    /* a beat stripe every four steps */
        paint_fill(LANE_X + b * 4 * STEP_W, y, 4 * STEP_W, LANE_H, b & 1U ? LANE : BEAT);
    if (frame_step >= 0) paint_fill(LANE_X + (unsigned)frame_step * STEP_W, y, STEP_W, LANE_H, HEAD);
    /* Each hit at its exact tick, so Feel's push and pull shows, as tall as it is loud. */
    for (unsigned i = 0; i < g->shown_count; ++i) {
        const struct gen_hit *h = &g->shown[i];
        if (lane_of_pad[h->pad] != d) continue;
        unsigned x = LANE_X + (h->tick * STEP_W + GEN_STEP_TICKS / 2) / GEN_STEP_TICKS,
                 tall = (h->vel * (LANE_H - 2) + 63U) / 127U;
        if (x > LANE_X + GEN_STEPS * STEP_W - 3) x = LANE_X + GEN_STEPS * STEP_W - 3;
        if (tall < 3) tall = 3;
        paint_fill(x, y + LANE_H - 1 - tall, 3, tall, color);
    }
}
static void gen_page(void)
{
    const struct gen_play *g = &gen_play;
    char line[40];
    unsigned built = g->gen.groove.name[0] != 0;
    if (notice_line((uint32_t)g->value[GEN_PLAY_GROOVE] << 16 | ((uint32_t)g->gen.index & 0x7fffU) << 1 | built)) {
        put_number(put(line, "GROOVE "), g->value[GEN_PLAY_GROOVE] + 1);
        unsigned end = 8 + vt(8, LINE_Y, line, DIM, 232);
        if (built) {
            put_upper(line, gen_style(&g->gen));
            vt_right(232, LINE_Y, line, DIM, end + 10);
        }
    }
    if (element(SIG_NAME, text_signature(0, g->gen.groove.name), 0, NAME_Y - 2, 240, 22)) {
        lt = &lt_heading;               /* no underscore in it, so the name's two words show with a space */
        vt(8, NAME_Y, g->gen.groove.name, INK, 232);
        lt = &lt_text;
    }
    for (unsigned d = 0; d < GEN_DRUMS; ++d) lane(d);
    /* The playhead repaints only the column it left and the one it entered. */
    if (!paint_rendering && cache->sig[SIG_HEAD] != (uint32_t)frame_step) {
        if (cache->sig[SIG_HEAD] < GEN_STEPS) paint_mark(LANE_X + cache->sig[SIG_HEAD] * STEP_W, LANE_Y, STEP_W, 3 * LANE_PITCH + LANE_H);
        if (frame_step >= 0) paint_mark(LANE_X + (unsigned)frame_step * STEP_W, LANE_Y, STEP_W, 3 * LANE_PITCH + LANE_H);
        cache->sig[SIG_HEAD] = (uint32_t)frame_step;
    }
    /* FEEL, then the sound that plays, always, and its SOUND label when two characters at least
     * part it from FEEL's name. The kit that plays goes by its name where the name fits, else by
     * KIT. With the kit chosen and none to play, the 808 that plays instead always shows,
     * followed by NO KIT when there's room for both. */
    unsigned missing = g->sound == GEN_SOUND_KIT && !g->kit, y = row_y(FEEL_ROW);
    if (element(SIG_TABLE, (unsigned)g->value[GEN_PLAY_FEEL] | g->sound << 8 | missing << 9 |
                groove_samples_kit() << 10 | (groove_samples_revision() & 0xffffU) << 16, 0, y - 4, 240, 20)) {
        vt(8, y, "FEEL", DIM, 48);
        put_upper(line, GEN_FEEL_NAME[g->value[GEN_PLAY_FEEL]]);
        unsigned end = 58 + vt(58, y, line, INK, 232), x = 232;
        if (missing && x - 60 - 10 - 30 >= end + 20) x = vt_right(x, y, "NO KIT", DIM, end + 10) - 10;
        char label[16] = "808";
        if (g->sound == GEN_SOUND_KIT && !missing) {
            kit_label(label, groove_samples_kit());
            if (x < end + 20 + lt_width(label)) strcpy(label, "KIT");
        }
        x = vt_right(x, y, label, INK, end + 20) - 10;
        if (!missing && x >= end + 20 + 50) vt_right(x, y, "SOUND", DIM, end + 20);
    }
    for (unsigned d = 0; d < GEN_DRUMS; ++d) {
        int muted = g->value[GEN_PLAY_MUTE + d], take = g->value[GEN_PLAY_TAKE + d];
        if (take) put_number(put(line, "T"), take);
        else strcpy(line, "ORIG");
        char name[8];
        put_upper(name, GEN_DRUM_NAME[d]);
        uint16_t color = muted ? DIM : drum_colors[d];
        strip(d, STRIP_TOP, name, gen_bank ? NULL : line, g->value[GEN_PLAY_DENSITY + d], color, color, muted ? DIM : INK);
    }
}
/* The KIT table's row: on the kit a part, on the 808 one of four drums; its track and part. */
static unsigned row_source(unsigned row, unsigned *part)
{
    if (gen_play.sound == GEN_SOUND_808) {
        *part = part_drums[row_parts_808[row]];
        return GEN_TRACK_808;
    }
    *part = part_slots[row];
    return GEN_SLOT_TRACK[part_slots[row]];
}
/* A kit part whose slot holds no sample: its row is dim and can't be edited. */
static unsigned row_empty(unsigned row)
{
    return gen_play.sound == GEN_SOUND_KIT && !groove_samples_frames(part_slots[row]);
}
static unsigned parameter(unsigned track, unsigned part, const char *name)
{
    for (unsigned i = 0; name && i < groove_tone_count(track, part); ++i) {
        const fm1_param_t *p = groove_tone_parameter(track, part, i);
        if (p && !strcmp(p->name, name)) return i;
    }
    return GROOVE_TONE_PARAMS;
}
/* Tune signed from its center (sampler 24, 808 64), pan as C, Ln or Rn, choke OFF or 1-4. */
static void pan_text(char out[12], unsigned v)
{
    out[0] = v < 64 ? 'L' : v > 64 ? 'R' : 'C';
    if (v != 64) decimal(out + 1, v < 64 ? 64 - (int)v : (int)v - 64, 1);
    else out[1] = 0;
}
static void column_text(const struct column *c, unsigned row, char out[12])
{
    unsigned part, track = row_source(row, &part), i = parameter(track, part, c->name);
    unsigned sound = gen_play.sound == GEN_SOUND_KIT;
    if (row_empty(row) || !(tones_loaded[sound] & 1U << row)) strcpy(out, row_empty(row) ? "-" : "");
    else if (c->kind == PAN) pan_text(out, pans[track]);
    else if (c->kind == REVERB || c->kind == DELAY) decimal(out, frame_sends[track][c->kind == DELAY], 1);
    else if (i >= GROOVE_TONE_PARAMS) strcpy(out, "--");
    else {
        const fm1_param_t *p = groove_tone_parameter(track, part, i);
        unsigned v = tones[sound][row][i];
        if (!strcmp(c->name, "Pan")) pan_text(out, v);
        else if (!strcmp(c->name, "Choke") && !v) strcpy(out, "OFF");
        else if (!strcmp(c->name, "Tune")) {
            out[0] = v < p->def ? '-' : '+';
            decimal(out + 1, v < p->def ? (int)(p->def - v) : (int)(v - p->def), 1);
        } else decimal(out, (int)v, 1);
    }
}
static void kit_page(void)
{
    const struct gen_play *g = &gen_play;
    unsigned kit = g->sound == GEN_SOUND_KIT, missing = kit && !g->kit, rows = kit ? PARTS : ROWS_808,
             selected = kit ? kit_part : row_808;
    /* SOUND, then the kit that plays or the 808, and its place among them, PRESETS's stops
     * (sketch A, Worn PK's pick, 2026-10-24). That took the OCT+ SEND hint's place. */
    unsigned stops = kit_count() + 1, at = kit ? groove_samples_kit() : stops - 1;
    if (notice_line(kit | missing << 1 | at << 2 | stops << 7 | (groove_samples_revision() & 0xffffU) << 12)) {
        char label[16], place[8];
        kit_label(label, at);
        put_number(put(put_number(place, (int)at + 1), "/"), (int)stops);
        vt(8, LINE_Y, "SOUND", DIM, 58);
        unsigned end = 64 + vt(64, LINE_Y, label, INK, 164);
        vt_right(232, LINE_Y, place, DIM, end + 8);
    }
    const struct column *cols = columns[kit][kit_bank];
    /* A change of sound or bank repaints the whole table. */
    if (element(SIG_TABLE, kit | missing << 1 | kit_bank << 2, 0, row_y(0) - 4, 240, row_y(8) - row_y(0) + 2)) {
        if (missing) {
            vt(8, row_y(0), "NO KIT", INK, 232);
            vt(8, row_y(2), "THE 808 PLAYS INSTEAD", DIM, 232);
            vt(8, row_y(3), "WRITE A KIT FROM", DIM, 232);
            vt(8, row_y(4), "KB \xd7 FM-1", DIM, 232);
        } else if (!kit) {
            vt(8, row_y(5), "GHOSTS AND PEDAL HAT", DIM, 232);
            vt(8, row_y(6), "PLAY THESE", DIM, 232);
        }
    }
    /* A row is its capitals and two pixels above and below, which the selected row fills. */
    for (unsigned r = 0; r < rows && !missing; ++r) {
        unsigned part = kit ? r : row_parts_808[r], y = row_y(r), sel = r == selected, empty = row_empty(r);
        char values[4][12];
        uint32_t sig = sel | empty << 1;
        for (unsigned c = 0; c < 4; ++c) {
            values[c][0] = 0;
            if (cols[c].knob) column_text(&cols[c], r, values[c]);
            sig = text_signature(sig, values[c]);
        }
        if (!element(SIG_ROW + r, sig, 0, y - 2, 240, CAP + 4)) continue;
        uint16_t color = empty ? DIM : part_colors[part];
        if (sel) paint_fill(0, y - 2, 240, CAP + 4, ROW);
        paint_fill(2, y + 3, 3, 8, color);
        vt(ROW_LABEL_X, y, part_names[part], sel && !empty ? INK : color, VALUE_X - 6);
        for (unsigned c = 0; c < 4; ++c) {
            unsigned x = VALUE_X + VALUE_PITCH * c;
            if (cols[c].knob) vt(x, y, values[c], empty ? DIM : INK, x + VALUE_W);
        }
    }
    for (unsigned c = 0; c < 4; ++c) {
        char value[12];
        if (missing || !cols[c].knob) { strip_blank(c, STRIP_TOP); continue; }
        column_text(&cols[c], selected, value);
        strip(c, STRIP_TOP, cols[c].knob, value, 0, row_empty(selected) ? DIM : part_colors[kit ? selected : row_parts_808[selected]],
              DIM, row_empty(selected) ? DIM : INK);
    }
}
static void fx_text(unsigned row, char out[16])
{
    static const char *const division[] = {"1/32T", "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/8D", "1/4"};
    unsigned synced = groove_delay_synced(frame_effects[1]);
    if (row == 1 && synced) strcpy(out, division[frame_effects[1] - GROOVE_DELAY_SYNC]);
    else if (row == 1) put(put_number(out, (int)((groove_delay_ticks() * 80U + 220U) / 441U)), " MS");
    else if (row < 4) decimal(out, frame_effects[row], 1);
    else if (row == 4) strcpy(out, synced ? "ON" : "OFF");
    else if (row == 5) strcpy(out, groove_clock_mode() ? "MIDI" : "INTERNAL");
    else put(put_number(out, gen_play.value[GEN_PLAY_TIMING]), " MS");
}
/* The release, on the line the betas' B1 to B6 held. 1.0 was the first public version, a builder's call
 * of 2026-10-25, open to review; 1.2 is 1.1 beta 5's punch-in effects as a release, Worn PK's name
 * for it (2026-11-01). 1.3 is 1.3 beta 5 as a release (Worn PK, 2026-11-02): every effect at 8 bits,
 * Delay on #2, and K3 and K4 on each. 1.4 adds SEL twice (Worn PK, 2026-12-30). */
#define GENERATE_RELEASE "1.4"
/* A beta's letters after the release, as "1.1B1" to "1.1B5" had them (a builder's call, 2026-10-27,
 * which Worn PK took); empty for a release. page/build.py reads GENERATE_RELEASE alone, which must
 * stay digits and dots. */
#define GENERATE_BETA ""
/* The diagnostics in one line of 22 characters: "1.1B1 POLL 12 AVG 5 BLD 2", the space after each
 * name dropped if it runs past the line, then POLL shortened to P, so the release stays in sight
 * even at the longest values (POLL 999, AVG and BLD 99), and only past that the release dropped.
 * With the beta's two letters, "1.1B1 POLL12 AVG5 BLD21" was a character over after a boot's first
 * rebuild (in review, 2026-10-27). POLL is held to three digits and AVG, a mean of 5 ms or so, and
 * BLD to two. */
static void diagnostics(char out[40])
{
    const struct gen_play *g = &gen_play;
    const uint32_t values[3] = {g->longest_ms, g->average_ms, g->build_ms}, most[3] = {999, 99, 99};
    static const char *const names[2][3] = {{" POLL", " AVG", " BLD"}, {" P", " AVG", " BLD"}};
    for (unsigned form = 0;; ++form) {
        char *at = form < 3 ? put(put(out, GENERATE_RELEASE), GENERATE_BETA) : out;
        for (unsigned i = 0; i < 3; ++i)
            at = put_number(put(put(at, names[form == 2][i] + (form == 3 && i == 0)), form == 0 ? " " : ""),
                            values[i] > most[i] ? (int)most[i] : (int)values[i]);
        if (form == 3 || lt_width(out) <= 224) return;
    }
}
/* FX's seven rows on KIT's grid, and the diagnostics in the place of KIT's eighth. A row's box
 * takes in the slash of 1/8, two pixels past the capitals either way. */
static void fx_page(void)
{
    char text[40];
    if (notice_line(0)) vt(8, LINE_Y, "SHARED FX", DIM, 232);
    for (unsigned r = 0; r < 7; ++r) {
        unsigned y = row_y(r);
        fx_text(r, text);
        if (element(SIG_ROW + r, text_signature(r, text), 0, y - 2, 240, CAP + 6)) {
            vt(8, y, fx_names[r], DIM, 122);
            vt(VALUE_X + VALUE_PITCH, y, text, INK, 232);
        }
    }
    diagnostics(text);
    if (element(SIG_TABLE, text_signature(0, text), 0, row_y(7) - 2, 240, CAP + 6)) vt(8, row_y(7), text, DIM, 232);
    for (unsigned c = 0; c < 4; ++c) {
        fx_text(c, text);
        strip(c, STRIP_TOP, fx_knobs[c], text, 0, INK, DIM, INK);
    }
}
/* ---- The intro (Worn PK, 2026-10-24) ----
 * An underscore cursor blinks, then types Frank in the lettering of his MPC plugin (title.h; Worn PK,
 * 2026-12-28: VT323 capitals until then).
 * The cursor returns to the start of the line, blinks, and pops into Frank's two coils and their
 * spark, all in his icon's two plums. Then the dataset's credit, Sample Found's screen (splash.h, the
 * same on every firmware), and GEN. It typed GENERATE beside four pads until the app took
 * the name Frank (2026-12-28), and three fewer letters bring each beat after them 330 ms earlier.
 * The numbers are its beats in ms from startup and its positions. */
enum { INTRO_CURSOR = 400, INTRO_BLINK_OFF = 800, INTRO_BLINK_ON = 1100, INTRO_TYPE = 1300, INTRO_LETTER = 110,
       INTRO_RETURN = 1850, INTRO_RETURN_OFF = 2150, INTRO_POP = 2350, INTRO_POP_FRAME = 40,
       INTRO_DATASET_AT = 3570, INTRO_CREDIT_AT = 5570, INTRO_END = 7570,
       TITLE_X = 107, TITLE_TOP = 106, CURSOR_W = 14, MARK_X = 80, MARK_Y = TITLE_TOP + 14,
       DATASET_X = 20, DATASET_Y = 42, DATASET_PITCH = 18 };
#include "splash.h"
#include "title.h"
/* Frank's symbol, two coils with a spark between them, on whole pixels: the pop's 55% and 112%,
 * then its full 34 px. Each row is its pixels from the left, highest bit first, to whole bytes. */
static const uint8_t mark_19[19 * 3] = {
    0x00, 0x00, 0x00, 0x38, 0x43, 0x80, 0x78, 0xf3, 0xc0, 0x79, 0xe3, 0xc0, 0x39, 0x63, 0x80,
    0x30, 0x41, 0x80, 0x7c, 0x07, 0xc0, 0x7c, 0x07, 0xc0, 0x30, 0x01, 0x80, 0x7c, 0x07, 0xc0,
    0x78, 0x03, 0xc0, 0x78, 0x03, 0xc0, 0x7c, 0x07, 0xc0, 0x30, 0x01, 0x80, 0x7c, 0x07, 0xc0,
    0x7c, 0x07, 0xc0, 0xfc, 0x07, 0xe0, 0xfe, 0x0f, 0xe0, 0x00, 0x00, 0x00};
static const uint8_t mark_38[38 * 5] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x01, 0x00, 0x0f, 0x80, 0x20, 0x07, 0xc0,
    0x1f, 0xc0, 0x20, 0x8f, 0xe0, 0x3f, 0xe0, 0x63, 0x9f, 0xf0, 0x3f, 0xe0, 0xff, 0x1f, 0xf0,
    0x3f, 0xe1, 0xfe, 0x1f, 0xf0, 0x1f, 0xc3, 0xfc, 0x0f, 0xe0, 0x1f, 0xc3, 0xdc, 0x0f, 0xe0,
    0x0f, 0x06, 0x18, 0x03, 0xc0, 0x07, 0x00, 0x10, 0x03, 0x80, 0x07, 0x00, 0x00, 0x03, 0x80,
    0x3f, 0xe0, 0x00, 0x1f, 0xf0, 0x7f, 0xf0, 0x00, 0x3f, 0xf8, 0x7f, 0xf0, 0x00, 0x3f, 0xf8,
    0x1f, 0xc0, 0x00, 0x0f, 0xe0, 0x07, 0x00, 0x00, 0x03, 0x80, 0x0f, 0x80, 0x00, 0x07, 0xc0,
    0x7f, 0xf0, 0x00, 0x3f, 0xf8, 0x7f, 0xf0, 0x00, 0x3f, 0xf8, 0x3f, 0xe0, 0x00, 0x1f, 0xf0,
    0x07, 0x00, 0x00, 0x03, 0x80, 0x07, 0x00, 0x00, 0x03, 0x80, 0x3f, 0xe0, 0x00, 0x1f, 0xf0,
    0x7f, 0xf0, 0x00, 0x3f, 0xf8, 0x7f, 0xf0, 0x00, 0x3f, 0xf8, 0x0f, 0x80, 0x00, 0x07, 0xc0,
    0x07, 0x00, 0x00, 0x03, 0x80, 0x1f, 0xc0, 0x00, 0x0f, 0xe0, 0x7f, 0xf0, 0x00, 0x3f, 0xf8,
    0x7f, 0xf0, 0x00, 0x3f, 0xf8, 0x3f, 0xe0, 0x00, 0x1f, 0xf0, 0x7f, 0xf0, 0x00, 0x3f, 0xf8,
    0xff, 0xf8, 0x00, 0x7f, 0xfc, 0xff, 0xf8, 0x00, 0x7f, 0xfc, 0xff, 0xf8, 0x00, 0x7f, 0xfc,
    0xff, 0xf0, 0x00, 0x3f, 0xf8, 0x00, 0x00, 0x00, 0x00, 0x00};
static const uint8_t mark_34[34 * 5] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x0e, 0x00, 0x00, 0x1c, 0x00, 0x1f, 0x80, 0x80, 0x7e, 0x00,
    0x3f, 0x81, 0x86, 0x7f, 0x00, 0x3f, 0xc1, 0xbc, 0xff, 0x00, 0x3f, 0xc3, 0xf8, 0xff, 0x00,
    0x3f, 0x87, 0xf0, 0x7f, 0x00, 0x1f, 0x8f, 0x70, 0x7e, 0x00, 0x0f, 0x1c, 0x60, 0x3c, 0x00,
    0x0e, 0x00, 0x40, 0x1c, 0x00, 0x0e, 0x00, 0x00, 0x1c, 0x00, 0x7f, 0xc0, 0x00, 0xff, 0x80,
    0x7f, 0xe0, 0x01, 0xff, 0x80, 0x3f, 0xc0, 0x00, 0xff, 0x00, 0x0e, 0x00, 0x00, 0x1c, 0x00,
    0x0f, 0x00, 0x00, 0x3c, 0x00, 0x7f, 0xc0, 0x00, 0xff, 0x80, 0x7f, 0xc0, 0x00, 0xff, 0x80,
    0x3f, 0xc0, 0x00, 0xff, 0x00, 0x0e, 0x00, 0x00, 0x1c, 0x00, 0x0f, 0x00, 0x00, 0x3c, 0x00,
    0x7f, 0xc0, 0x00, 0xff, 0x80, 0x7f, 0xc0, 0x00, 0xff, 0x80, 0x3f, 0xc0, 0x00, 0xff, 0x00,
    0x0e, 0x00, 0x00, 0x1c, 0x00, 0x1f, 0x80, 0x00, 0x7e, 0x00, 0x7f, 0xc0, 0x00, 0xff, 0x80,
    0x7f, 0xc0, 0x00, 0xff, 0x80, 0x3f, 0x80, 0x00, 0x7f, 0x00, 0xff, 0xe0, 0x01, 0xff, 0xc0,
    0xff, 0xf0, 0x03, 0xff, 0xc0, 0xff, 0xf0, 0x03, 0xff, 0xc0, 0xff, 0xe0, 0x01, 0xff, 0xc0,
    0x00, 0x00, 0x00, 0x00, 0x00};
static void mark(unsigned cx, unsigned cy, unsigned frame)
{
    static const uint8_t *const maps[3] = {mark_19, mark_38, mark_34};
    static const uint8_t sizes[3] = {19, 38, 34};
    unsigned size = sizes[frame], stride = (size + 7) / 8, x = cx - size / 2, y = cy - size / 2;
    for (unsigned r = 0; r < size; ++r)
        for (unsigned c = 0; c < size; ++c)
            if (maps[frame][r * stride + c / 8] >> (7 - (c & 7U)) & 1U) paint_fill(x + c, y + r, 1, 1, COILS);
}
static void intro_title(uint32_t t)
{
    unsigned typed = t < INTRO_TYPE ? 0 : (t - INTRO_TYPE) / INTRO_LETTER + 1, cursor = 0, frame = 0;
    if (typed > TITLE_LETTERS) typed = TITLE_LETTERS;
    /* The cursor: 0 none, 1 to 5 where that letter goes, 9 returned to the start of the line. */
    if (t >= INTRO_CURSOR && t < INTRO_TYPE) cursor = t < INTRO_BLINK_OFF || t >= INTRO_BLINK_ON;
    else if (t >= INTRO_TYPE && typed < TITLE_LETTERS) cursor = typed + 1;
    else if (t >= INTRO_RETURN && t < INTRO_RETURN_OFF) cursor = 9;
    if (t >= INTRO_POP) frame = t < INTRO_POP + INTRO_POP_FRAME ? 1 : t < INTRO_POP + 2 * INTRO_POP_FRAME ? 2 : 3;
    if (!element(SIG_INTRO, typed | cursor << 4 | frame << 8, 0, TITLE_TOP - 6, 240, 40)) return;
    unsigned end = typed ? title_ends[typed - 1] : 0;
    title_draw(TITLE_X, TITLE_TOP, end);
    if (cursor) paint_fill(cursor == 9 ? MARK_X - CURSOR_W / 2 : TITLE_X + end + (typed ? 3 : 0), TITLE_TOP + TITLE_H - 4, CURSOR_W, 4, COILS);
    if (frame) mark(MARK_X, MARK_Y, frame - 1);
}
/* The dataset's credit, which its CC BY 4.0 license asks for, in Frank's web footer's words and Sample
 * Found's colors. */
static const char *const dataset_lines[] = {"GROOVES MEASURED", "FROM THE GROOVE MIDI", "DATASET BY GOOGLE",
    "LLC, CC BY 4.0, AND", "FROM A NOTEBOOK OF", "WRITTEN DRUM", "PATTERNS, REDUCED", "TO PER-STYLE", "STATISTICS."};
static void intro_dataset(void)
{
    for (unsigned i = 0; i < sizeof dataset_lines / sizeof *dataset_lines; ++i)
        lt_draw(DATASET_X, DATASET_Y + DATASET_PITCH * i, dataset_lines[i], SPLASH_PAPER);
}
static void draw_page(void)
{
    uint32_t t = frame_time - intro_at;
    unsigned page = !intro ? screen : t < INTRO_DATASET_AT ? INTRO_TITLE : t < INTRO_CREDIT_AT ? INTRO_DATASET : INTRO_CREDIT;
    if (page != cache->shown_page) {
        cache->shown_page = page;
        paint_fill(0, 0, 240, 240, page == INTRO_TITLE ? PLUM : page >= INTRO_DATASET ? SPLASH_GROUND : BG);
        memset(cache->sig, 0xff, sizeof cache->sig);
    }
    if (page == INTRO_TITLE) { intro_title(t); return; }
    if (page == INTRO_DATASET) { if (element(SIG_INTRO, 1, 0, 0, 240, 240)) intro_dataset(); return; }
    if (page == INTRO_CREDIT) { if (element(SIG_INTRO, 2, 0, 0, 240, 240)) splash(); return; }
    header();
    if (screen == GEN) gen_page();
    else if (screen == KIT) kit_page();
    else fx_page();
}
static void leds(void)
{
    uint32_t bits = BUTTON(screen == GEN ? HOME : screen == KIT ? EDIT : FX_KEY) |
                    (frame_view.playing ? BUTTON(PLAY) : 0);
    uint32_t changed = bits ^ led_cache;
    for (unsigned key = 0; key < 14; ++key)
        if (changed & BUTTON(key)) fm1_led_set(key, (bits >> key) & 1U);
    led_cache = bits;
}
static void draw(void)
{
    frame_time = fm1_millis();
    if (notice && (int32_t)(frame_time - notice_until) >= 0) notice = NULL;
    groove_get_view(GEN_TRACK_808, 0, &frame_view);
    frame_step = gen_play.step;
    struct record now;
    record_fill(&now);
    frame_dirty = groove_project_dirty() || saved_record.magic != RECORD_MAGIC || !same_content(&now, &saved_record) ||
                  kits_dirty();
    if (screen == FX) groove_effects_get(frame_effects);
    if (screen == KIT)
        for (unsigned t = 0; t < GEN_KIT_TRACKS; ++t) groove_sends_get(t, frame_sends[t]);
    /* Merge new damage with unfinished bands. Input can replace a pending
     * frame; no stale queue of old encoder positions needs to be displayed. */
    paint_priority = 0;
    cache = &saved_cache;
    draw_page();
    leds();
}
/* Copies one KIT row's values from the engine. */
static void tone_copy(unsigned row)
{
    unsigned sound = gen_play.sound == GEN_SOUND_KIT, part, track = row_source(row, &part);
    if (groove_tone_copy(track, part, tones[sound][row]) >= 0) {
        tones_loaded[sound] |= 1U << row;
        tones_fresh[sound] |= 1U << row;
    }
}
/* The KIT table's values: rows not fresh are copied again, the selected row first and two rows
 * a pass at most. Each copy of a different part takes the audio gate; a fresh row takes nothing.
 * Entering KIT and a new project make every row stale; SAVE changes none. */
static void tones_refresh(void)
{
    unsigned sound = gen_play.sound == GEN_SOUND_KIT, rows = sound ? PARTS : ROWS_808,
             selected = sound ? kit_part : row_808;
    if (sound && !gen_play.kit) return;
    for (unsigned n = 0, copied = 0; n < rows && copied < 2; ++n) {
        unsigned r = (selected + n) % rows;
        if (!(tones_fresh[sound] & 1U << r) && !row_empty(r)) { tone_copy(r); ++copied; }
    }
}
static void paint_flush(void)
{
    uint32_t started = fm1_millis();
    paint_rendering = 1;
    cache = &band_cache;
    for (unsigned visited = 0; visited < PAINT_BANDS; ++visited) {
        int pending = fm1_screen_pending();
        if (pending) {
            if (pending < 0) saved_cache.shown_page = ~0U;
            break;
        }
        unsigned band = paint_next;
        /* Fresh knob/key feedback goes ahead of the rest of a page repaint.
         * Rotate within that set so continuous motion cannot starve its text. */
        if (paint_priority)
            for (unsigned i = 0; i < PAINT_BANDS; ++i) {
                unsigned candidate = (paint_next + i) % PAINT_BANDS;
                if (paint_priority & (1U << candidate)) { band = candidate; break; }
            }
        paint_next = (band + 1U) % PAINT_BANDS;
        unsigned left = paint_left[band], width = paint_right[band] - left;
        if (left >= paint_right[band]) continue;
        paint_top = band * PAINT_ROWS;
        paint_x = left;
        paint_end = left + width;
        memset(cache, 0xff, sizeof *cache);
        draw_page();
        /* Rasterize directly into the tightly packed DMA rectangle. */
        if (fm1_screen_submit(left, paint_top, width, PAINT_ROWS,
                            paint_pixels, width * PAINT_ROWS)) {
            saved_cache.shown_page = ~0U; /* Retry the whole page after a transport error. */
            break;
        }
        paint_left[band] = FM1_SCREEN_WIDTH;
        paint_right[band] = 0;
        paint_priority &= ~(1U << band);
        /* The DMA borrows paint_pixels. The next iteration/poll must observe
         * completion before composing another band into that same buffer. */
        if (fm1_millis() - started >= 4U) break;
    }
    paint_rendering = 0;
    cache = &saved_cache;
}

/* ---- Controls ---- */
/* White keys 1-8 play the kit's parts at velocity 100 on the sound that plays, the kit through
 * each part's track and slot with the same fallbacks as Generate, or the 808. */
static void play_part(unsigned part)
{
    unsigned track = GEN_TRACK_808, note = 128, velocity = 100;
    if (gen_play.kit) {
        unsigned slot = gen_play_slot(part_slots[part]);
        if (slot < GEN_SLOTS) { track = GEN_SLOT_TRACK[slot]; note = groove_pad_note(track, slot); }
    } else {
        note = groove_pad_note(GEN_TRACK_808, part_drums[part]);
        velocity = part_velocity_808[part];
    }
    if (note >= 128 || !post((uint8_t)(0x90U | groove_midi_input_channel(track)), (uint8_t)note, (uint8_t)velocity, 3))
        return;
    key_track[part] = (uint8_t)track;
    key_note[part] = (uint8_t)note;
}
static void release_part(unsigned part)
{
    if (key_note[part] == 0xff) return;
    if (post((uint8_t)(0x80U | groove_midi_input_channel(key_track[part])), key_note[part], 0, 3))
        key_note[part] = 0xff;
}
static const char *flash_error(int r)
{
    return notices[r == GROOVE_PROJECT_TUNING_SPACE ? N_SAMPLE_SPACE
                 : r == GROOVE_PROJECT_MEMORY       ? N_MEMORY
                 : r == GROOVE_PROJECT_INVALID      ? N_INVALID
                 : r == FM1_FLASH_BUSY              ? N_FLASH_BUSY
                 : r == FM1_FLASH_UNAVAILABLE       ? N_FLASH_NOT_READY
                                                    : N_FLASH_ERROR];
}
static void kit_keep_values(void);
/* SAVE keeps the project in its slot, the one the FM-1 opens at startup, then Generate's record,
 * then the kits' own values. Writing flash can hold the control task and drop the audio for a
 * moment, so SAVING reaches the panel first: its two bands go out, each DMA waited for, within
 * 40 ms at most. */
static void save(void)
{
    punch_pitch_neutral();      /* no shifted tune is ever saved */
    set_notice(notices[N_SAVING], fm1_millis(), 60000U);
    draw();
    uint32_t start = fm1_millis();
    paint_next = LINE_BOX / PAINT_ROWS;
    while ((paint_priority & 3U << (LINE_BOX / PAINT_ROWS)) && fm1_millis() - start < 30U) paint_flush();
    while (fm1_screen_pending() > 0 && fm1_millis() - start < 40U) {}
    int r = groove_project_save_slot(groove_project_slot());
    if (!r) r = record_write(0);
    if (!r) {
        kit_keep_values();
        r = kits_save();
    }
    /* SAVE's own revision is no new project: no layout, no pans, no keys cut. */
    layout_revision = groove_project_revision();
    gen_play_stalled();
    set_notice(r ? flash_error(r) : notices[N_SAVED], fm1_millis(), 2000U);
}
/* The install page's color set, by its number, or -1 to ask which one shows. It shows at once and is saved
 * by itself: nothing unsaved is saved with it. */
int groove_screen_palette(int set)
{
    if (!booted) return FM1_FLASH_BUSY;
    if (set >= 0) {
        if (set >= PALETTES) return GROOVE_PROJECT_INVALID;
        palette = (uint8_t)set;
        cache->shown_page = ~0U;
        int r = record_write(1);
        gen_play_stalled();
        if (r) return r;
    }
    return palette;
}
/* GLO or SEL twice within half a second: the first press arms it and says so, and the second answers 1. */
static __attribute__((noinline)) unsigned twice(unsigned button, unsigned armed, uint32_t pressed, uint32_t now)
{
    if (!(pressed & button)) return 0;
    if (twice_armed == button && now - twice_at < RESET_WINDOW_MS) { twice_armed = 0; return 1; }
    twice_armed = (uint8_t)button;
    twice_at = now;
    set_notice(notices[armed], now, RESET_WINDOW_MS);
    return 0;
}
static unsigned glo_twice(uint32_t pressed, uint32_t now) { return twice(BUTTON(GLO), N_RESET_ARMED, pressed, now); }
/* A groove drawn at random, any but this one. */
static __attribute__((noinline)) unsigned another_groove(uint32_t now)
{
    static uint32_t dice;
    dice = (dice + now) * 1664525U + 1013904223U;
    return ((unsigned)gen_play.value[GEN_PLAY_GROOVE] + 1U + (dice >> 8) % (GEN_GROOVES - 1U)) % GEN_GROOVES;
}
/* SEL twice, on any screen, starts Frank over (Worn PK, 2026-12-30): another groove, with every take,
 * density, mute, Feel, Timing and punch-in K3 and K4 as on a new FM-1. The kits and their values, the
 * tempo, the shared effects, the clock and the colors stay. Nothing is written until SAVE, so there is no
 * undo, and GLO's undo of the effects goes, since it would bring back what this cleared. */
static __attribute__((cold, noinline)) void start_over(uint32_t now)
{
    gen_play_begin(NULL, another_groove(now));
    punch_knobs_put(&PUNCH_KNOBS_DEFAULT);
    knobs_kept_ready = 0;
    set_notice(notices[N_OVER], now, 2500U);
}
/* GLO twice on GENERATE or FX puts every punch-in effect's K3 and K4 back to its default (Worn PK,
 * 2026-11-01, of the wet amounts: "keep it the same as resetting the Reverb and Delay", which GLO
 * twice on KIT resets with the rest of the kit; K3's choices joined them in 1.3 beta 5, a builder's call).
 * What it replaced is kept, so GLO twice again puts that back, until K3 or K4 turns for an effect.
 * Nothing is written until SAVE. */
static void wet_reset(uint32_t now)
{
    struct punch_knobs was;
    unsigned undo = knobs_kept_ready;
    punch_knobs_get(&was);
    punch_knobs_put(undo ? &knobs_kept : &PUNCH_KNOBS_DEFAULT);
    knobs_kept = was;
    knobs_kept_ready = !undo;
    set_notice(notices[undo ? N_RESET_UNDONE : N_RESET_WET], now, 2500U);
}
static void gen_controls(const struct fm1_controls *c, uint32_t pressed, uint32_t key_down, uint32_t now)
{
    /* PRESETS groove, ALGORITHM Feel, SELECT BPM, K1-K4 the four drums' Takes or, after OCT+,
     * their Densities, named in full on the notice line while they turn ("SNARE TAKE 3",
     * "GHOSTS AS PLAYED": a density's own word says what it is, and with "DENSITY" the longest
     * would run past the line's 22 characters); the keys labeled OP1-OP4 mute them. GLO twice
     * resets the punch-in effects' K3 and K4. */
    if (pressed & (BUTTON(OCT_DOWN) | BUTTON(OCT_UP))) gen_bank = !!(pressed & BUTTON(OCT_UP));
    if (glo_twice(pressed, now)) wet_reset(now);
    /* ENV and LFO, side by side, jump 10 grooves back and on (a builder's call). */
    gen_play_edit(GEN_PLAY_GROOVE, c->encoders[6] + 10 * (!!(pressed & BUTTON(LFO)) - !!(pressed & BUTTON(ENV))));
    /* ARP jolts to another groove, any but this one, as Jolt does on the OP-1 Field (a builder's call). */
    if (pressed & BUTTON(ARP)) gen_play_edit(GEN_PLAY_GROOVE, (int)another_groove(now) - gen_play.value[GEN_PLAY_GROOVE]);
    gen_play_edit(GEN_PLAY_FEEL, c->encoders[1]);
    if (c->encoders[0]) {
        groove_tempo_edit(fm_encoder_delta(0, c->encoders[0]));
        if (groove_clock_mode() == GROOVE_CLOCK_MIDI) set_notice(notices[N_CLOCK_BPM], now, 2000U);
    }
    for (unsigned d = 0; d < GEN_DRUMS; ++d) {
        if (c->encoders[2 + d]) {
            unsigned control = (gen_bank ? GEN_PLAY_DENSITY : GEN_PLAY_TAKE) + d;
            gen_play_edit(control, c->encoders[2 + d]);
            int v = gen_play.value[control];
            char *at = put(put_upper(knob_notice, GEN_DRUM_NAME[d]), gen_bank ? " " : " TAKE ");
            if (gen_bank) put_upper(at, GEN_DENS_NAME[v]);
            else if (v) put_number(at, v);
            else put(at, "ORIGINAL");
            set_notice(knob_notice, now, 1500U);
        }
        if (key_down & BUTTON(edit_keys[d])) gen_play_edit(GEN_PLAY_MUTE + d, 1);
    }
}
/* Selecting an empty kit part says what its key plays instead. */
static void empty_notice(unsigned part, uint32_t now)
{
    if (gen_play.sound != GEN_SOUND_KIT || !gen_play.kit || !row_empty(part)) return;
    unsigned slot = gen_play_slot(part_slots[part]);
    const char *instead = NULL;
    for (unsigned p = 0; p < PARTS; ++p)
        if (slot < GEN_SLOTS && part_slots[p] == slot) instead = part_names[p];
    if (instead) put(put(knob_notice, "EMPTY: PLAYS "), instead);
    set_notice(instead ? knob_notice : notices[N_EMPTY_SLOT], now, 2000U);
}
/* A parameter's default, but the closed and open hat in choke group 1, as the sampler starts them. */
static unsigned reset_value(unsigned kit, unsigned part, const fm1_param_t *d)
{
    return kit && !strcmp(d->name, "Choke") && (part == GEN_SLOT_CLOSED_HAT || part == GEN_SLOT_OPEN_HAT) ? 1 : d->def;
}
/* GLO twice within half a second on KIT puts the sound it shows back to its defaults (Worn PK,
 * 2026-10-24): on the kit, each part's six sampler values and its four tracks' pans, sends and
 * volume; on the 808, every drum's values and its kit controls, and its track's sends and volume.
 * What it replaced is kept, so GLO twice again puts that back, until a kit value is edited, the
 * other sound is reset or a project loads. Nothing is written until SAVE. */
static void kit_reset(uint32_t now)
{
    punch_pitch_neutral();
    unsigned kit = gen_play.sound == GEN_SOUND_KIT, undo = kept.ready && kept.sound == gen_play.sound, whole = 1;
    for (unsigned i = 0; i < (kit ? PARTS : RESET_PARTS); ++i) {
        unsigned part = kit ? part_slots[i] : i, track = kit ? GEN_SLOT_TRACK[part] : GEN_TRACK_808;
        uint8_t was[GROOVE_TONE_PARAMS] = {0};
        /* An 808 tom, rim or clap's Sound picks which of two variants its other values belong
         * to, so Sound goes first and the rest are read again after it. The variant not chosen
         * is neither reset nor restored; no page here can choose it. */
        for (unsigned pass = 0; pass < 2; ++pass) {
            uint8_t values[GROOVE_TONE_PARAMS] = {0};
            int count = groove_tone_copy(track, part, values);
            if (!pass) memcpy(was, values, sizeof was);
            if (count < 0) whole = 0;       /* no source to read: nothing to put back */
            for (int p = 0; p < count; ++p) {
                const fm1_param_t *d = groove_tone_parameter(track, part, (unsigned)p);
                unsigned sound = !strcmp(d->name, "Sound");
                if (sound != (pass == 0)) continue;     /* Sound on the first pass, the rest on the second */
                unsigned want = undo ? kept.tone[i][p] : reset_value(kit, part, d);
                if (want != values[p]) groove_tone_edit(track, part, (unsigned)p, (int)want - (int)values[p]);
            }
        }
        if (!undo) memcpy(kept.tone[i], was, sizeof was);
    }
    for (unsigned t = 0; t < (kit ? GEN_KIT_TRACKS : 1); ++t) {
        unsigned track = kit ? t : GEN_TRACK_808;
        uint8_t sends[2];
        struct groove_view v = {0};
        groove_sends_get(track, sends);
        groove_get_view(track, 0, &v);
        for (unsigned s = 0; s < 2; ++s) {
            unsigned want = undo ? kept.sends[t][s] : 0;
            if (want != sends[s]) groove_sends_edit(track, s, (int)want - (int)sends[s]);
        }
        unsigned volume = undo ? kept.volume[t] : DEFAULT_VOLUME;
        if (volume != v.volume) groove_control_edit(track, 0, (int)volume - (int)v.volume, 0);
        if (kit) {
            unsigned pan = undo ? kept.pan[t] : 64;
            if (!undo) kept.pan[t] = pans[t];
            pans[t] = (uint8_t)pan;
            send_pan(t);
        }
        if (!undo) { memcpy(kept.sends[t], sends, 2); kept.volume[t] = v.volume; }
    }
    kept.sound = (uint8_t)gen_play.sound;
    kept.ready = !undo && whole;
    tones_fresh[kit] = 0;
    set_notice(notices[undo ? N_RESET_UNDONE : kit ? N_RESET_KIT : N_RESET_808], now, 2500U);
}

/* Each kit keeps its own KIT values (Worn PK, 2026-10-24): what GLO's reset covers on the kit, its
 * eight slots' sampler values and its four tracks' sends, volume and pan. The engine holds one
 * kit's at a time, the applied kit's; a switch keeps those and puts the next kit's in, or the
 * defaults for a kit with none kept. SAVE keeps them too, so they're written beside the project. */
_Static_assert(KIT_SLOTS == GEN_SLOTS && KIT_TRACKS == GEN_KIT_TRACKS && KIT_TONES == SAMPLE_DRUM_PARAMS,
               "kits.h holds what the kit's slots and tracks have");
static uint32_t applied;            /* the kit whose values the engine holds; 0 until a bank says */
static unsigned bank_seen, kits_settled;
static unsigned kit_capture(struct kit_values *v)
{
    memset(v, 0, sizeof *v);
    v->id = applied;
    for (unsigned s = 0; s < GEN_SLOTS; ++s) {
        uint8_t values[GROOVE_TONE_PARAMS] = {0};
        if (groove_tone_copy(GEN_SLOT_TRACK[s], s, values) < 0) return 0;
        memcpy(v->tone[s], values, KIT_TONES);
    }
    for (unsigned t = 0; t < GEN_KIT_TRACKS; ++t) {
        struct groove_view view = {0};
        groove_sends_get(t, v->sends[t]);
        groove_get_view(t, 0, &view);
        v->volume[t] = (uint8_t)view.volume;
        v->pan[t] = pans[t];
    }
    return 1;
}
static void kit_keep_values(void)
{
    punch_pitch_neutral();      /* a kit's kept values never hold a shifted tune */
    struct kit_values v;
    uint32_t present[GROOVE_SAMPLE_KITS];
    unsigned n = groove_samples_kits();
    for (unsigned k = 0; k < n; ++k) present[k] = groove_samples_kit_id(k);
    if (applied && kit_capture(&v)) kits_keep(&v, present, n);
}
static void kit_apply(const struct kit_values *v)
{
    punch_pitch_neutral();
    for (unsigned s = 0; s < GEN_SLOTS; ++s) {
        unsigned track = GEN_SLOT_TRACK[s];
        uint8_t values[GROOVE_TONE_PARAMS] = {0};
        int count = groove_tone_copy(track, s, values);
        for (int p = 0; p < count && p < KIT_TONES; ++p) {
            unsigned want = v ? v->tone[s][p] : reset_value(1, s, groove_tone_parameter(track, s, (unsigned)p));
            if (want != values[p]) groove_tone_edit(track, s, (unsigned)p, (int)want - (int)values[p]);
        }
    }
    for (unsigned t = 0; t < GEN_KIT_TRACKS; ++t) {
        uint8_t sends[2];
        struct groove_view view = {0};
        groove_sends_get(t, sends);
        groove_get_view(t, 0, &view);
        for (unsigned s = 0; s < 2; ++s) {
            unsigned want = v ? v->sends[t][s] : 0;
            if (want != sends[s]) groove_sends_edit(t, s, (int)want - (int)sends[s]);
        }
        unsigned volume = v ? v->volume[t] : DEFAULT_VOLUME;
        if (volume != view.volume) groove_control_edit(t, 0, (int)volume - (int)view.volume, 0);
        pans[t] = v ? v->pan[t] : 64;
        send_pan(t);
    }
}
/* The slots play kit k, with v, or with the values the engine holds when v is NULL and carry is
 * set, else the defaults. A change of the kit's values ends a kit reset's undo, since the values
 * it would put back were another kit's; an 808 reset's undo stays. */
static void kit_take(unsigned k, const struct kit_values *v, unsigned carry)
{
    if (groove_samples_select(k)) return;
    applied = groove_samples_kit_id(k);
    if (v || !carry) kit_apply(v);
    kits_choose(applied);
    if (kept.sound == GEN_SOUND_KIT) kept.ready = 0;
    tones_fresh[1] = 0;
}
static void kit_switch(unsigned k)
{
    if (k == groove_samples_kit() && applied == groove_samples_kit_id(k)) return;
    kit_keep_values();
    kit_take(k, kits_find(groove_samples_kit_id(k)), 0);
}
/* A bank loaded anew, at boot or after the page writes one: the kit whose values the engine holds
 * plays on, wherever it now sits. Gone from the bank, its values are kept, and the first kit plays
 * with its own, or with those same values when it has none kept, as when the kit that played was
 * rewritten with a change. With nothing kept yet, which is a first boot or the first after an
 * update, the values the engine holds are the first kit's.
 * At boot the values SAVE kept beside the project win over the project's own: a SAVE whose kits'
 * write failed, a project saved some other way or a power cut between the writes leaves the
 * project holding another kit's. */
static void kits_follow(void)
{
    if (groove_samples_status() != 2 || groove_samples_revision() == bank_seen) return;
    bank_seen = groove_samples_revision();
    unsigned n = groove_samples_kits(), k = 0, booting = !kits_settled;
    if (!applied) applied = groove_samples_kit_id(0);
    const struct kit_values *saved = booting ? kits_find(applied) : NULL;
    while (k < n && groove_samples_kit_id(k) != applied) ++k;
    if (k == n) {
        if (!saved) kit_keep_values();
        kit_take(0, kits_find(groove_samples_kit_id(0)), 1);
    } else {
        if (k != groove_samples_kit() && !groove_samples_select(k)) tones_fresh[1] = 0;
        if (saved) kit_take(k, saved, 0);
        kits_choose(applied);
    }
    if (booting) kits_settle();
    kits_settled = 1;
}
static void kit_controls(const struct fm1_controls *c, uint32_t pressed, uint32_t now)
{
    /* PRESETS the sound, SELECT the part, K1-K4 its Tune, Level, Length (Decay on the 808) and
     * Pan, or after OCT+ its sends and, on the kit, its choke group. GLO twice resets. */
    if (pressed & (BUTTON(OCT_DOWN) | BUTTON(OCT_UP))) kit_bank = !!(pressed & BUTTON(OCT_UP));
    if (!(gen_play.sound == GEN_SOUND_KIT && !gen_play.kit) && glo_twice(pressed, now)) kit_reset(now);
    if (c->encoders[6]) {
        /* Through the kits in the bank's order, then the 808, a stop a detent, without wrapping. */
        sound_pending = 0;
        unsigned n = kit_count();
        int at = gen_play.sound == GEN_SOUND_808 ? (int)n : (int)groove_samples_kit();
        at = clamp(at + c->encoders[6], 0, (int)n);
        if (at == (int)n) {
            gen_play.sound = GEN_SOUND_808;
        } else {
            if (groove_samples_kits()) kit_switch((unsigned)at);
            gen_play.sound = GEN_SOUND_KIT;
        }
        tones_refresh();
    }
    unsigned kit = gen_play.sound == GEN_SOUND_KIT;
    if (kit && c->encoders[0]) {
        unsigned before = kit_part;
        kit_part = (unsigned)clamp((int)kit_part + c->encoders[0], 0, PARTS - 1);
        if (kit_part != before) empty_notice(kit_part, now);
    } else if (!kit) row_808 = (unsigned)clamp((int)row_808 + c->encoders[0], 0, ROWS_808 - 1);
    if (kit && !gen_play.kit) return;
    unsigned row = kit ? kit_part : row_808, part, track = row_source(row, &part);
    for (unsigned k = 0; k < 4; ++k) {
        const struct column *col = &columns[kit][kit_bank][k];
        int delta = c->encoders[2 + k];
        if (!delta || !col->knob) continue;
        if (row_empty(row)) { empty_notice(row, now); continue; }
        kept.ready = 0;     /* an edit ends the reset's undo */
        if (col->kind == PAN) {
            pans[track] = (uint8_t)clamp(pans[track] + fm_encoder_delta(2 + k, (int16_t)delta), 0, 127);
            send_pan(track);
        } else if (col->kind == REVERB || col->kind == DELAY)
            groove_sends_edit(track, col->kind == DELAY, delta);
        else {
            unsigned i = parameter(track, part, col->name);
            const fm1_param_t *p = groove_tone_parameter(track, part, i);
            if (p) groove_tone_edit(track, part, i, p->max > 15 ? fm_encoder_delta(2 + k, (int16_t)delta) : delta);
            tone_copy(row);     /* the new value straight away: no row and part shares it */
        }
    }
}
static void fx_controls(const struct fm1_controls *c, uint32_t pressed, uint32_t now)
{
    /* K1-K4 reverb time, delay time, feedback and return; SELECT delay sync; ALGORITHM the clock,
     * which stops playback as the engine does; PRESETS Generate's Timing. GLO twice resets the
     * punch-in effects' wet amounts, as on GENERATE. */
    if (glo_twice(pressed, now)) wet_reset(now);
    for (unsigned i = 0; i < 4; ++i) groove_effects_edit(i, c->encoders[2 + i]);
    groove_effects_edit(4, c->encoders[0]);
    if (c->encoders[1]) groove_settings_clock(c->encoders[1] > 0 ? GROOVE_CLOCK_MIDI : GROOVE_CLOCK_INTERNAL);
    gen_play_edit(GEN_PLAY_TIMING, fm_encoder_delta(6, c->encoders[6]));
}
static void apply_controls(struct fm1_controls *c, uint32_t now)
{
    uint32_t pressed = c->buttons & ~previous_buttons;
    uint32_t key_down = c->keys & ~previous_keys & ~blocked_keys;
    /* The punch-in effects' keys, #1 to #15, on every screen (Worn PK, 2026-10-27). */
    punch_keys(key_down & PUNCH_KEYS, ~c->keys & previous_keys & PUNCH_KEYS);
    unsigned old_screen = screen;
    previous_buttons = c->buttons;
    previous_keys = c->keys;
    blocked_keys &= c->keys;
    if (pressed || encoder_active(c->encoders)) notice = NULL;
    /* GLO or SEL twice means two presses in a row: anything between them disarms the first. */
    if ((pressed & ~twice_armed) || key_down || encoder_active(c->encoders)) twice_armed = 0;
    /* While an effect's key is down, K4 sets how much of it plays and K3 its option, and neither does
     * anything else; the other knobs keep their jobs (Worn PK, 2026-11-01: "assign a knob to dial in
     * Wet signal", then "let's just stick with KNOB4", then "make K4 the wet and K3 options for all
     * FX"). They go to the effect whose key was pressed last (punch.h), and the notice line names it.
     * A twist still turning as the key comes up is spent until its knob has rested 150 ms, as the
     * intro's is, so its last detents never move what the knob does on the screen. Any turn of these
     * ends GLO's undo of the effects' reset. */
    for (unsigned k = 0; k < 2; ++k) {
        unsigned at = K3_KNOB + k;
        if (c->encoders[at]) {
            if ((k ? punch_k4_turn : punch_k3_turn)(c->encoders[at], knob_notice)) {
                set_notice(knob_notice, now, 1500U);
                knob_turning[k] = 1;
                knobs_kept_ready = 0;
            }
            if (knob_turning[k]) { c->encoders[at] = 0; knob_rest_at[k] = now; }
        } else if (knob_turning[k] && now - knob_rest_at[k] >= 150U) knob_turning[k] = 0;
    }
    /* A lost MIDI message, or a Bluetooth link that dropped, resets every note; keys held then
     * stay silent until they are released. */
    if (retry_reset) {
        blocked_keys = c->keys;
        if (!post(0xff, 0, 0, 1)) return;
        retry_reset = 0;
        memset(key_note, 0xff, sizeof key_note);
        key_down = 0;
    }
    if (pressed & BUTTON(HOME)) screen = GEN;
    else if (pressed & BUTTON(EDIT)) screen = KIT;
    else if (pressed & BUTTON(FX_KEY)) screen = FX;
    if (screen != old_screen) {     /* a new screen ends what the keys held, as M-VAVE's pages did */
        release_parts();
        key_down = 0;
    }
    if (pressed & BUTTON(SEQ)) groove_screen_tap(now);
    if (pressed & BUTTON(PLAY)) {
        struct groove_view view = {0};
        groove_get_view(GEN_TRACK_808, 0, &view);
        /* MIDI Start, not Continue: the loop plays from its 1, not from where it stopped (Worn PK,
         * 2026-10-24). With clock out on and the clock internal, the Live 3 gets Start and song
         * position 0 too. */
        if (!post(view.playing ? 0xfc : 0xfa, 0, 0, 1)) return;
    }
    if (twice(BUTTON(SCL), N_OVER_ARMED, pressed, now)) start_over(now);
    if (screen == GEN) gen_controls(c, pressed, key_down, now);
    else if (screen == KIT) kit_controls(c, pressed, now);
    else fx_controls(c, pressed, now);
    for (unsigned part = 0; part < PARTS; ++part) {
        uint32_t bit = BUTTON(white_keys[part]);
        if (!(c->keys & bit)) release_part(part);
        if (!(key_down & bit)) continue;
        if (screen == KIT && gen_play.sound == GEN_SOUND_KIT) { kit_part = part; empty_notice(part, now); }
        else if (screen == KIT && part_rows_808[part] != NO_ROW) row_808 = part_rows_808[part];
        release_part(part);
        play_part(part);
    }
    if (pressed & BUTTON(SAVE)) save();
}
void groove_screen_tap(uint32_t now)
{
    int bpm = groove_tempo_tap(now);
    set_notice(notices[bpm < 0 ? N_TAP_EXTERNAL : bpm ? N_TAP_APPLIED : N_TAP_AGAIN], now, 1500U);
}
/* sdk/Build.ps1's required list (lines 79-85) needs these five Bluetooth functions linked, and only
 * M-VAVE's Bluetooth page called them, so --gc-sections would drop them. Reading this table keeps
 * them in; nothing calls through it. */
static const volatile struct {
    int (*scan)(void), (*connect)(unsigned), (*disconnect)(void);
    int (*device)(unsigned, struct fm1_ble_device *);
    void (*radio)(struct fm1_bluetooth_status *);
} bluetooth_kept = {fm1_ble_scan, fm1_ble_connect, fm1_ble_disconnect, fm1_ble_get_device, fm1_bluetooth_get_status};
void groove_screen_init(void)
{
    (void)bluetooth_kept.scan; /* not dead code: the build fails without it */
    lt = &lt_text;
    screen = GEN;
    gen_bank = kit_bank = kit_part = row_808 = booted = sound_pending = 0;
    notice = NULL;
    previous_buttons = previous_keys = blocked_keys = retry_reset = 0;
    ble_was_linked = 0;
    struct fm1_engine_stats health;
    fm1_engine_stats_read(&health);
    health_output = groove_midi_dropped();
    health_at = fm1_millis(); health_underruns = health.underruns; health_dropped = health.midi_dropped;
    struct fm1_audio_stats dma;
    fm1_audio_stats_read(&dma);
    health_dma = dma.overruns; health_adapted = 0;
    layout_tried = layout_failed = pan_pending = 0;
    applied = 0;
    bank_seen = kits_settled = 0;
    kept.ready = 0;
    twice_armed = knob_turning[0] = knob_turning[1] = knobs_kept_ready = 0;
    tones_loaded[0] = tones_loaded[1] = tones_fresh[0] = tones_fresh[1] = 0;
    cache->shown_page = ~0U;
    led_cache = 0;
    memset(key_note, 0xff, sizeof key_note);
    memset(paint_left, FM1_SCREEN_WIDTH, sizeof paint_left);
    memset(paint_right, 0, sizeof paint_right);
    paint_next = paint_rendering = paint_priority = 0;
    memset(encoder_direction, 0, sizeof encoder_direction);
    memset(encoder_speed, 0, sizeof encoder_speed);
    fm1_controls_init();
    for (unsigned key = 0; key < 41; ++key) fm1_led_set(key, 0);
    punch_reset();
    fm1_screen_init();
    frame_ms = intro_at = fm1_millis();
    intro = 1;
    quiet = 0;
}
/* The first passes: Generate starts from its newest record, or without one from a random groove,
 * the kit if a bank is ready by the time the bank is checked, and centered pans. */
static void boot(const struct fm1_controls *c, uint32_t now)
{
    struct record stored[RECORD_COPIES];
    int newest = -1, e = bank_overlaps();
    if (!e) e = records(stored, &newest);
    if (e == FM1_FLASH_BUSY || kits_boot() == FM1_FLASH_BUSY) return;
    applied = kits_chosen();
    booted = 1;
    palette = START_SET;
    if (!e && newest >= 0) {
        const struct record *r = &stored[newest];
        palette = (uint8_t)(r->color - COLOR_MARK);
        saved_record = *r;
    }
    if (!e && newest >= 0 && saved_record.sound != NO_SETTINGS) {
        const struct record *r = &saved_record;
        memcpy(pans, r->pan, sizeof pans);
        struct punch_knobs k;
        knobs_from(r, &k);
        punch_knobs_put(&k);
        gen_play.sound = r->sound;
        int values[GEN_PLAY_CONTROLS];
        for (unsigned i = 0; i < GEN_PLAY_CONTROLS; ++i) values[i] = r->value[i];
        gen_play_begin(values, 0);
        return;
    }
    memset(&saved_record, 0, sizeof saved_record);
    memset(pans, 64, sizeof pans);
    gen_play.sound = GEN_SOUND_KIT;
    sound_pending = 1;
    uint32_t seed = now ^ (uint32_t)c->knob << 10 ^ (uint32_t)c->battery << 20;
    seed ^= seed >> 15; seed *= 0x2c1b3c6dU; seed ^= seed >> 12;
    gen_play_begin(NULL, seed);
}
void groove_screen_control(void)
{
    struct fm1_controls controls;
    fm1_controls_read(&controls);
    uint32_t now = fm1_millis();
    if (!booted) boot(&controls, now);
    if (sound_pending && groove_samples_status() != 1) {
        gen_play.sound = groove_samples_status() == 2 ? GEN_SOUND_KIT : GEN_SOUND_808;
        sound_pending = 0;
    }
    if (booted) kits_follow();
    /* Check the layout on the first pass, whenever a project arrives, and whenever a role or
     * source has moved; after an attempt that couldn't finish (memory), at most once a second. */
    if ((layout_revision != groove_project_revision() || !layout_tried || !layout_ok()) &&
        (!layout_failed || now - layout_ms >= 1000U)) {
        layout_revision = groove_project_revision();
        layout_tried = 1;
        layout_ms = now;
        layout();
        layout_failed = !layout_ok();
    }
    if (pan_pending)
        for (unsigned t = 0; t < GEN_KIT_TRACKS; ++t)
            if (pan_pending & 1U << t) send_pan(t);
    gen_play_poll();
    if (screen == KIT) tones_refresh();
    unsigned master_changed = groove_master_update(controls.knob);
    if (master_changed && (!notice || notice == master_notice || (int32_t)(now - notice_until) >= 0)) {
        unsigned level = fm1_engine_output_level();
        if (level) {
            memcpy(master_notice, "MASTER ", 7);
            decimal(master_notice + 7, (int)((level * 100U + 63U) / 127U), 1);
            memcpy(master_notice + strlen(master_notice), " / 100", sizeof " / 100");
        }
        else memcpy(master_notice, "MASTER MUTED", sizeof "MASTER MUTED");
        set_notice(master_notice, now, 1200U);
    }
    if (now - health_at >= 500U) {
        struct fm1_engine_stats health;
        fm1_engine_stats_read(&health);
        struct fm1_render_stats audio;
        groove_audio_stats(&audio);
        struct fm1_audio_stats dma;
        fm1_audio_stats_read(&dma);
        unsigned adapted = audio.adapted;
        if (health.underruns != health_underruns || dma.overruns != health_dma)
            set_notice(notices[N_OVERLOAD], now, 2500U);
        else if (health.midi_dropped != health_dropped)
            set_notice(notices[N_MIDI_FULL], now, 2500U);
        else if (groove_midi_dropped() != health_output)
            set_notice(notices[N_MIDI_OUT_FULL], now, 2500U);
        else if (adapted > health_adapted)
            set_notice(notices[N_CPU_GUARD], now, 2500U);
        health_output = groove_midi_dropped();
        health_adapted = adapted;
        health_dma = dma.overruns;
        health_at = now; health_underruns = health.underruns; health_dropped = health.midi_dropped;
    }
    /* A knob turned to end the intro keeps turning over the next passes. Those detents are spent
     * too, until the knobs have rested 150 ms. */
    if (quiet) {
        if (encoder_active(controls.encoders)) {
            quiet_at = now;
            memset(controls.encoders, 0, sizeof controls.encoders);
        } else if (now - quiet_at >= 150U) quiet = 0;
    }
    unsigned input_changed = master_changed || controls.buttons != previous_buttons || controls.keys != previous_keys ||
                             encoder_active(controls.encoders);
    /* The intro gives way to GENERATE at its end, or at once to a button, key or knob, which does
     * nothing else, or to the transport starting. The master knob leaves it running. It draws on
     * every pass, so each beat shows when it falls. */
    unsigned intro_shown = intro, skipped = 0;
    if (intro) {
        struct groove_view v = {0};
        groove_get_view(GEN_TRACK_808, 0, &v);
        skipped = controls.buttons || controls.keys || encoder_active(controls.encoders);
        if (encoder_active(controls.encoders)) { quiet = 1; quiet_at = now; }
        if (skipped || v.playing || now - intro_at >= INTRO_END) intro = 0;
    }
    struct fm1_ble_status ble = {0};
    fm1_ble_get_status(&ble);
    unsigned linked = ble.state == FM1_BLE_CONNECTED || ble.state == FM1_BLE_READY ||
                      ble.state == FM1_BLE_DISCOVERING;
    if (ble_was_linked && !linked)
        retry_reset = 1;
    ble_was_linked = linked;
    unsigned old_screen = screen;
    /* A selector knob starts a new context, which drops the acceleration of a continuous one. */
    const int16_t *e = controls.encoders;
    unsigned selector = screen == GEN ? e[6] != 0 : screen == KIT ? e[0] || e[6] : e[0] || e[1];
    read_encoders(&controls, now, controls.buttons != previous_buttons || selector);
    if (skipped) {      /* the skipping press is spent: buttons and keys held then act only when pressed again */
        previous_buttons = controls.buttons;
        previous_keys = controls.keys;
    } else apply_controls(&controls, now);
    if (punch_poll(now)) set_notice(notices[N_PITCH_KIT], now, 2000U);
    /* The pitch keys moved the kit's tune: the KIT table reads it again, so its TUNE column shows the
     * shift while they're on and the tune once they're off (Worn PK's settled item 1). */
    if (punch_tune_moves() != tune_moves_seen) { tune_moves_seen = punch_tune_moves(); tones_fresh[1] = 0; }
    if (screen == KIT && old_screen != KIT) {     /* stale, and the selected row fresh before it draws */
        tones_fresh[0] = tones_fresh[1] = 0;
        tones_refresh();
    }
    /* Input changes do not wait for the animation timer. LCD work is bounded
     * separately and continues on later polls, even between animation frames. */
    if (intro_shown || now - frame_ms >= 33U || screen != old_screen || input_changed || saved_cache.shown_page == ~0U) {
        frame_ms = now;
        draw();
    }
    paint_flush();
    gen_play_poll(); /* again after the paint, which sends at most one band a pass */
}

void groove_screen_mmc(unsigned command)
{
    /* MMC stop and pause stop, play, deferred play and record strobe play; nothing records. */
    unsigned transport = command == 1 || command == 9 ? 0xfc :
                         command == 2 || command == 3 || command == 6 ? 0xfb : 0;
    if (transport) (void)post((uint8_t)transport, 0, 0, 1);
}
#ifdef FM1_HOST_TEST
/* The browser simulator (web/engine/Simulator.c, sdk/Simulator.js) still links M-VAVE's page
 * shortcuts. GENERATE, KIT and FX answer to the old numbers of the home, sound edit and FX pages;
 * the rest are small stubs. */
static const uint8_t web_pages[3] = {0, 5, 10};
unsigned groove_screen_preset_position(void) { return groove_project_slot(); }
int groove_screen_open(unsigned target)
{
    for (unsigned s = 0; s < 3; ++s)
        if (target == web_pages[s]) {
            screen = s;
            intro = 0;
            cache->shown_page = ~0U;
            return 0;
        }
    return -1;
}
unsigned groove_screen_web_context(void)
{
    unsigned context[] = {screen, gen_bank, kit_bank, kit_part, row_808, gen_play.sound};
    return signature(2166136261U, context, sizeof context);
}
unsigned groove_screen_web_mask(void)
{
    unsigned mask = 0;
    for (unsigned i = 0; i < 4; ++i)
        if (web_knobs[i][0][0] && web_knobs[i][1][0] && strcmp(web_knobs[i][1], "--")) mask |= 1U << i;
    return mask;
}
static const int32_t web_none[1];
const void *groove_screen_web_targets(void) { return web_none; }
unsigned groove_screen_web_target_count(void) { return 0; }
int groove_screen_web_adjust(unsigned context, unsigned action, unsigned index, unsigned owner, int delta)
{
    (void)owner;
    if (context != groove_screen_web_context()) return 0;
    if (!delta || delta < -127 || delta > 127 || action || index >= 4 ||
        !(groove_screen_web_mask() & (1U << index))) return -1;
    return (int)index + 3; /* Encoder index + 1. */
}
const char *groove_screen_web_knobs(void) { return &web_knobs[0][0][0]; }
unsigned groove_screen_web_first(void) { return 0; }
int groove_screen_web_step(unsigned step, unsigned toggle) { (void)step; (void)toggle; return -1; }
/* Read-only panel state for the browser simulator. */
void groove_screen_snapshot(uint8_t state[8])
{
    memset(state, 0, 8);
    state[1] = web_pages[screen];
    state[7] = 24;          /* octave 0 */
}
/* tools/screens: shows fixed notice i (-1 past the last), and counts strings drawn past their box. */
int groove_screen_web_notice(unsigned i)
{
    if (i >= NOTICES) return -1;
    set_notice(notices[i], fm1_millis(), 60000U);
    return 0;
}
/* tools/screens: the notice line's text, or "" with none showing. */
const char *groove_screen_web_notice_text(void) { return notice ? notice : ""; }
unsigned groove_screen_web_fit(const char **last, unsigned i)
{
    *last = i < 8 && i < fit_failures ? fit_last[i] : "";
    return fit_failures;
}
#endif
