/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception */
/* Punch-in effects: see punch.h. The audio half is tools/punchin/dsp.js in fixed point: samples
 * are the engine's Q23, the buffers hold their top 16 bits, and coefficients are Q30. It copies no
 * struct and divides nothing, since either could call into flash (memcpy, a divide helper) while
 * flash is being written. */
#include "punch.h"
#include "punch_tables.h"
#include "instrument.h"
#include "generate/gen_play.h"
#include <string.h>

#ifdef FM1_HOST_TEST
#define FENCE() __asm__ volatile("" ::: "memory")
#else
#define FENCE() __asm__ volatile("csync" ::: "memory")
#endif
/* Between stores of zeros in the audio half, so the compiler can never merge them into a memset,
 * which is in flash. */
#define APART() __asm__ volatile("" ::: "memory")

#define BIT(e) (1U << (e))
#define LOOPS (BIT(PUNCH_LOOP8) | BIT(PUNCH_TAPE))
#define LINES (BIT(PUNCH_ECHO) | BIT(PUNCH_DELAY))
#define TONES (BIT(PUNCH_LP) | BIT(PUNCH_HP) | BIT(PUNCH_CRUSH) | BIT(PUNCH_CASSETTE) | BIT(PUNCH_PHASER) | LINES)
#define PITCH (BIT(PUNCH_PDOWN) | BIT(PUNCH_PUP))
#define BUILT(mask) ((PUNCH_ENABLED & (mask)) != 0)
/* A buffer whose effects this build leaves out keeps a token 64 entries, and its code is left out. */
/* The loop effects' buffer is 8-bit (to8), Worn PK's call of 2026-11-01: 24,576 stereo frames (48 KB,
 * 557 ms: a 1/8 from 54 BPM, 2 bars of the stop from 72). Loop 1/16, which shared it until Spin took
 * #5 in 1.3 beta 4, would fit in half. Spin's own: a 1/64 of mono at 8 bits, 4 KB (from 41 BPM), and
 * a 32-sample line for the far ear. */
enum { RING = BUILT(LOOPS) ? 24576 : 64,
       SPIN_BUF = BUILT(BIT(PUNCH_SPIN)) ? 4096 : 64, SPIN_LINE = 32, SPIN_TIMES = 4,
       TAPE = 2 * RING,         /* the same buffer as the tape stop's mono samples at 22.05 kHz */
       SPARE = 64, LINE = BUILT(LINES) ? 16384 : 64, WOW = BUILT(BIT(PUNCH_CASSETTE)) ? 1024 : 64,
       TPQ = 960, STEP = 240, BAR = 3840, SEMIS = 12,
       FADE = 32, RAMP = 64, LINE_TAIL = 10 * 44100 };
/* The wet amounts the audio half glides: the tone effects', then Spin's and the loop effect's. */
enum { T_CRUSH, T_CASSETTE, T_LP, T_HP, T_PHASER, T_ECHO, T_DELAY, T_COUNT, W_SPIN = T_COUNT, W_LOOP, W_COUNT };
/* The line's kinds: Echo's clean repeats, then Delay's characters in K3's order. */
enum { L_ECHO, L_TAPE, L_DUB, L_PING, L_LOFI };
_Static_assert(FM1_BLOCK_FRAMES == 128 && FM1_SAMPLE_RATE == 44100, "the effects count 128-frame blocks at 44.1 kHz");

/* What the control task hands the audio interrupt each pass, as words, under a sequence count: odd
 * while it writes, so the interrupt keeps its last whole copy. */
enum { P_TONE,                  /* the tone effects on */
       P_LP, P_HP = P_LP + 4,   /* each filter's a1, a2, a3 and its damping k (Q30) */
       P_PHASER = P_HP + 4,     /* the all-pass coefficient (Q30) */
       P_CRUSH,                 /* Bitcrush: its frames held less one, and its step's shift above */
       P_CASS,                  /* Cassette's warble, K3's 0 to 2 */
       P_LINE, P_LINE_KIND, P_LINE_D,       /* the line's session: its stamp, kind and delay (22.05 kHz samples in Q8) */
       P_INST, P_ID, P_WAIT, P_LEN, P_DU,   /* the loop effect to play: see choose() */
       P_WET,                   /* each wet amount, 0 to 256, in W order */
       P_SPIN = P_WET + W_COUNT,            /* Spin: its press's stamp, 0 while it's off, */
       P_SPIN_PH0, P_SPIN_PLAY,             /* where the press found the turn, as a fraction of 2^32, and whether the transport runs, */
       P_SPIN_DPH, P_SPIN_D8,               /* how far a frame moves the turn and Spin's own 8ths, */
       P_SPIN_EAR, P_SPIN_SLICE,            /* the far ear's most delay in 256ths of a sample, and a 1/64 in frames, */
       P_SPIN_BASE,                         /* and spin_beats when its key went down: what counts as heard */
       P_WORDS };
static volatile uint32_t shared[P_WORDS], shared_seq;
/* The 8ths Generate's player has started while Spin is on, counted where it sends each 8th's hits
 * (punch_eighth), so the stutter catches the hits as they sound, whatever the control pass's timing
 * or the clock's. One word, which the interrupt reads whole once a block. */
static volatile uint32_t spin_beats;

/* ---------------------------------------------------------------- the audio interrupt's half */

static uint8_t ring[2 * RING];                  /* 48 KB at most, ordinary BSS */
static uint8_t line[LINE];                      /* 16 KB: Echo's and Delay's, mono at 22.05 kHz, 8 bits (to8) */
static int16_t wow_line[2 * WOW];               /* 4 KB: the cassette's wow and flutter */
static uint32_t snap[2][P_WORDS];
static unsigned snap_at;
enum { WAIT, CAPTURE, RUN };
/* The loop effect playing and the one waiting for its 16th: two slots, swapped by index, never copied. */
static struct effect {
    uint32_t inst, id, wait, len, du, t, p, tw, u, phase, ending;
    int32_t prev;
    uint64_t pos;
} fx[2];
static unsigned fx_at, swap, offset_left;
static int32_t mix, offset[2], last[2];
static int32_t spin_amt;        /* Spin's fade in and out, 0 to RAMP, as the tone effects' amt */
/* The tone effects: how far each is faded in (0 to RAMP), in T order. */
static FM1_AUDIO_DATA const uint8_t TONE_EFFECT[T_COUNT] = {PUNCH_CRUSH, PUNCH_CASSETTE, PUNCH_LP, PUNCH_HP, PUNCH_PHASER, PUNCH_ECHO, PUNCH_DELAY};
static int32_t amt[T_COUNT];
/* Each wet amount (0 to 256, in 64ths) as it glides toward the control task's, so a knob turned
 * while it plays never clicks: a 256th a frame, a full sweep in 256 frames, under 6 ms. The
 * cassette's depth glides 64 times slower, a full sweep in 0.37 s, since it moves the delay up to
 * 982 frames, which in 6 ms would chirp. glide says whether any of them has anywhere to go this
 * block, so a block with none skips the work. */
static int32_t wet_at[W_COUNT];
static unsigned glide;
static int32_t lp_c[4], hp_c[4], ph_k, lp_s[2][2], hp_s[2][2];
static int32_t crush_hold[2];
static uint32_t crush_n, wow_w, wow_phase, flutter_phase;
static int32_t cass_lp[2], cass_amp[2];
static int32_t ap[2][4], ap_in[2][4], ph_last[2];
/* Cassette's warbles by K3 (Tape, Seasick, Flutter): wow and flutter, each a phase step a frame and a
 * depth that swings the delay half as many frames, Tape's 410 and 27 as it's been, Seasick's 450 and
 * 20, Flutter's 150 and 35; the longest reach, Seasick's 982 frames, stays inside the 1,024. */
static FM1_AUDIO_DATA const uint32_t CASS[3][4] = {{58434U, 584345U, 820U, 54U}, {107129U, 584345U, 900U, 40U}, {58434U, 876518U, 300U, 70U}};

static inline __attribute__((always_inline)) int16_t to16(int32_t x)
{
    x >>= 8;
    return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
}
/* 8 bits, as the audition's (tools/punchin/dsp.js), Worn PK's call of 2026-11-01: G.711 mu-law of
 * to16's value, its sign, a 3-bit exponent and a 4-bit mantissa, so each step is a sixteenth of its
 * octave. The code is stored as it comes, not inverted as G.711 sends it, so a zeroed line is silence.
 * The exponent comes from a table, not a loop a compiler could make a call to __clzsi2 in flash. */
static inline __attribute__((always_inline)) uint8_t to8(int32_t x)
{
    int32_t q = x >> 8;
    uint32_t sign = 0;
    if (q < 0) { q = -q; sign = 0x80U; }
    if (q > 32635) q = 32635;
    q += 132;
    uint32_t e = PUNCH_MULAW_EXP[q >> 7];
    return (uint8_t)(sign | e << 4 | (((uint32_t)q >> (e + 3U)) & 15U));
}
/* A code back to Q23: the middle of the values it stands for. */
static inline __attribute__((always_inline)) int32_t from8(uint32_t code)
{
    int32_t x = (int32_t)((((code & 15U) << 3) + 132U) << ((code >> 4) & 7U)) - 132;
    return (code & 0x80U ? -x : x) * 256;
}
#ifdef FM1_HOST_TEST
uint8_t punch_to8(int32_t x) { return to8(x); }
int32_t punch_from8(uint32_t code) { return from8(code); }
#endif
static inline __attribute__((always_inline)) int32_t mul30(int32_t c, int32_t x) { return (int32_t)(((int64_t)c * x) >> 30); }
static inline __attribute__((always_inline)) int32_t mul15(int32_t x, int32_t c) { return (int32_t)(((int64_t)x * c) >> 15); }
/* Tape Delay's saturation: x - x^3 / 3 up to full scale, then 2/3, as tools/punchin/dsp.js's. */
static inline __attribute__((always_inline)) int32_t soft_clip(int32_t x)
{
    if (x >= 8388608) return 5592405;
    if (x <= -8388608) return -5592405;
    int32_t x2 = (int32_t)(((int64_t)x * x) >> 23), x3 = (int32_t)(((int64_t)x2 * x) >> 23);
    return x - (int32_t)(((int64_t)x3 * 2796203) >> 23);
}
#ifdef FM1_HOST_TEST
int32_t punch_soft_clip(int32_t x) { return soft_clip(x); }
#endif
static inline __attribute__((always_inline)) uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
static inline __attribute__((always_inline)) int32_t sine(uint32_t phase)
{
    uint32_t i = phase >> 24, f = (phase >> 8) & 0xffffU;
    return PUNCH_SINE[i] + (int32_t)(((PUNCH_SINE[i + 1] - PUNCH_SINE[i]) * (int32_t)f) >> 16);
}
/* A state-variable filter, trapezoidal (Zavalishin), as dsp.js has it: c is a1, a2, a3 and the damping
 * k (1 / Q, by K3), Q30. */
static inline __attribute__((always_inline)) int32_t svf(int32_t s[2], const int32_t c[4], int32_t x, unsigned high)
{
    int32_t v3 = x - s[1];
    int32_t v1 = (int32_t)(((int64_t)c[0] * s[0] + (int64_t)c[1] * v3) >> 30);
    int32_t v2 = s[1] + (int32_t)(((int64_t)c[1] * s[0] + (int64_t)c[2] * v3) >> 30);
    s[0] = 2 * v1 - s[0];
    s[1] = 2 * v2 - s[1];
    return high ? x - mul30(c[3], v1) - v2 : v2;
}

/* The control task's latest whole copy, word by word. */
static FM1_AUDIO_CODE void take(void)
{
    uint32_t seq = shared_seq;
    if (seq & 1U) return;
    FENCE();
    uint32_t *to = snap[!snap_at];
    for (unsigned i = 0; i < P_WORDS; ++i) to[i] = shared[i];
    FENCE();
    if (shared_seq == seq) snap_at = !snap_at;
}
static FM1_AUDIO_CODE void arm(struct effect *e, const uint32_t *P)
{
    e->inst = P[P_INST]; e->id = P[P_ID]; e->wait = P[P_WAIT]; e->len = P[P_LEN]; e->du = P[P_DU];
    e->phase = WAIT; e->ending = 0; APART(); e->t = 0; APART(); e->p = 0;
}
static FM1_AUDIO_CODE void begin(struct effect *e)
{
    e->t = 0; APART(); e->p = 0; APART(); e->tw = 0; APART(); e->u = 0; APART();
    e->pos = 0; APART();
    e->prev = 0;
    e->phase = e->id == PUNCH_TAPE + 1U ? RUN : CAPTURE;
}
/* One frame of the loop effect: the dry frame in, what the effect plays out. */
static FM1_AUDIO_CODE void loop_frame(struct effect *e, int32_t x[2], int32_t y[2])
{
    y[0] = x[0]; y[1] = x[1];
    if (e->phase == WAIT) return;
    if (e->phase == CAPTURE) {     /* the live note length, its last 32 frames fading as the first repeat fades in */
        uint32_t t = e->t++;
        ring[2 * t] = to8(x[0]); ring[2 * t + 1] = to8(x[1]);
        int32_t f = (int32_t)least(e->len - t, FADE);
        y[0] = (x[0] * f) >> 5; y[1] = (x[1] * f) >> 5;
        if (e->t >= e->len) { e->phase = RUN; e->t = e->p = 0; }
        return;
    }
    if (e->id != PUNCH_TAPE + 1U) {
        uint32_t p = e->p;
        int32_t f = (int32_t)least(least(p, e->len - p), FADE);
        y[0] = (from8(ring[2 * p]) * f) >> 5;
        y[1] = (from8(ring[2 * p + 1]) * f) >> 5;
        if (++e->p == e->len) e->p = 0;
        return;
    }
    /* Tape stop: recorded at 22.05 kHz, two frames to a sample, and read at speed 1 - (t/T)^2, so
     * the position is the sum of the speeds, four frames behind. */
    uint32_t t = e->t++;
    int32_t m = (x[0] >> 1) + (x[1] >> 1);
    if ((t & 1U) && t < e->len) {
        ring[e->tw] = to8((e->prev >> 1) + (m >> 1));
        if (++e->tw == TAPE) e->tw = 0;
    }
    e->prev = m;
    if (t >= e->len) { y[0] = y[1] = 0; return; }
    uint64_t pos = e->pos;
    uint64_t u = e->u;
    e->pos += (1ULL << 32) - ((u * u) >> 32);
    e->u = u + e->du > 0xffffffffULL ? 0xffffffffU : (uint32_t)(u + e->du);
    if (pos < (4ULL << 32)) return;
    uint64_t at = (pos - (4ULL << 32)) >> 1;
    uint32_t i = (uint32_t)(at >> 32), f = (uint32_t)at >> 16, j;
    if (i >= TAPE) i -= TAPE;
    j = i + 1 == TAPE ? 0 : i + 1;
    int32_t a = from8(ring[i]), c = from8(ring[j]);
    int32_t v = a + (int32_t)(((int64_t)(c - a) * f) >> 16);
    v = (int32_t)(((int64_t)v * least(e->len - t, 256)) >> 8);
    y[0] = y[1] = v;
}
/* The line Echo and Delay share: 16,384 samples, mono at 22.05 kHz, 8 bits. Delay is Worn PK's for #2,
 * 2026-11-02; sharing Echo's line, so it needs no RAM of its own, is a builder's call.
 * Whichever was pressed last holds the line, as a session: its kind (Echo's clean repeats or one of
 * Delay's characters, by K3), its delay and its own color on every pass. A press that changes the kind
 * or the delay starts a new session: the old one plays its repeats on, read where they were and fed
 * nothing, fading out over 64 frames. Each plays back only what it has written itself, so
 * the line never needs clearing. The repeats ring on after the key is up, for up to ten seconds, and a
 * tempo change glides the delay, so they bend rather than click. tools/punchin/dsp.js's echo and
 * delayFrame are the audition's, at 44.1 kHz. */
static FM1_AUDIO_DATA const uint16_t LINE_FEEDBACK[5] = {18022, 19661, 25559, 19661, 18022};   /* Q15: 55, 60, 78, 60, 55% */
struct line_session { uint32_t kind, n, left, wob, flutter, fresh; int32_t d, lp, hp, hold, back, w0[2], w1[2]; };
static struct line_session sessions[2];
static unsigned session_at;
static uint32_t line_w, line_odd, line_tail, line_id;
static int32_t line_prev;
/* The line d 256ths of a sample back from the newest. */
static inline __attribute__((always_inline)) int32_t line_at(uint32_t d)
{
    int32_t r = (int32_t)(line_w << 8) - (int32_t)d;
    uint32_t i = (uint32_t)(r >> 8) & (LINE - 1U), j = (i + 1U) & (LINE - 1U), f = (uint32_t)r & 255U;
    int32_t a = from8(line[i]), b = from8(line[j]);
    return a + (((b - a) >> 8) * (int32_t)f);
}
/* One pass of a session: its taps, colored by its kind, into what it feeds back (back) and plays (w1).
 * A tap reads only what fresh, in 256ths of a sample back, says this session wrote: the newest for the
 * one holding the line, and for one fading out, what it wrote before the newest took over. Every tap
 * reaches further back than a fade lasts, so none reaches the newest's samples. */
static FM1_AUDIO_CODE void line_color(struct line_session *s, uint32_t fresh)
{
    uint32_t kind = s->kind, d = (uint32_t)s->d;
    int32_t wob = 0, l, r;
    if (kind == L_TAPE) {       /* a worn tape's wobble: about 16 cents slow and 9 fast */
        wob = (sine(s->wob) * 10240 + sine(s->flutter) * 1024) >> 15;
        s->wob += 155833U; s->flutter += 1168747U;
    }
    uint32_t near = (uint32_t)((int32_t)d + wob);
    int32_t tap = fresh > near + 256U ? line_at(near) : 0;
    s->w0[0] = s->w1[0]; s->w0[1] = s->w1[1];
    if (kind == L_PING) {       /* left a delay back, right two, each pass darker */
        int32_t far = fresh > 2U * d + 256U ? line_at(2U * d) : 0;
        s->lp += mul15(far - s->lp, 22856);
        s->back = s->lp; l = tap; r = far;
    } else {
        if (kind == L_ECHO) { s->lp += mul15(tap - s->lp, 19005); s->back = s->lp; l = tap; }
        else if (kind == L_TAPE) { s->lp += mul15(soft_clip(tap) - s->lp, 19005); s->back = l = s->lp; }
        else if (kind == L_DUB) {   /* band-passed, about 280 Hz to 2 kHz */
            s->lp += mul15(tap - s->lp, 14336); s->hp += mul15(s->lp - s->hp, 2569);
            s->back = l = s->lp - s->hp;
        } else {                    /* Lo-fi: a telephone's band, held to 7.35 kHz, 32 levels */
            s->lp += mul15(tap - s->lp, 16712); s->hp += mul15(s->lp - s->hp, 4427);
            if (!s->n) s->hold = ((s->lp - s->hp + (1 << 18)) >> 19) * (1 << 19);
            if (++s->n == 3U) s->n = 0;
            s->back = l = s->hold;
        }
        r = l;
    }
    s->w1[0] = l; s->w1[1] = r;
}
static FM1_AUDIO_CODE void line_frame(int32_t y[2], const uint32_t *P)
{
    struct line_session *s = &sessions[session_at], *o = &sessions[!session_at];
    if (P[P_LINE] != line_id) {     /* a new session: the one holding the line fades out from here */
        line_id = P[P_LINE];
        s->left = line_tail ? RAMP : 0;
        session_at = !session_at;
        o = s; s = &sessions[session_at];
        s->kind = P[P_LINE_KIND]; s->d = (int32_t)P[P_LINE_D]; s->left = 0;
        s->n = 0; APART(); s->wob = 0; APART(); s->flutter = 0; APART(); s->lp = 0; APART(); s->hp = 0; APART();
        s->hold = 0; APART(); s->back = 0; APART(); s->w0[0] = 0; APART(); s->w0[1] = 0; APART(); s->w1[0] = 0; APART(); s->w1[1] = 0;
        APART(); s->fresh = 0;
    }
    unsigned own = s->kind ? T_DELAY : T_ECHO;
    int32_t to = (int32_t)P[P_LINE_D];
    /* Silent, the delay sits where it's asked to, so a press after the repeats have died starts at the
     * tempo's own, not gliding from where an older tempo left it: the line doesn't run while idle. */
    if (!line_tail && !o->left) s->d = to;
    if (amt[own]) line_tail = LINE_TAIL;
    if (!line_tail && !o->left) return;
    if (line_tail) --line_tail;
    s->d += to - s->d > 32 ? 32 : to - s->d < -32 ? -32 : to - s->d;   /* an eighth of a sample a frame at most */
    int32_t m = (y[0] >> 1) + (y[1] >> 1);
    if (line_odd) {
        int32_t in = (int32_t)(((int64_t)((line_prev >> 1) + (m >> 1)) * ((amt[own] * (wet_at[own] >> 6)) >> 8)) >> 6);
        line_color(s, s->fresh << 8);
        if (o->left) line_color(o, o->fresh << 8);
        line[line_w] = to8(in + mul15(s->back, LINE_FEEDBACK[s->kind]));
        line_w = (line_w + 1U) & (LINE - 1U);
        if (s->fresh < LINE) ++s->fresh;
        if (o->left && o->fresh < LINE) ++o->fresh;
    } else line_prev = m;
    /* Up to 44.1 kHz: the frame that works out a new sample plays halfway from the last one, and the next
     * plays the new one, so the repeats run half a sample late and never step back. Until 1.3 beta 5 the
     * halfway frame came after, halfway between the two before, which stepped back and then on 1.5
     * samples: a zig-zag on bright repeats (found, 2026-11-02). */
    for (unsigned c = 0; c < 2; ++c) {
        int32_t v = line_odd ? (s->w0[c] >> 1) + (s->w1[c] >> 1) : s->w1[c];
        if (o->left) v += (int32_t)(((int64_t)(line_odd ? (o->w0[c] >> 1) + (o->w1[c] >> 1) : o->w1[c]) * (int32_t)o->left) >> 6);
        y[c] += mul15(v, 22938);    /* 0.7 */
    }
    if (o->left) --o->left;
    line_odd = !line_odd;
}
static FM1_AUDIO_CODE void tone_frame(int32_t y[2], const uint32_t *P)
{
    for (unsigned k = 0; k < W_COUNT; ++k) {
        /* Silent, it sits where it's asked to, so a press starts there. */
        if (glide) {
            int32_t want = (int32_t)P[P_WET + k] << 6, by = k == T_CASSETTE ? 1 : 64, d = want - wet_at[k];
            int32_t active = k < T_COUNT ? amt[k] : k == W_SPIN ? spin_amt : mix;
            wet_at[k] = active ? wet_at[k] + (d > by ? by : d < -by ? -by : d) : want;
        }
        if (k < T_COUNT) amt[k] += (P[P_TONE] >> TONE_EFFECT[k]) & 1U ? amt[k] < RAMP : -(amt[k] > 0);
    }
    if (BUILT(BIT(PUNCH_CRUSH)) && amt[T_CRUSH]) {    /* held K3's frames, stepped by its shift */
        int32_t m = (amt[T_CRUSH] * (wet_at[T_CRUSH] >> 6)) >> 8;
        uint32_t every = P[P_CRUSH] & 255U, shift = P[P_CRUSH] >> 8;
        if ((crush_n++ & every) == 0)
            for (unsigned c = 0; c < 2; ++c) crush_hold[c] = ((y[c] + (1 << (shift - 1U))) >> shift) * (1 << shift);
        for (unsigned c = 0; c < 2; ++c) y[c] += ((crush_hold[c] - y[c]) * m) >> 6;
    } else crush_n = 0;
    /* The cassette's line records all the time, so a press never replays old audio. */
    if (BUILT(BIT(PUNCH_CASSETTE))) { wow_line[2 * wow_w] = to16(y[0]); wow_line[2 * wow_w + 1] = to16(y[1]); }
    if (BUILT(BIT(PUNCH_CASSETTE)) && amt[T_CASSETTE]) {
        /* At full depth: wow and flutter by K3 from a modulated delay of 512 frames, then tanh
         * saturation and the highs off from about 6 kHz. No hiss: halved in 1.1 beta 4, then gone,
         * since "it takes away from the other FX" (Worn PK, 2026-11-01). Its depth takes each toward
         * none, the delay too, so at 0% it's the dry signal as it comes: 512 frames in Q16 times the
         * depth is the depth << 11 (2^25 / 2^14), and a warble's depth times the sine's Q15 swings the
         * delay half as many frames. The delay is worked out from the depth unrounded, so a glide
         * moves it smoothly. K3's warbles start where K3 is and glide from there, in 16ths, 1/8 a
         * frame, so a turn while held bends the pitch about as the depth's glide does, where a jump in
         * a warble's depth would jump the delay by up to 300 frames (in review, 2026-11-02). */
        const uint32_t *w = CASS[P[P_CASS] < 3U ? P[P_CASS] : 0U];
        for (unsigned k = 0; k < 2; ++k) {
            int32_t want = (int32_t)w[2 + k] << 4, by = want - cass_amp[k];
            cass_amp[k] = amt[T_CASSETTE] == 1 ? want : cass_amp[k] + (by > 2 ? 2 : by < -2 ? -2 : by);
        }
        int32_t fine = wet_at[T_CASSETTE], depth = fine >> 6;
        int32_t d = (fine << 11) + (int32_t)(((int64_t)(cass_amp[0] * sine(wow_phase) + cass_amp[1] * sine(flutter_phase)) * fine) >> 18);
        wow_phase += w[0]; flutter_phase += w[1];
        int32_t p = (int32_t)(wow_w << 16) - d;
        uint32_t i = (uint32_t)(p >> 16) & (WOW - 1U), j = (i + 1U) & (WOW - 1U), f = (uint32_t)p & 0xffffU;
        for (unsigned c = 0; c < 2; ++c) {
            int32_t a = wow_line[2 * i + c] * 256, b = wow_line[2 * j + c] * 256;
            int32_t v = a + (int32_t)(((int64_t)(b - a) * f) >> 16);
            if (v > 8388607) v = 8388607;
            if (v < -8388607) v = -8388607;
            uint32_t at = (uint32_t)(v + 8388608), k = at >> 16, g = at & 0xffffU;
            int32_t sat = PUNCH_CLIP[k] + (int32_t)(((int64_t)(PUNCH_CLIP[k + 1] - PUNCH_CLIP[k]) * g) >> 16);
            v = depth == 256 ? sat : v + (int32_t)(((int64_t)(sat - v) * depth) >> 8);
            cass_lp[c] += (int32_t)(((int64_t)(v - cass_lp[c]) * 19005) >> 15);
            v = depth == 256 ? cass_lp[c] : v + (int32_t)(((int64_t)(cass_lp[c] - v) * depth) >> 8);
            y[c] += (int32_t)(((int64_t)(v - y[c]) * amt[T_CASSETTE]) >> 6);
        }
    } else { wow_phase = flutter_phase = 0; cass_lp[0] = cass_lp[1] = 0; }
    wow_w = (wow_w + 1U) & (WOW - 1U);
    if (BUILT(BIT(PUNCH_LP)) && amt[T_LP]) {
        int32_t m = (amt[T_LP] * (wet_at[T_LP] >> 6)) >> 8;
        for (unsigned c = 0; c < 2; ++c) y[c] += (int32_t)(((int64_t)(svf(lp_s[c], lp_c, y[c], 0) - y[c]) * m) >> 6);
    } else { lp_s[0][0] = 0; APART(); lp_s[0][1] = 0; APART(); lp_s[1][0] = 0; APART(); lp_s[1][1] = 0; }
    if (BUILT(BIT(PUNCH_HP)) && amt[T_HP]) {
        int32_t m = (amt[T_HP] * (wet_at[T_HP] >> 6)) >> 8;
        for (unsigned c = 0; c < 2; ++c) y[c] += (int32_t)(((int64_t)(svf(hp_s[c], hp_c, y[c], 1) - y[c]) * m) >> 6);
    } else { hp_s[0][0] = 0; APART(); hp_s[0][1] = 0; APART(); hp_s[1][0] = 0; APART(); hp_s[1][1] = 0; }
    if (BUILT(BIT(PUNCH_PHASER)) && amt[T_PHASER]) {  /* four all-passes, 55% feedback, half and half with the dry */
        int32_t m = (amt[T_PHASER] * (wet_at[T_PHASER] >> 6)) >> 8;
        for (unsigned c = 0; c < 2; ++c) {
            int32_t u = y[c] + (int32_t)(((int64_t)ph_last[c] * 18022) >> 15);
            for (unsigned s = 0; s < 4; ++s) {
                int32_t out = mul30(ph_k, u) + ap_in[c][s] - mul30(ph_k, ap[c][s]);
                ap_in[c][s] = u; ap[c][s] = out; u = out;
            }
            ph_last[c] = u;
            y[c] += (int32_t)(((int64_t)(((y[c] + u) >> 1) - y[c]) * m) >> 6);
        }
    } else {        /* a press again starts from a clean all-pass chain */
        for (unsigned c = 0; c < 2; ++c) {
            ph_last[c] = 0;
            for (unsigned s = 0; s < 4; ++s) { APART(); ap[c][s] = 0; APART(); ap_in[c][s] = 0; }
        }
    }
    if (BUILT(LINES)) line_frame(y, P);
}
/* Spin (Worn PK, 2026-11-01, settled in the audition: tools/punchin/dsp.js's spinFrame): the mix,
 * summed to mono, stutters at each 8th's start, its first 1/64 played and then three times more, and
 * turns around the listener clockwise from in front, once a 1/4 to once a 64th by K4, louder in front
 * and 12 dB down behind, dulled behind, and the far ear late, as a head hears it. The press lines its
 * turn up with the transport; a turn changed while it's held carries on from where it is, so it never
 * jumps (a builder's call). While the transport runs, each 8th is caught as Generate's
 * player sends its hits (spin_beats), so a stop and a start, a jump or an outside clock never leave
 * it off the beat (in review, 2026-11-01); pressed while stopped, it catches at the press and every
 * 8th from there by its own clock until the transport runs. An 8th that comes mid-stutter is let go
 * by, since cutting the repeats short would click. It's heard from its 33rd frame, once the far ear's
 * line holds what it reads, and fades in and out over 64 frames as the tone effects do. */
enum { SPIN_LIVE, SPIN_CATCH, SPIN_AGAIN, SPIN_BACK, SPIN_EAR_GLIDE = 5 };    /* 256ths of a sample a frame */
static uint8_t spin_buf[SPIN_BUF];
static int32_t spin_line[SPIN_LINE];
struct spin_cut { uint32_t state, t, k; };
static struct spin_cut spin_cut;
static uint32_t spin_id, spin_ph, spin_e8, spin_heard, spin_w, spin_beat, spin_seen, spin_ear_at, spin_free;
static int32_t spin_rear;
/* The stutter, one frame of the mono mix: start begins an 8th's catch of slice frames. */
static FM1_AUDIO_CODE int32_t spin_repeat(struct spin_cut *c, int32_t m, unsigned start, uint32_t slice)
{
    if (start) { c->state = SPIN_CATCH; c->t = 0; }
    if (c->state == SPIN_CATCH) {
        spin_buf[c->t] = to8(m);
        int32_t f = (int32_t)least(slice - c->t, FADE);
        if (++c->t >= slice) { c->state = SPIN_AGAIN; c->t = 0; c->k = 0; }
        return (m * f) >> 5;
    }
    if (c->state == SPIN_AGAIN) {
        uint32_t k = c->k;
        int32_t f = (int32_t)least(least(k, slice - k), FADE);
        if (++c->k >= slice) c->k = 0;
        if (++c->t >= (SPIN_TIMES - 1U) * slice) { c->state = SPIN_BACK; c->t = 0; }
        return (from8(spin_buf[k]) * f) >> 5;
    }
    if (c->state == SPIN_BACK) {
        int32_t f = (int32_t)c->t;
        if (++c->t >= FADE) c->state = SPIN_LIVE;
        return (m * f) >> 5;
    }
    return m;
}
#ifdef FM1_HOST_TEST
int32_t punch_spin_repeat(int32_t x, unsigned start, uint32_t slice)
{
    static struct spin_cut own;
    return spin_repeat(&own, x, start, slice);
}
#endif
/* The far ear's line d 256ths of a sample back from the newest. */
static inline __attribute__((always_inline)) int32_t spin_ear(uint32_t d)
{
    uint32_t i = (spin_w - (d >> 8)) & (SPIN_LINE - 1U), j = (i - 1U) & (SPIN_LINE - 1U);
    int32_t a = spin_line[i];
    return a + (int32_t)(((int64_t)(spin_line[j] - a) * (int32_t)(d & 255U)) >> 8);
}
static FM1_AUDIO_CODE void spin_frame(int32_t y[2], const uint32_t *P)
{
    uint32_t id = P[P_SPIN], play = P[P_SPIN_PLAY];
    if (id && id != spin_id) {      /* a press: its turn where the control task found the transport */
        spin_id = id; spin_ph = P[P_SPIN_PH0]; spin_e8 = 0; spin_heard = 0; spin_rear = 0; spin_ear_at = P[P_SPIN_EAR];
        spin_seen = P[P_SPIN_BASE];         /* an 8th counted for a press this half never saw doesn't carry over */
        spin_cut.state = SPIN_LIVE; APART(); spin_cut.t = 0; APART(); spin_cut.k = 0;
        spin_free = !play;
        if (!play) spin_cut.state = SPIN_CATCH;     /* stopped: the 8ths count from the press */
    }
    if (play) spin_free = 0;                /* the transport's 8ths from now on */
    if (id && spin_heard <= SPIN_LINE) ++spin_heard;
    spin_amt += id && spin_heard > SPIN_LINE ? spin_amt < RAMP : -(spin_amt > 0);
    if (!id && !spin_amt) return;          /* let go and faded out */
    uint32_t slice = P[P_SPIN_SLICE], e8 = spin_e8 + P[P_SPIN_D8];
    /* A new 8th: one the player started, or one of Spin's own clock from a press while stopped. */
    unsigned start = (spin_beat != spin_seen || (spin_free && e8 < spin_e8)) && spin_cut.state == SPIN_LIVE;
    spin_seen = spin_beat;
    spin_e8 = e8;
    /* Held to 4 times full scale, so the stutter's fades fit 32 bits: two Screaming filters can ring a
     * hot mix up to 64 times at their corners (in review, 2026-11-02). Nothing short of that changes. */
    int32_t in = (y[0] >> 1) + (y[1] >> 1);
    in = in > (1 << 25) - 2 ? (1 << 25) - 2 : in < 1 - (1 << 25) ? 1 - (1 << 25) : in;
    int32_t m = spin_repeat(&spin_cut, in, start, slice);
    /* The turn: x right of center, c in front, back from 0 in front to 32768 behind, all Q15. */
    uint32_t ph = spin_ph;
    spin_ph = ph + P[P_SPIN_DPH];
    int32_t x = sine(ph), c = sine(ph + 0x40000000U);
    uint32_t back = (uint32_t)(32768 - c) >> 1, q = back >> 1;
    spin_rear += (m - spin_rear) >> 2;      /* a 1-pole near 2 kHz, blended in toward the back */
    m += (int32_t)(((int64_t)(spin_rear - m) * (int32_t)((back * 22938U) >> 15)) >> 15);
    int32_t level = q >= 64U * 256U ? PUNCH_SPIN_LEVEL[64]
                  : PUNCH_SPIN_LEVEL[q >> 8] + (int32_t)(((PUNCH_SPIN_LEVEL[(q >> 8) + 1] - PUNCH_SPIN_LEVEL[q >> 8]) * (int32_t)(q & 255U)) >> 8);
    spin_line[spin_w] = (int32_t)(((int64_t)m * level) >> 15);
    /* An equal-power pan scaled by the square root of 2 so the center keeps the dry's level, and
     * the far ear up to P_SPIN_EAR late, gliding there when K4 changes the turn so the delay never
     * jumps (in review, 2026-11-01). */
    uint32_t pan = (uint32_t)(x + 32768) << 14, want = P[P_SPIN_EAR], ear = spin_ear_at;
    ear = ear + SPIN_EAR_GLIDE < want ? ear + SPIN_EAR_GLIDE : ear > want + SPIN_EAR_GLIDE ? ear - SPIN_EAR_GLIDE : want;
    spin_ear_at = ear;
    int32_t gr = (int32_t)(((int64_t)sine(pan) * 46341) >> 15), gl = (int32_t)(((int64_t)sine(pan + 0x40000000U) * 46341) >> 15);
    int32_t l = (int32_t)(((int64_t)spin_ear(x > 0 ? (ear * (uint32_t)x) >> 15 : 0) * gl) >> 15);
    int32_t r = (int32_t)(((int64_t)spin_ear(x < 0 ? (ear * (uint32_t)-x) >> 15 : 0) * gr) >> 15);
    spin_w = (spin_w + 1U) & (SPIN_LINE - 1U);
    int32_t wet = (spin_amt * (wet_at[W_SPIN] >> 6)) >> 8;    /* faded in, at K4's wet */
    y[0] += (int32_t)(((int64_t)(l - y[0]) * wet) >> 6);
    y[1] += (int32_t)(((int64_t)(r - y[1]) * wet) >> 6);
}
FM1_AUDIO_CODE void punch_audio(int32_t *output)
{
    take();
    spin_beat = spin_beats;
    const uint32_t *P = snap[snap_at];
    struct effect *b = &fx[fx_at], *n = &fx[!fx_at];
    /* A new loop effect: one already running plays on until it starts, on its 16th; one fading out
     * or still waiting gives way now. Back to the one running drops what was waiting. */
    uint32_t inst = P[P_INST];
    if (!inst) { if (b->inst) b->ending = 1; n->inst = 0; }
    else if (inst == b->inst) n->inst = 0;
    else if (inst != n->inst) {
        if (b->inst && b->phase != WAIT && !b->ending) arm(n, P);
        else { if (b->inst) swap = 1; arm(b, P); n->inst = 0; }
    }
    /* Coefficients glide a quarter of the way each block while their effect is on, hold still while
     * it fades out, and sit where they're asked to while it's silent, so a press starts from the
     * right place and a release never moves the filter under its fade. */
    unsigned lp_on = (P[P_TONE] >> PUNCH_LP) & 1U, hp_on = (P[P_TONE] >> PUNCH_HP) & 1U, ph_on = (P[P_TONE] >> PUNCH_PHASER) & 1U;
    for (unsigned k = 0; k < 4; ++k) {
        if (!amt[T_LP]) lp_c[k] = (int32_t)P[P_LP + k];
        else if (lp_on) lp_c[k] += ((int32_t)P[P_LP + k] - lp_c[k]) >> 2;
        if (!amt[T_HP]) hp_c[k] = (int32_t)P[P_HP + k];
        else if (hp_on) hp_c[k] += ((int32_t)P[P_HP + k] - hp_c[k]) >> 2;
    }
    if (!amt[T_PHASER]) ph_k = (int32_t)P[P_PHASER];
    else if (ph_on) ph_k += ((int32_t)P[P_PHASER] - ph_k) >> 2;
    int32_t idle = !P[P_TONE] && !b->inst && !n->inst && !mix && !offset_left && !line_tail && !sessions[!session_at].left &&
                   !P[P_SPIN] && !spin_amt && P[P_LINE] == line_id;
    for (unsigned k = 0; k < T_COUNT; ++k) idle &= !amt[k];
    if (idle) {     /* the cassette's line still records */
        for (unsigned i = 0; BUILT(BIT(PUNCH_CASSETTE)) && i < FM1_BLOCK_FRAMES; ++i) {
            wow_line[2 * wow_w] = to16(output[2 * i]); wow_line[2 * wow_w + 1] = to16(output[2 * i + 1]);
            wow_w = (wow_w + 1U) & (WOW - 1U);
        }
        return;
    }
    glide = 0;
    for (unsigned k = 0; k < W_COUNT; ++k) glide |= wet_at[k] != (int32_t)P[P_WET + k] << 6;
    for (unsigned i = 0; i < FM1_BLOCK_FRAMES; ++i) {
        int32_t x[2] = {output[2 * i], output[2 * i + 1]}, y[2];
        if (n->inst) {
            if (n->wait) --n->wait;
            else { fx_at = !fx_at; b = &fx[fx_at]; n = &fx[!fx_at]; n->inst = 0; b->wait = 0; swap = 1; }
        }
        if (b->inst && b->phase == WAIT) { if (b->wait) --b->wait; else begin(b); }
        y[0] = x[0]; y[1] = x[1];
        if (BUILT(LOOPS) && b->inst) {
            int32_t e[2];
            unsigned active = b->phase != WAIT && !b->ending;
            loop_frame(b, x, e);
            mix += active ? mix < RAMP : -(mix > 0);
            int32_t wet = (mix * (wet_at[W_LOOP] >> 6)) >> 8;     /* faded in, at K4's wet; Tape stop's is always 256 */
            for (unsigned c = 0; c < 2; ++c) y[c] = x[c] + (int32_t)(((int64_t)(e[c] - x[c]) * wet) >> 6);
            if (b->ending && !mix) b->inst = 0;
        } else mix = 0;
        if (swap) {     /* a 32-frame ramp hides the jump when one effect takes over from another */
            offset[0] = last[0] - y[0]; offset[1] = last[1] - y[1];
            offset_left = FADE; swap = 0;
        }
        if (offset_left) {
            for (unsigned c = 0; c < 2; ++c) y[c] += (int32_t)(((int64_t)offset[c] * offset_left) >> 5);
            --offset_left;
        }
        last[0] = y[0]; last[1] = y[1];
        tone_frame(y, P);
        if (BUILT(BIT(PUNCH_SPIN))) spin_frame(y, P);
        /* A soft limiter, as the audition ends in: nothing changes below 0.9 of full scale, and above
         * it the excess eases toward 0.995, so an echo landing on a hit never hard-clips. */
        for (unsigned c = 0; c < 2; ++c) {
            int32_t v = y[c], a = v < 0 ? -v : v;
            if (a > PUNCH_LIMIT_KNEE) {
                uint32_t d = (uint32_t)(a - PUNCH_LIMIT_KNEE), q = (uint32_t)(((uint64_t)d * PUNCH_LIMIT_SCALE) >> 24);
                int32_t eased = q >= 64U * 256U ? PUNCH_LIMIT[64]
                              : PUNCH_LIMIT[q >> 8] + (int32_t)(((int64_t)(PUNCH_LIMIT[(q >> 8) + 1] - PUNCH_LIMIT[q >> 8]) * (int32_t)(q & 255U)) >> 8);
                a = PUNCH_LIMIT_KNEE + eased;
                v = v < 0 ? -a : a;
            }
            output[2 * i + c] = v;
        }
    }
}

/* ---------------------------------------------------------------- the control task's half */

/* The hold key, tools/punchin/hold.js in bits: an effect down while #1 is down latches; a latched
 * effect's key turns it off when it's let go after its next press, unless a knob set its wet amount
 * meanwhile; #1 tapped alone clears every latch. */
static uint32_t held, latched, spent, unlatch, was_on, stamp[PUNCH_COUNT], started[PUNCH_COUNT], counter, lit;
static uint32_t pressed[PUNCH_COUNT], presses;     /* each key's last press, in order, for K4 */
static uint32_t spin_base;      /* spin_beats when Spin's key went down, so its own pass's 8th still counts */
static uint32_t line_session, line_kind, line_ticks;     /* the line's session, as punch_poll last set it */
static unsigned holding, used, chosen;
static uint32_t next[P_WORDS];

static void key_down(unsigned e)
{
    uint32_t bit = BIT(e);
    if (!(PUNCH_ENABLED & bit)) return;     /* an effect this build leaves out: the key does nothing */
    if ((held | spent) & bit) return;       /* still down: a repeat, not a press */
    pressed[e] = ++presses;
    if (holding) used = 1;
    /* A latched effect plays on while its key is down, so a knob turned then is heard. */
    if (latched & bit) { spent |= bit; unlatch |= bit; return; }
    held |= bit;
    if (holding) latched |= bit;
    if (e == PUNCH_SPIN) spin_base = spin_beats;
}
static void key_up(unsigned e)
{
    uint32_t bit = BIT(e);
    if (spent & bit) {
        if (unlatch & bit) latched &= ~bit;
        spent &= ~bit; unlatch &= ~bit;
        return;
    }
    held &= ~bit;
}
void punch_keys(uint32_t down, uint32_t up)
{
    /* Effects down when #1 goes down latch, a latched one held again stays so. */
    if ((down & BIT(PUNCH_HOLD_KEY)) && !holding) { holding = 1; used = (held | spent) != 0; latched |= held; unlatch &= ~spent; }
    for (unsigned e = 0; e < PUNCH_COUNT; ++e) {
        if (down & BIT(PUNCH_FIRST_KEY + e)) key_down(e);
        if (up & BIT(PUNCH_FIRST_KEY + e)) key_up(e);
    }
    if ((up & BIT(PUNCH_HOLD_KEY)) && holding) { holding = 0; if (!used) latched = 0; }
}
uint32_t punch_active(void) { return held | latched; }

/* K3 and K4 (punch.h), each effect's choice and amount, and what the notice line calls them. */
const struct punch_knobs PUNCH_KNOBS_DEFAULT = {
    /*      Delay Loop  Roll  Spin  LP    Echo  Fill  HP    Cass  Crush Phas  Tape  Down  Up */
    .k3 = {0,    0,    0,    2,    0,    0,    0,    0,    0,    1,    0,    1,    1,    1},
    .k4 = {100,  100,  100,  100,  100,  100,  6,    100,  100,  75,   100,  0,    12,   12}};
static const uint8_t K3_COUNT[PUNCH_COUNT] = {4, 3, 4, 5, 3, 3, 9, 3, 3, 3, 3, 2, 3, 3};
/* K4's range and step: percent in 5s, Fill's density (Busy 4 to Busiest 6), the pitch keys' semitones,
 * and Tape stop's none. */
static const uint8_t K4_MIN[PUNCH_COUNT] = {0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 0, 0, 1, 1};
static const uint8_t K4_MAX[PUNCH_COUNT] = {100, 100, 100, 100, 100, 100, 6, 100, 100, 100, 100, 0, 12, 12};
static const uint8_t K4_STEP[PUNCH_COUNT] = {5, 5, 5, 5, 5, 5, 1, 5, 5, 5, 5, 0, 1, 1};
const uint8_t PUNCH_WET_EFFECT[PUNCH_WETS] = {PUNCH_CRUSH, PUNCH_CASSETTE, PUNCH_LP, PUNCH_HP, PUNCH_PHASER, PUNCH_ECHO};
static const char *const FX_NAME[PUNCH_COUNT] = {"DELAY", "LOOP", "ROLL", "SPIN", "LOW-PASS", "ECHO", "FILL",
    "HIGH-PASS", "CASSETTE", "BITCRUSH", "PHASER", "TAPE STOP", "PITCH DOWN", "PITCH UP"};
/* K3's choices for each, in order, between bars. */
static const char *const K3_NAMES[PUNCH_COUNT] = {"TAPE|DUB|PING-PONG|LO-FI", "1/8|1/16|1/4", "SNARE 16THS|SPEEDING UP|KICK 16THS|FLAM",
    "1/4|1/8|1/16|1/32|1/64", "SOFT|PEAKY|SCREAMING", "DOTTED 1/8|1/8|1/4", "EVERYTHING|ALL BUT HATS|HATS ONLY|STRIP|DROP|CUT|HALF-TIME|REPEAT 1/4|REPEAT 1/8",
    "SOFT|PEAKY|SCREAMING", "TAPE|SEASICK|FLUTTER", "LIGHT|MEDIUM|HEAVY", "A BAR|A BEAT|2 BARS", "1 BAR|2 BARS",
    "1 BAR|2 BARS|4 BARS", "1 BAR|2 BARS|4 BARS"};
static struct punch_knobs knobs;
/* What the choices mean. Spin's turns, Loop 1/8's lengths, Echo's and Delay's times in ticks; the
 * filters' damping k in Q24 and Q30; Bitcrush's frames held less one and its step's shift (Light 22 kHz
 * and 8 bits, Medium 11 kHz and 6 as it's been, Heavy 5.5 kHz and 5); Fill's drums; the bars of Tape
 * stop and the pitch keys. */
static const uint16_t SPIN_TURN[5] = {960, 480, 240, 120, 60};
static const uint16_t LOOP_TICKS[3] = {480, 240, 960}, ECHO_TICKS[3] = {720, 480, 960}, DELAY_TICKS[4] = {720, 960, 480, 720};
static const uint32_t FILTER_K24[3] = {13981013U, 5592405U, 2097152U}, FILTER_K30[3] = {894784853U, 357913941U, 134217728U};
static const uint16_t CRUSH[3] = {1U | 18U << 8, 3U | 20U << 8, 7U | 21U << 8};
static const uint8_t FILL_DRUMS[9] = {15, 11, 4}, BARS[3] = {1, 2, 4};
static const uint16_t PHASER_TICKS[3] = {3840, 960, 7680};

void punch_knobs_get(struct punch_knobs *k) { *k = knobs; }
unsigned punch_knobs_valid(const struct punch_knobs *k)
{
    for (unsigned e = 0; e < PUNCH_COUNT; ++e)
        if (k->k3[e] >= K3_COUNT[e] || k->k4[e] < K4_MIN[e] || k->k4[e] > K4_MAX[e]) return 0;
    return 1;
}
void punch_knobs_put(const struct punch_knobs *k)
{
    for (unsigned e = 0; e < PUNCH_COUNT; ++e) {
        knobs.k3[e] = k->k3[e] < K3_COUNT[e] ? k->k3[e] : PUNCH_KNOBS_DEFAULT.k3[e];
        knobs.k4[e] = k->k4[e] >= K4_MIN[e] && k->k4[e] <= K4_MAX[e] ? k->k4[e] : PUNCH_KNOBS_DEFAULT.k4[e];
    }
}
/* The effect whose key was pressed last among those down, by the presses themselves, since punch_poll
 * stamps the effects' starts after the knobs turn; PUNCH_COUNT when none is down. */
static unsigned last_down(void)
{
    uint32_t down = (held | spent) & PUNCH_ENABLED, newest = 0;
    unsigned last = PUNCH_COUNT;
    for (unsigned e = 0; e < PUNCH_COUNT; ++e)
        if ((down & BIT(e)) && (last == PUNCH_COUNT || pressed[e] > newest)) { newest = pressed[e]; last = e; }
    return last;
}
static char *put(char *at, const char *s) { while (*s) *at++ = *s++; return at; }
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
/* The effect's name and a space, or for the choices that are effects of their own on the other Franks
 * (Flam on Roll; Strip, Drop, Cut, Half-time and the Repeats on Fill) just that choice's: the last ones added, so
 * every choice a record already holds keeps its meaning. */
static unsigned own_name(unsigned e)
{
    return (e == PUNCH_ROLL && knobs.k3[e] == GEN_ROLL_FLAM) || (e == PUNCH_FILL && knobs.k3[e] > 2);
}
static char *put_choice(char *at, unsigned e)
{
    const char *n = K3_NAMES[e];
    for (unsigned i = knobs.k3[e]; i; --i) while (*n++ != '|') {}
    while (*n && *n != '|') *at++ = *n++;
    return at;
}
static char *put_effect(char *at, unsigned e)
{
    at = own_name(e) ? put_choice(at, e) : put(at, FX_NAME[e]);
    *at++ = ' ';
    return at;
}
unsigned punch_k3_turn(int detents, char notice[32])
{
    unsigned e = last_down();
    if (e == PUNCH_COUNT) return 0;
    knobs.k3[e] = (uint8_t)clamp(knobs.k3[e] + detents, 0, K3_COUNT[e] - 1);
    if (detents) unlatch &= ~BIT(e);
    *put_choice(own_name(e) ? notice : put_effect(notice, e), e) = 0;
    return 1;
}
unsigned punch_k4_turn(int detents, char notice[32])
{
    unsigned e = last_down();
    if (e == PUNCH_COUNT) return 0;
    char *at = put_effect(notice, e);
    if (detents) unlatch &= ~BIT(e);    /* a turn keeps a latch, Tape stop's too */
    /* Tape stop has no amount, nor have Strip, Drop, Cut, Half-time and the Repeats: always 100%, Fill's kept as it was. */
    if (!K4_STEP[e] || (e == PUNCH_FILL && own_name(e))) { put(at, "ALWAYS 100%")[0] = 0; return 1; }
    knobs.k4[e] = (uint8_t)clamp(knobs.k4[e] + detents * K4_STEP[e], K4_MIN[e], K4_MAX[e]);
    unsigned v = knobs.k4[e];
    if (e == PUNCH_FILL) at = put(at, v == 4 ? "BUSY" : v == 5 ? "BUSIER" : "BUSIEST");
    else {
        if (v >= 100) *at++ = '1';
        if (v >= 10) *at++ = (char)('0' + v / 10 % 10);
        *at++ = (char)('0' + v % 10);
        at = put(at, e == PUNCH_PDOWN || e == PUNCH_PUP ? " ST" : "%");
    }
    *at = 0;
    return 1;
}

static uint32_t frames(uint32_t ticks, unsigned tempo)
{
    return (uint32_t)(((uint64_t)ticks * 2646000U + tempo * TPQ / 2U) / (tempo * TPQ));
}
/* Along a 65-point table, at q in 256ths of a point. */
static int32_t along(const int32_t *t, uint32_t q)
{
    if (q >= 64U * 256U) return t[64];
    return t[q >> 8] + (int32_t)(((int64_t)(t[(q >> 8) + 1] - t[q >> 8]) * (int32_t)(q & 255U)) >> 8);
}
/* The filter's a1, a2, a3 and k for tan(pi f / rate) = g in Q24 and K3's resonance: a1 = 1 / (1 + g (g + k)). */
static void filter(int32_t g, unsigned res, uint32_t *out)
{
    int64_t den = (1LL << 24) + (((int64_t)g * (g + (int64_t)FILTER_K24[res])) >> 24);
    int64_t a1 = (1LL << 54) / den, a2 = (g * a1) >> 24, a3 = (g * a2) >> 24;
    out[0] = (uint32_t)a1; out[1] = (uint32_t)a2; out[2] = (uint32_t)a3; out[3] = FILTER_K30[res];
}
/* A sweep's place, in 256ths of a table point, ms after its press: across the table in a beat. */
static uint32_t sweep(uint32_t ms, unsigned tempo)
{
    uint64_t q = (uint64_t)ms * tempo * 64U * 256U / 60000U;
    return q > 64U * 256U ? 64U * 256U : (uint32_t)q;
}
/* The loop effect to play: the newest of those on, its instance the stamp of the press that started
 * it, so a press again starts it fresh. Its length, by K3, and the frames to the next 16th are taken
 * when it is chosen. */
static void choose(uint32_t on, const struct groove_view *v, unsigned tempo)
{
    uint32_t inst = 0, id = 0;
    for (unsigned e = 0; e < PUNCH_COUNT; ++e)
        if ((LOOPS & on & BIT(e)) && stamp[e] > inst) { inst = stamp[e]; id = e + 1U; }
    next[P_INST] = inst;
    next[P_ID] = id;
    if (!inst || inst == chosen) return;
    chosen = inst;
    uint32_t into = gen_play.tick % STEP;
    next[P_WAIT] = v->playing && into ? frames(STEP - into, tempo) : 0;
    if (id == PUNCH_TAPE + 1U) {
        uint32_t len = frames((knobs.k3[PUNCH_TAPE] + 1U) * 4U * TPQ, tempo), most = 3U * 2U * (TAPE - 64U);
        next[P_LEN] = len > most ? most : len ? len : 1;
        next[P_DU] = (uint32_t)((1ULL << 32) / next[P_LEN]);
    } else {
        uint32_t len = frames(LOOP_TICKS[knobs.k3[PUNCH_LOOP8]], tempo);
        next[P_LEN] = len > RING - SPARE ? RING - SPARE : len ? len : 1;
        next[P_DU] = 0;
    }
}

/* Pitch down and up step the kit's tune a whole semitone at a time, as the FM-1's sampler takes it,
 * K4's semitones (an octave unless turned) over K3's bars (2 unless turned). Each slot's tune when they began is kept, bit by bit in tune_kept; a Tune
 * knob turned meanwhile moves it. When they end every kept slot goes back to it exactly, whether or
 * not the bank is ready then (Tune belongs to the sampler, not to the bank), and a slot that can't be
 * read stays kept and is tried again next pass, so no shifted tune is ever left for SAVE or a kit's
 * kept values. A slot that gains a sample mid-shift is taken up then, from its own tune. */
static uint8_t tune_base[GEN_SLOTS], tune_last[GEN_SLOTS];
static uint32_t tune_kept, tune_moves, pitch_on;
static int tune_offset;

static unsigned tune_parameter(unsigned track, unsigned slot, unsigned *max)
{
    for (unsigned i = 0; i < groove_tone_count(track, slot); ++i) {
        const fm1_param_t *p = groove_tone_parameter(track, slot, i);
        if (p && !strcmp(p->name, "Tune")) { *max = p->max; return i; }
    }
    return GROOVE_TONE_PARAMS;
}
/* Every kept slot to its base plus offset; also every slot in take with a sample not kept yet. */
static void tune_set(int offset, uint32_t take)
{
    for (unsigned s = 0; s < GEN_SLOTS; ++s) {
        uint32_t bit = 1U << s;
        if (!(tune_kept & bit) && (!(take & bit) || !groove_samples_frames(s))) continue;
        unsigned track = GEN_SLOT_TRACK[s], max = 0, i = tune_parameter(track, s, &max);
        uint8_t values[GROOVE_TONE_PARAMS] = {0};
        if (i == GROOVE_TONE_PARAMS || groove_tone_copy(track, s, values) <= (int)i) continue;
        int now = values[i];
        if (!(tune_kept & bit)) { tune_base[s] = tune_last[s] = (uint8_t)now; tune_kept |= bit; }
        else if (now != tune_last[s]) {    /* the Tune knob moved it: that's the new base */
            int base = tune_base[s] + now - tune_last[s];
            tune_base[s] = (uint8_t)(base < 0 ? 0 : base > (int)max ? (int)max : base);
        }
        int want = tune_base[s] + offset;
        want = want < 0 ? 0 : want > (int)max ? (int)max : want;
        if (want != now) { groove_tone_edit(track, s, i, want - now); ++tune_moves; }
        tune_last[s] = (uint8_t)want;
    }
    tune_offset = offset;
}
void punch_pitch_neutral(void)
{
    if (!tune_kept) return;
    tune_set(0, 0);
    for (unsigned s = 0; s < GEN_SLOTS; ++s)
        if (tune_last[s] == tune_base[s]) tune_kept &= ~(1U << s);
    if (!tune_kept) tune_offset = 0;
}
void punch_pitch_forget(void) { tune_kept = 0; tune_offset = 0; }
uint32_t punch_tune_moves(void) { return tune_moves; }
void punch_eighth(void)
{
    if ((held | latched) & BIT(PUNCH_SPIN)) spin_beats = spin_beats + 1U;
}
/* The semitones the pitch keys on ask for now, rounded as Math.round does. */
static int semitones(uint32_t on, uint32_t now, unsigned tempo)
{
    int milli = 0;
    for (unsigned e = PUNCH_PDOWN; e <= PUNCH_PUP; ++e) {
        if (!(on & BIT(e))) continue;
        uint32_t span = BARS[knobs.k3[e]] * 4U * 60000U / tempo, ms = now - started[e];
        int m = (int)((uint64_t)(ms < span ? ms : span) * knobs.k4[e] * 1000U / span);
        milli += e == PUNCH_PDOWN ? -m : m;
    }
    return milli >= 0 ? (milli + 500) / 1000 : -((-milli + 499) / 1000);
}

void punch_reset(void)
{
    held = latched = spent = unlatch = was_on = counter = chosen = presses = 0;
    holding = used = 0;
    knobs = PUNCH_KNOBS_DEFAULT;
    tune_kept = 0; tune_offset = 0; pitch_on = 0;
    line_session = line_kind = 0; line_ticks = ECHO_TICKS[0];
    for (unsigned e = 0; e < PUNCH_COUNT; ++e) { stamp[e] = started[e] = pressed[e] = 0; fm1_led_set(14U + PUNCH_FIRST_KEY + e, 0); }
    lit = 0;
    for (unsigned i = 0; i < P_WORDS; ++i) next[i] = 0;
    gen_play_punch(0, 0, 0, GEN_ROLL_SNARE16, 100);
    gen_play_shape(GEN_SHAPE_NONE);
    next[P_LINE_D] = 720U * 128U;       /* a placeholder until the first pass works it out */
    shared_seq = shared_seq + 1U;
    FENCE();
    for (unsigned i = 0; i < P_WORDS; ++i) shared[i] = next[i];
    FENCE();
    shared_seq = shared_seq + 1U;
}

unsigned punch_poll(uint32_t now)
{
    struct groove_view v = {0};
    groove_get_view(GEN_TRACK_808, 0, &v);
    unsigned tempo = v.tempo ? v.tempo : 120, notice = 0;
    uint32_t on = held | latched, fresh = on & ~was_on;
    for (unsigned e = 0; e < PUNCH_COUNT; ++e)
        if (fresh & BIT(e)) { started[e] = now; stamp[e] = ++counter; }
    was_on = on;
    const uint8_t *k3 = knobs.k3, *k4 = knobs.k4;
    gen_play_punch(on & BIT(PUNCH_FILL) ? FILL_DRUMS[k3[PUNCH_FILL]] : 0, k4[PUNCH_FILL], !!(on & BIT(PUNCH_ROLL)), k3[PUNCH_ROLL], k4[PUNCH_ROLL]);
    gen_play_shape(on & BIT(PUNCH_FILL) && k3[PUNCH_FILL] > 2 ? k3[PUNCH_FILL] - 2U : GEN_SHAPE_NONE);
    /* The pitch keys need a kit: the 808's tune isn't in semitones. */
    if ((fresh & PITCH) && !gen_play.kit) notice = 1;
    pitch_on = gen_play.kit ? on & PITCH : 0;
    if (!pitch_on) punch_pitch_neutral();
    else tune_set(semitones(on, now, tempo), 0xFFU);
    choose(on, &v, tempo);
    next[P_TONE] = on & TONES;
    /* An idle filter waits at the start of its sweep, so a press never glides in from its end. */
    filter(along(PUNCH_LP_G, on & BIT(PUNCH_LP) ? sweep(now - started[PUNCH_LP], tempo) : 0), k3[PUNCH_LP], next + P_LP);
    filter(along(PUNCH_HP_G, on & BIT(PUNCH_HP) ? sweep(now - started[PUNCH_HP], tempo) : 0), k3[PUNCH_HP], next + P_HP);
    uint32_t period = PHASER_TICKS[k3[PUNCH_PHASER]];
    next[P_PHASER] = (uint32_t)along(PUNCH_PHASER_K, (gen_play.tick % period) * 64U * 256U / period);
    next[P_CRUSH] = CRUSH[k3[PUNCH_CRUSH]];
    next[P_CASS] = k3[PUNCH_CASSETTE];
    /* The line: a press of Echo or Delay that changes its kind or its delay starts a new session, its
     * time and Delay's character taken then; the delay in 22.05 kHz samples, halved while it would
     * outrun the line, Ping-pong's right side reading twice as far and Tape's wobble 50 samples more. */
    for (unsigned e = PUNCH_DELAY; e <= PUNCH_ECHO; e += PUNCH_ECHO - PUNCH_DELAY)
        if (fresh & BIT(e)) {
            uint32_t kind = e == PUNCH_ECHO ? L_ECHO : L_TAPE + k3[PUNCH_DELAY];
            uint32_t ticks = e == PUNCH_ECHO ? ECHO_TICKS[k3[PUNCH_ECHO]] : DELAY_TICKS[k3[PUNCH_DELAY]];
            if (kind != line_kind || ticks != line_ticks) { line_kind = kind; line_ticks = ticks; ++line_session; }
        }
    uint32_t d = frames(line_ticks, tempo) * 128U;
    while ((line_kind == L_PING ? 2U * d : d) + (line_kind == L_TAPE ? 50U << 8 : 0U) > (LINE - 4U) << 8) d >>= 1;
    next[P_LINE] = line_session; next[P_LINE_KIND] = line_kind; next[P_LINE_D] = d;
    /* Each wet amount from percent to 256ths, which the audio half glides to; Tape stop's is always all. */
    for (unsigned k = 0; k < T_COUNT; ++k) next[P_WET + k] = k4[TONE_EFFECT[k]] * 256U / 100U;
    next[P_WET + W_SPIN] = k4[PUNCH_SPIN] * 256U / 100U;
    next[P_WET + W_LOOP] = next[P_ID] == PUNCH_TAPE + 1U ? 256U : k4[PUNCH_LOOP8] * 256U / 100U;
    /* Spin: its press lines its turn up with the transport, or starts it there when it's stopped; a
     * turn changed while it's held carries on from where it is. Its 8ths come from the player while
     * the transport runs (punch_eighth). The far ear's most delay is 26 samples down to a 16th's turn
     * and shrinks with faster ones, so no turn bends the pitch more than a 16th's (dsp.js's spinEar). */
    uint32_t turn = SPIN_TURN[k3[PUNCH_SPIN]], slice = frames(60U, tempo);
    if (on & BIT(PUNCH_SPIN)) {
        if (fresh & BIT(PUNCH_SPIN)) {
            next[P_SPIN_PH0] = (uint32_t)(((uint64_t)((v.playing ? gen_play.tick : 0) % turn) << 32) / turn);
            next[P_SPIN_BASE] = spin_base;
        }
        next[P_SPIN] = stamp[PUNCH_SPIN];
    } else next[P_SPIN] = 0;
    next[P_SPIN_PLAY] = v.playing != 0;
    next[P_SPIN_DPH] = (uint32_t)(((uint64_t)tempo * 16U << 32) / (44100U * turn));
    next[P_SPIN_D8] = (uint32_t)(((uint64_t)tempo * 16U << 32) / (44100U * 480U));
    next[P_SPIN_EAR] = turn >= 240U ? 26U * 256U : 26U * 256U * turn / 240U;
    next[P_SPIN_SLICE] = slice < 32U ? 32U : slice > SPIN_BUF ? SPIN_BUF : slice;
    shared_seq = shared_seq + 1U;
    FENCE();
    for (unsigned i = 0; i < P_WORDS; ++i) shared[i] = next[i];
    FENCE();
    shared_seq = shared_seq + 1U;
    /* Each active effect's key lit, and nothing else; the pitch keys only with a kit, since on the
     * 808 they do nothing. */
    uint32_t want = (gen_play.kit ? on : on & ~PITCH) << PUNCH_FIRST_KEY, changed = want ^ lit;
    for (unsigned e = 0; e < PUNCH_COUNT; ++e)
        if (changed & BIT(PUNCH_FIRST_KEY + e)) fm1_led_set(14U + PUNCH_FIRST_KEY + e, (int)((want >> (PUNCH_FIRST_KEY + e)) & 1U));
    lit = want;
    return notice;
}
