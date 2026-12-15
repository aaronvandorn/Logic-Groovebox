/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Aaron van Dorn; built on Felucca (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* LOGIC GROOVEBOX: the generative layer (logic_params.c: the state, the roles, the pages).
 *
 * Time: LG_PPQ ticks a quarter note from PLAY, counted from the sequencer's samples (seq_n: the internal clock or the
 * external one), checked every audio block (128 samples): an event is never more than a block late. The clocks, the
 * gates and the form are pure functions of the tick, so every track stays locked to the others and to the bar.
 *
 *   clock c   rate L ticks a step, ROT sixteenths late; DIV: every step, EUCL: STEPS with HITS spread evenly, RAND: STEPS
 *             with HITS at fixed random places (drawn again when its knobs move). Its gate is high for the first half
 *             of an active step; its edge is the start of one
 *   RHYTHM    on every 1/16: lane out = A <gate> B of the clocks' edges (as Logic Rhythm: NAND plays every 1/16 where
 *             not both fire), NUDGE reads the logic that many 1/16 earlier, the accent clock (every ACC 1/16 at OFFS)
 *             makes an ACC lane's hits louder and its others softer
 *   MELODY    on every tick: a rising edge of A <gate> B (the clocks' gate levels, or another track's) plays a note: the
 *             pattern's note on this step, or (CHNG, by chance) a new one: the LFO sampled and quantized to the key over
 *             two octaves, or with LINK a consonant interval over the linked track's last note. LEN: FIX a note value,
 *             GATE while the gate stays high, NEXT until the next note
 *   CHOIR     on every 1/16: the motif's slots play in turn (a note, its length, or a rest); each pass ends with the
 *             motif mutating (P-EV the pitches, R-EV the rhythm); every note steps the vowel sequence (the VOICE engine's
 *             VOWL, gliding there in GLIDE), long notes open toward A / O (OPEN); HARM stacks voices in the key
 *   FORM      at every bar: the section's key, its last bar decided at its start (Form Link's rules), PIVOT's first bar
 *             on the tones the two scales share, ANTIC's last beat already in the next key, NEXT (cue) leaves after the
 *             next bar; DENSITY moves the gates a step narrower or wider on some bars, REGISTER an octave, COLOR the
 *             melody toward the mode's color tone (or the root and fifth), the choir's vowels open or close, the accents */

_Static_assert(FS == 44100, "logic.c: the LFO's increment is worked out for 44.1 kHz");
static struct {
    uint32_t acc, T;                   /* samples x LG_PPQ into the tick; ticks since PLAY */
    uint8_t running;
    uint32_t rnd;
    uint32_t pat[LG_NCLK];             /* RAND / EUCL patterns, bit i = step i */
    uint16_t sig[LG_NCLK];             /* the knobs they were drawn with */
    /* the key now: root, the mode's mask (relative), the pitch classes notes snap to (absolute) */
    uint8_t root, mode;
    uint16_t abs;
    /* the form */
    uint8_t pos, sec, bar_in, last, cue, first;
    uint8_t dens, reg, col;            /* the feel, 0..100 */
    struct {
        uint8_t prev, gate, n, lane_n;
        uint8_t note[4];               /* sounding: melody / choir notes */
        uint8_t lane_note[LG_NLANE];   /* sounding: the rhythm's hits */
        uint32_t off;                  /* samples to the note-off, 0 none */
        int8_t shift;                  /* DENSITY: the gate a step narrower (-1) or wider (+1) this bar */
        uint32_t lfo, lfo_cyc;
        int16_t patt[16];              /* MELODY: the pattern's notes (-1 none) */
        uint16_t sc;                   /* triggers since PLAY */
        uint8_t last;
        /* CHOIR */
        int8_t deg[16];
        uint8_t len[16];
        uint16_t rest;                 /* bit i: slot i rests */
        uint8_t slot, left, mlen;
        uint8_t vv[16], vstep, vlen;
        int32_t vcur, vtgt;            /* the vowel, << 8 */
        uint8_t made;
        uint8_t role_was;              /* the role last block: a change lets go of what it played */
    } tr[NTRK];
} lgr;

static uint32_t lg_rand(void)
{
    uint32_t x = lgr.rnd ? lgr.rnd : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return lgr.rnd = x;
}
static uint32_t lg_pct(uint32_t p) { return lg_rand() % 100u < p; }   /* a chance of p % */
static int32_t lg_clamp(int32_t v, int32_t a, int32_t b) { return v < a ? a : v > b ? b : v; }
static uint32_t lg_rotl12(uint32_t m, uint32_t r) { r %= 12u; return ((m << r) | (m >> (12u - r))) & 0xFFFu; }
static uint32_t lg_pop(uint32_t m) { uint32_t n = 0; while (m) { n += m & 1u; m >>= 1; } return n; }

/* ------------------------------------------------------- defaults --- */
static const uint8_t LG_SEC_DEF[LG_NSEC][SE_N] = {    /* the HALF-STEP BRIDGE chart, C and D after it */
    {2, 2, 8, SL_FIX, 16, EN_HARD, VR_AND, 3, 5, 45, 50, 50},
    {3, 2, 4, SL_VAMP, 16, EN_PIVOT, VR_AND, 3, 5, 70, 65, 70},
    {9, 1, 8, SL_FIX, 16, EN_PIVOT, VR_AND, 3, 5, 50, 50, 50},
    {7, 5, 8, SL_FIX, 16, EN_HARD, VR_AND, 3, 5, 50, 50, 50},
};
static void lg_chart(uint32_t c)
{
    static const uint8_t CH[3][4][SE_N] = {
        {{2, 2, 8, SL_FIX, 16, EN_HARD, VR_AND, 3, 5, 45, 50, 50},        /* BRIDGE: AABA, D Dorian up to Eb Dorian */
         {3, 2, 4, SL_VAMP, 16, EN_PIVOT, VR_AND, 3, 5, 70, 65, 70},
         {9, 1, 8, SL_FIX, 16, EN_PIVOT, VR_AND, 3, 5, 50, 50, 50},
         {7, 5, 8, SL_FIX, 16, EN_HARD, VR_AND, 3, 5, 50, 50, 50}},
        {{0, 4, 8, SL_FIX, 16, EN_HARD, VR_AND, 3, 5, 50, 50, 70},        /* COLORS: C Lydian, A minor, E Phrygian */
         {9, 1, 8, SL_FIX, 16, EN_PIVOT, VR_AND, 3, 5, 40, 40, 40},
         {4, 3, 8, SL_FIX, 16, EN_PIVOT, VR_AND, 3, 5, 65, 55, 60},
         {7, 5, 8, SL_FIX, 16, EN_HARD, VR_AND, 3, 5, 50, 50, 50}},
        {{7, 5, 4, SL_VAMP, 32, EN_HARD, VR_CHANCE, 4, 5, 55, 50, 50},    /* VAMP: G Mixolydian open, a short F Lydian */
         {5, 4, 4, SL_FIX, 16, EN_ANTIC, VR_AND, 3, 5, 70, 60, 75},
         {9, 1, 8, SL_FIX, 16, EN_PIVOT, VR_AND, 3, 5, 50, 50, 50},
         {7, 5, 8, SL_FIX, 16, EN_HARD, VR_AND, 3, 5, 50, 50, 50}},
    };
    static const uint8_t ORD[3][5] = {{4, 0, 0, 1, 0}, {3, 0, 1, 2, 0}, {2, 0, 1, 0, 0}};   /* length, then A..D */
    uint32_t s, k;
    c = (c - 1u) % 3u;
    for (s = 0; s < LG_NSEC; s++)
        for (k = 0; k < SE_N; k++)
            lg.sec[s][k] = CH[c][s][k];
    lg.olen = ORD[c][0];
    for (k = 0; k < LG_NORD; k++)
        lg.order[k] = k < 4u ? ORD[c][1u + k] : 0;
    lg.fon = 1;
}

static void lg_defaults(void)
{
    /* Logic Rhythm's rack on the bank's first six clocks (1, 2, 3, 4, 5 sixteenths, 8 at offset 4) */
    static const int8_t LANE[LG_NLANE][3] = {{3, LG_AND, 0}, {5, LG_AND, 0}, {5, LG_XOR, 2}, {1, LG_AND, 0},
                                             {2, LG_AND, 1}, {4, LG_XOR, 3}, {4, LG_AND, 2}, {6, LG_OFF, 7}};
    static const uint8_t LVEL[LG_NLANE] = {115, 100, 75, 64, 58, 82, 64, 70};
    static const int8_t CLK[LG_NCLK][CK_N] = {{2, CM_DIV, 0, 8, 5}, {4, CM_DIV, 0, 8, 5}, {5, CM_DIV, 0, 8, 5},
                                             {6, CM_DIV, 0, 8, 5}, {7, CM_DIV, 0, 8, 5}, {10, CM_DIV, 4, 8, 5},
                                             {12, CM_DIV, 0, 8, 5}, {2, CM_EUCL, 0, 8, 5}};
    static const uint8_t ROLE[NTRK] = {LR_RHYTHM, LR_MELODY, LR_MELODY, LR_CHOIR};
    uint32_t i, k;
    memset(&lg, 0, sizeof lg);
    for (i = 0; i < NTRK; i++) {
        lg_track_t *t = &lg.t[i];
        t->role = ROLE[i];
        for (k = 0; k < LG_NLANE; k++) {
            t->lane[k][LN_A] = LANE[k][0];
            t->lane[k][LN_OP] = LANE[k][1];
            t->lane[k][LN_B] = LANE[k][2];
            t->lane[k][LN_VEL] = LVEL[k];
        }
        t->lane[1][LN_ACC] = 1;                            /* the snare takes the accent (Logic Rhythm's example) */
        t->acdiv = LGD[LV_ACDIV].def;
        t->acofs = LGD[LV_ACOFS].def;
        for (k = 0; k < ME_N; k++)
            t->mel[k] = LGD[LV_MA + k].def;
        for (k = 0; k < CH_N; k++)
            t->ch[k] = LGD[LV_CLEN + k].def;
    }
    /* T2 the low voice: a quarter AND the Euclid 5 of 8; T3 above it: eighths XOR 3/16, linked to T2 */
    lg.t[1].mel[ME_A] = 3; lg.t[1].mel[ME_OP] = LG_AND; lg.t[1].mel[ME_B] = 7; lg.t[1].mel[ME_OCT] = -1;
    lg.t[1].mel[ME_PLEN] = 8; lg.t[1].mel[ME_RATE] = 22;
    lg.t[2].mel[ME_A] = 1; lg.t[2].mel[ME_OP] = LG_XOR; lg.t[2].mel[ME_B] = 2; lg.t[2].mel[ME_OCT] = 1;
    lg.t[2].mel[ME_LINK] = 2; lg.t[2].mel[ME_PLEN] = 6; lg.t[2].mel[ME_WAVE] = 2; lg.t[2].mel[ME_RATE] = 45;
    for (i = 0; i < LG_NCLK; i++)
        for (k = 0; k < CK_N; k++)
            lg.clk[i][k] = CLK[i][k];
    lg.kroot = 2;                                          /* D Dorian */
    lg.kmode = 2;
    for (i = 0; i < LG_NSEC; i++)
        for (k = 0; k < SE_N; k++)
            lg.sec[i][k] = LG_SEC_DEF[i][k];
    lg.olen = 4;
    lg.order[2] = 1;                                       /* A A B A */
    lgsel.opos = 1;
    lg.magic = LG_MAGIC;
    lg_clk_dirty = 1;
}

/* the power-on sounds of the four tracks (felucca_init, in place of TRK_DEF's): engine, preset */
static const uint8_t LG_TRK_DEF[NTRK][2] = {{ENGI_DRUM, 0}, {0, 4}, {3, 0}, {5, 0}};   /* DRUM KIT, ANALOG ACID,
                                                                       * LOFI PULSE LD, VOICE CHOIR AAH */

/* --------------------------------------------------------- clocks --- */
static void lg_clk_build(uint32_t c)
{
    const int16_t *k = lg.clk[c];
    uint32_t n = (uint32_t)lg_clamp(k[CK_STEPS], 1, 32), h = (uint32_t)lg_clamp(k[CK_PULSE], 0, (int32_t)n), i, b = 0,
             p = 0, s;
    uint16_t sig = (uint16_t)(k[CK_MODE] << 12 | n << 6 | h);
    if (lgr.sig[c] == sig && lgr.pat[c])
        return;
    lgr.sig[c] = sig;
    if (k[CK_MODE] == CM_RAND) {                           /* HITS places out of STEPS, a fixed draw per clock */
        s = 0x2545F491u * (c + 1u) ^ (uint32_t)lg_rand();
        for (i = 0; i < h; i++) {
            uint32_t at;
            s = s * 1664525u + 1013904223u;
            at = (s >> 8) % n;
            while ((p >> at) & 1u)
                at = (at + 1u) % n;
            p |= 1u << at;
        }
    } else {                                               /* EUCL (Bresenham, as the apps' euclideanPattern) */
        for (i = 0; i < n; i++) {
            b += h;
            if (b >= n) {
                b -= n;
                p |= 1u << i;
            }
        }
    }
    lgr.pat[c] = p ? p : 1u;
}
/* clock c at tick T: its gate level, and *edge the start of an active step */
static int lg_clk(uint32_t c, uint32_t T, int *edge)
{
    const int16_t *k = lg.clk[c % LG_NCLK];
    int32_t L = LG_RATE_TICKS[(uint32_t)lg_clamp(k[CK_RATE], 0, (int32_t)NELEM(LG_RATE_TICKS) - 1)];
    int32_t x = (int32_t)T - lg_clamp(k[CK_ROT], 0, 31) * (int32_t)(LG_PPQ / 4u);   /* (32 bits: no 64-bit divide on
                                                                                    * the target; 2^31 ticks is months) */
    int32_t m = x >= 0 ? x / L : -((-x + L - 1) / L);
    int32_t within = (int32_t)(x - m * L);
    int on = 1;
    if (k[CK_MODE] != CM_DIV) {
        int32_t n = lg_clamp(k[CK_STEPS], 1, 32), at = (int32_t)(((m % n) + n) % n);
        on = (int)((lgr.pat[c % LG_NCLK] >> at) & 1u);
    }
    *edge = on && within == 0;
    return on && within < (L > 1 ? L / 2 : 1);
}
static int lg_gate(uint32_t op, int a, int b)
{
    switch (op) {
    case LG_AND: return a && b;
    case LG_OR: return a || b;
    case LG_XOR: return a != b;
    case LG_NAND: return !(a && b);
    case LG_NOR: return !(a || b);
    case LG_XNOR: return a == b;
    case LG_A: return a;
    case LG_NOTA: return !a;
    default: return 0;
    }
}
/* DENSITY's ladder: AND <-> XOR <-> OR, NOR <-> XNOR <-> NAND; the others stay */
static uint32_t lg_shift_op(uint32_t op, int32_t sh)
{
    static const uint8_t WIDE[LG_NOPS] = {LG_OFF, LG_XOR, LG_OR, LG_OR, LG_NAND, LG_XNOR, LG_NAND, LG_A, LG_NOTA};
    static const uint8_t NARROW[LG_NOPS] = {LG_OFF, LG_AND, LG_XOR, LG_AND, LG_XNOR, LG_NOR, LG_NOR, LG_A, LG_NOTA};
    op %= LG_NOPS;
    return sh > 0 ? WIDE[op] : sh < 0 ? NARROW[op] : op;
}

/* ------------------------------------------------------------ key --- */
static void lg_key(uint32_t root, uint32_t mode)
{
    lgr.root = (uint8_t)(root % 12u);
    lgr.mode = (uint8_t)(mode % NELEM(LG_MODE_MASK));
    lgr.abs = (uint16_t)lg_rotl12(LG_MODE_MASK[lgr.mode], lgr.root);
}
static uint32_t lg_abs_of(uint32_t root, uint32_t mode) { return lg_rotl12(LG_MODE_MASK[mode % NELEM(LG_MODE_MASK)], root); }
static int32_t lg_snap(int32_t n)                          /* onto the nearest pitch class sounding now (down first) */
{
    int32_t d;
    for (d = 0; d < 7; d++) {
        if ((lgr.abs >> (uint32_t)((n - d + 120) % 12)) & 1u) return n - d;
        if ((lgr.abs >> (uint32_t)((n + d + 120) % 12)) & 1u) return n + d;
    }
    return n;
}
/* scale degree d (0 = the root) of the mode, as semitones above the root */
static int32_t lg_degree(int32_t d)
{
    uint32_t m = LG_MODE_MASK[lgr.mode], ns = lg_pop(m), pc, k = 0, want;
    int32_t oct = d >= 0 ? d / (int32_t)ns : -((-d + (int32_t)ns - 1) / (int32_t)ns);
    want = (uint32_t)(d - oct * (int32_t)ns);
    for (pc = 0; pc < 12u; pc++)
        if ((m >> pc) & 1u) {
            if (k == want) break;
            k++;
        }
    return oct * 12 + (int32_t)pc;
}
static uint32_t lg_nscale(void) { return lg_pop(LG_MODE_MASK[lgr.mode]); }

/* ----------------------------------------------------------- form --- */
static const int16_t *lg_secp(void) { return lg.sec[lgr.sec % LG_NSEC]; }
static uint32_t lg_order_sec(uint32_t pos)
{
    uint32_t n = (uint32_t)lg_clamp(lg.olen, 1, LG_NORD), i;
    for (i = 0; i < n; i++) {
        uint32_t s = (uint32_t)lg.order[(pos + i) % n];
        if (s < LG_NSEC)
            return ((pos + i) % n) << 8 | s;
    }
    return 0;                                              /* every place "-": A */
}
static void lg_enter(uint32_t pos, int first)
{
    uint32_t ps = lg_order_sec(pos), olda = lgr.abs;
    const int16_t *s;
    lgr.pos = (uint8_t)(ps >> 8);
    lgr.sec = (uint8_t)(ps & 0xFFu);
    lgr.bar_in = 0;
    s = lg_secp();
    lg_key((uint32_t)s[SE_ROOT], (uint32_t)s[SE_MODE]);
    if (!first && s[SE_ENTER] == EN_PIVOT && lg_pop(olda & lgr.abs) >= 3u)
        lgr.abs = (uint16_t)(olda & lgr.abs);              /* the first bar on the shared tones */
    lgr.dens = (uint8_t)s[SE_DENS];
    lgr.reg = (uint8_t)s[SE_REG];
    lgr.col = (uint8_t)s[SE_COL];
}
static int lg_bar_last(void)                               /* at the start of a bar: is it the section's last */
{
    const int16_t *s = lg_secp();
    uint32_t n = lgr.bar_in + 1u, a, b;
    if (lgr.cue) {
        lgr.cue = 0;
        return 1;
    }
    if (s[SE_LEN] != SL_VAMP)
        return n >= (uint32_t)lg_clamp(s[SE_BARS], 1, 64);
    if (n >= (uint32_t)lg_clamp(s[SE_MAX], 1, 64))
        return 1;
    if (n < (uint32_t)lg_clamp(s[SE_BARS], 1, 64))
        return 0;
    a = (uint32_t)lg_clamp(s[SE_A], 1, 16);
    b = (uint32_t)lg_clamp(s[SE_B], 1, 16);
    switch (s[SE_RULE]) {
    case VR_OR: return n % a == 0u || n % b == 0u;
    case VR_XOR: return (n % a == 0u) != (n % b == 0u);
    case VR_CHANCE: return lg_pct(a * 5u);                 /* A x 5 % a bar */
    default: return n % a == 0u && n % b == 0u;
    }
}
static void lg_bar(uint32_t T)
{
    uint32_t i;
    if (!lg.fon) {
        lg_key((uint32_t)lg.kroot, (uint32_t)lg.kmode);
        lgr.dens = lgr.reg = lgr.col = 50;
    } else {
        if (lgr.first) {
            lg_enter(0, 1);
            lgr.first = 0;
        } else if (lgr.last) {
            lg_enter(lgr.pos + 1u, 0);
        } else {
            const int16_t *s = lg_secp();
            lgr.bar_in++;
            lg_key((uint32_t)s[SE_ROOT], (uint32_t)s[SE_MODE]);   /* (after PIVOT's bar, after ANTIC: the whole scale) */
        }
        lgr.last = (uint8_t)lg_bar_last();
    }
    (void)T;
    for (i = 0; i < NTRK; i++) {                           /* DENSITY: some bars a step narrower or wider */
        int32_t d = (int32_t)lgr.dens - 50;
        lgr.tr[i].shift = (int8_t)(d && lg_pct((uint32_t)(d < 0 ? -d : d)) ? (d > 0 ? 1 : -1) : 0);
    }
}
static void lg_anticipate(void)                           /* the last beat of a section entered by ANTIC */
{
    uint32_t ps;
    const int16_t *s;
    if (!lg.fon || !lgr.last)
        return;
    ps = lg_order_sec(lgr.pos + 1u);
    s = lg.sec[ps & 0xFFu];
    if (s[SE_ENTER] == EN_ANTIC)
        lgr.abs = (uint16_t)lg_abs_of((uint32_t)s[SE_ROOT], (uint32_t)s[SE_MODE]);
}
static int32_t lg_reg_oct(void) { return lgr.reg < 34u ? -1 : lgr.reg > 66u ? 1 : 0; }

/* ---------------------------------------------------------- notes --- */
static uint32_t lg_tick_samples(void) { return beat_samples() / LG_PPQ; }
static void lg_release(track_t *t)
{
    uint32_t k = (uint32_t)(t - trk), i;
    for (i = 0; i < lgr.tr[k].n; i++)
        trk_note_off(t, lgr.tr[k].note[i]);
    lgr.tr[k].n = 0;
    lgr.tr[k].off = 0;
}
static void lg_release_lanes(track_t *t)
{
    uint32_t k = (uint32_t)(t - trk), i;
    for (i = 0; i < lgr.tr[k].lane_n; i++)
        trk_note_off(t, lgr.tr[k].lane_note[i]);
    lgr.tr[k].lane_n = 0;
}
static void lg_play(track_t *t, uint32_t note, uint32_t vel, uint32_t ticks)
{
    uint32_t k = (uint32_t)(t - trk);
    note = (uint32_t)lg_clamp((int32_t)note, 0, 127);
    trk_note_on(t, note, vel);
    if (lgr.tr[k].n < 4u)
        lgr.tr[k].note[lgr.tr[k].n++] = (uint8_t)note;
    if (ticks)
        lgr.tr[k].off = ticks * lg_tick_samples();
}

/* --------------------------------------------------------- RHYTHM --- */
/* a clock's pulse at 1/16 step s from PLAY (the screen's rows A and B) */
static int lg_pulse(uint32_t src, int32_t s)
{
    int e = 0;
    if (src < LG_NCLK && s >= 0)
        lg_clk(src, (uint32_t)s * (LG_PPQ / 4u), &e);
    return e;
}
/* track k's lane l at 1/16 step s: does it play (A <gate> B of the pulses, NUDGE steps earlier, the gate moved by this
 * bar's DENSITY); *acc: on the accent clock. What logic.c plays and what the RHYTHM page draws (ui_graph.c) */
static int lg_lane_hit(uint32_t k, uint32_t l, uint32_t s, int *acc)
{
    const lg_track_t *c = &lg.t[k % NTRK];
    const int16_t *ln = c->lane[l % LG_NLANE];
    uint32_t op = lg_shift_op((uint32_t)ln[LN_OP], lgr.tr[k % NTRK].shift), ad = (uint32_t)lg_clamp(c->acdiv, 1, 32);
    int32_t at = (int32_t)s - ln[LN_NUDGE];
    if (acc)
        *acc = s % ad == (uint32_t)lg_clamp(c->acofs, 0, 31) % ad;
    if (op == LG_OFF || at < 0)
        return 0;
    return lg_gate(op, lg_pulse((uint32_t)ln[LN_A], at), lg_pulse((uint32_t)ln[LN_B], at));
}
static void lg_rhythm(track_t *t, const lg_track_t *c, uint32_t T)
{
    uint32_t k = (uint32_t)(t - trk), l, step = T / (LG_PPQ / 4u);
    int32_t boost = 130 + ((int32_t)lgr.col - 50) * 2 / 5;  /* COLOR: the accent 1.1 .. 1.5 */
    lg_release_lanes(t);
    for (l = 0; l < LG_NLANE; l++) {
        const int16_t *ln = c->lane[l];
        int accented, vel;
        if (!lg_lane_hit(k, l, step, &accented))
            continue;
        vel = ln[LN_VEL];
        if (ln[LN_ACC])
            vel = accented ? vel * boost / 100 : vel * 65 / 100;
        vel = lg_clamp(vel, 1, 127);
        trk_note_on(t, DRUM_LANE_NOTE[l], (uint32_t)vel);
        lgr.tr[k].lane_note[lgr.tr[k].lane_n++] = DRUM_LANE_NOTE[l];
    }
}

/* --------------------------------------------------------- MELODY --- */
static const int8_t LG_CONSON[13] = {0, 7, 12, 4, 3, 9, 5, 8, 2, 10, 11, 1, 6};   /* the apps' CONSONANCE_INTERVALS */
static uint32_t lg_lfo(uint32_t k, uint32_t wave)          /* the LFO now, 0..65535 */
{
    uint32_t ph = lgr.tr[k].lfo, x;
    switch (wave) {
    case 1: return ph < 0x80000000u ? 65535u : 0u;
    case 2: return ph >> 16;
    case 3: x = (lgr.tr[k].lfo_cyc + 1u) * 2654435761u ^ (k * 40503u); x ^= x >> 15; return (x * 2246822519u) >> 16;
    default: {                                                   /* sine, from a parabola: 0.5 + 0.5 sin */
        int32_t p = (int32_t)(ph >> 16) - 32768, y;              /* -32768..32767: -pi..pi */
        y = (p * (32768 - (p < 0 ? -p : p))) >> 13;              /* 4 x (1 - |x|): -32768..32768 */
        return (uint32_t)lg_clamp(32768 - y, 0, 65535);
    }
    }
}
static int32_t lg_color(int32_t n)                         /* COLOR: lean a fresh note */
{
    uint32_t c = lgr.col, pc;
    int32_t d, best = n;
    if (c > 66u && lg_pct((c - 66u) * 3u / 2u)) {          /* toward the mode's color tone */
        pc = (lgr.root + LG_MODE_COLOR[lgr.mode]) % 12u;
        if (!((lgr.abs >> pc) & 1u))
            return n;
        for (d = 0; d < 7; d++) {
            if ((uint32_t)((n - d + 120) % 12) == pc) return n - d;
            if ((uint32_t)((n + d + 120) % 12) == pc) return n + d;
        }
    } else if (c < 34u && lg_pct((34u - c) * 3u / 2u)) {   /* toward the root and the fifth */
        for (d = 0; d < 7; d++) {
            uint32_t a = (uint32_t)((n - d - (int32_t)lgr.root + 120) % 12), b = (uint32_t)((n + d - (int32_t)lgr.root + 120) % 12);
            if (a == 0u || a == 7u) { best = n - d; break; }
            if (b == 0u || b == 7u) { best = n + d; break; }
        }
    }
    return best;
}
static int32_t lg_draw(uint32_t k, const lg_track_t *c)
{
    uint32_t v = lg_lfo(k, (uint32_t)c->mel[ME_WAVE]), link = (uint32_t)c->mel[ME_LINK];
    if (link && link - 1u != k && lg.t[link - 1u].role == LR_MELODY) {   /* LINK: a consonance over its note */
        uint32_t lvl = (uint32_t)lg_clamp(c->mel[ME_CPLX], 0, 100) * 12u / 100u, i = v * (lvl + 1u) >> 16;
        int32_t base = lgr.tr[link - 1u].last ? lgr.tr[link - 1u].last : 60 + lgr.root;
        base -= (lg.t[link - 1u].mel[ME_OCT] + lg_reg_oct()) * 12;   /* (its note before its octave) */
        return lg_snap(base + LG_CONSON[i > lvl ? lvl : i]);
    } else {
        uint32_t ns = lg_nscale(), span = ns * 2u, d = v * span >> 16;
        int32_t n = 60 + lgr.root + lg_degree((int32_t)(d < span ? d : span - 1u));
        return lg_color(lg_snap(n));
    }
}
static void lg_melody_trigger(track_t *t, const lg_track_t *c)
{
    uint32_t k = (uint32_t)(t - trk), plen = (uint32_t)lg_clamp(c->mel[ME_PLEN], 1, 16), st = lgr.tr[k].sc % plen;
    uint32_t chng = (uint32_t)lg_clamp(c->mel[ME_CHNG], 0, 100), p = chng * chng / 100u;   /* ~ (CHNG/100)^2 */
    int32_t n = lgr.tr[k].patt[st];
    if (n < 0 || lg_pct(p))
        lgr.tr[k].patt[st] = (int16_t)(n = lg_draw(k, c));
    else
        n = lg_snap(n);                                    /* a kept note follows the key */
    lgr.tr[k].sc++;
    n += (c->mel[ME_OCT] + lg_reg_oct()) * 12;
    n = lg_clamp(n, 12, 120);
    if (c->mel[ME_LMODE] == ML_NEXT) {                     /* legato: the new note first */
        uint8_t old[4], on = lgr.tr[k].n, i;
        for (i = 0; i < on; i++) old[i] = lgr.tr[k].note[i];
        lgr.tr[k].n = 0;
        lg_play(t, (uint32_t)n, 100, 0);
        for (i = 0; i < on; i++)
            if (old[i] != (uint8_t)n)
                trk_note_off(t, old[i]);
    } else {
        lg_release(t);
        lg_play(t, (uint32_t)n, 100, c->mel[ME_LMODE] == ML_FIX ? (uint32_t)lg_clamp(c->mel[ME_LEN], 1, 16) * (LG_PPQ / 4u) : 0u);
    }
    lgr.tr[k].last = (uint8_t)n;
}
static int lg_src(uint32_t s, uint32_t T, int *edge)
{
    if (s < LG_NCLK)
        return lg_clk(s, T, edge);
    *edge = 0;
    s -= LG_NCLK;
    return s < NTRK ? lgr.tr[s].gate : s < 2u * NTRK ? !lgr.tr[s - NTRK].gate : 0;
}
static void lg_melody(track_t *t, const lg_track_t *c, uint32_t T)
{
    uint32_t k = (uint32_t)(t - trk), op = lg_shift_op((uint32_t)c->mel[ME_OP], lgr.tr[k].shift);
    int e, a = lg_src((uint32_t)c->mel[ME_A], T, &e), b = lg_src((uint32_t)c->mel[ME_B], T, &e);
    int g = lg_gate(op, a, b);
    if (g && !lgr.tr[k].prev)
        lg_melody_trigger(t, c);
    else if (!g && lgr.tr[k].prev && c->mel[ME_LMODE] == ML_GATE)
        lg_release(t);
    lgr.tr[k].prev = (uint8_t)g;
    lgr.tr[k].gate = (uint8_t)g;
}

/* ---------------------------------------------------------- CHOIR --- */
static uint32_t lg_choir_len(const lg_track_t *c)          /* a slot's length in 1/16 */
{
    static const uint8_t MIX[8] = {2, 2, 4, 4, 4, 8, 1, 6}, ONE[4] = {1, 2, 4, 8};
    uint32_t v = (uint32_t)lg_clamp(c->ch[CH_NOTE], 0, 4);
    return v < 4u ? ONE[v] : MIX[lg_rand() % 8u];
}
static int32_t lg_contour(const lg_track_t *c, uint32_t i, uint32_t n, uint32_t pool)   /* the shape's degree */
{
    int32_t x = (int32_t)(i * 1024u / (n > 1u ? n - 1u : 1u)), y;  /* 0..1024 */
    switch (c->ch[CH_CONT]) {
    case CT_RISE: y = x; break;
    case CT_FALL: y = 1024 - x; break;
    case CT_WAVE: y = x < 512 ? x * 2 : (1024 - x) * 2; y = y < 512 ? y * 2 : 2048 - y * 2; break;
    case CT_FREE: y = (int32_t)(lg_rand() % 1025u); break;
    default: y = x < 512 ? x * 2 : (1024 - x) * 2;           /* ARCH */
    }
    return y * (int32_t)(pool - 1u) / 1024;
}
static void lg_choir_slot_pitch(const lg_track_t *c, uint32_t k, uint32_t i, uint32_t n, uint32_t pool)
{
    int32_t want = lg_contour(c, i, n, pool), prev = i ? lgr.tr[k].deg[i - 1u] : want, d;
    if (!i) {
        lgr.tr[k].deg[0] = (int8_t)lg_clamp(want, 0, (int32_t)pool - 1);
        return;
    }
    if (lg_pct((uint32_t)lg_clamp(c->ch[CH_LEAP], 0, 100)))
        d = 2 + (int32_t)(lg_rand() % 3u);                 /* a leap, toward the shape */
    else
        d = 1;
    d = want > prev ? d : want < prev ? -d : (lg_rand() & 1u ? 1 : -1);
    lgr.tr[k].deg[i] = (int8_t)lg_clamp(prev + d, 0, (int32_t)pool - 1);
}
static uint32_t lg_pool(const lg_track_t *c) { return lg_nscale() * (uint32_t)lg_clamp(c->ch[CH_RANGE], 1, 3) + 1u; }
static void lg_choir_new(const lg_track_t *c, uint32_t k)
{
    uint32_t n = (uint32_t)lg_clamp(c->ch[CH_LEN], 2, 16), pool = lg_pool(c), i;
    lgr.tr[k].mlen = (uint8_t)n;
    lgr.tr[k].rest = 0;
    for (i = 0; i < 16u; i++) {
        lg_choir_slot_pitch(c, k, i < n ? i : n - 1u, n, pool);
        lgr.tr[k].len[i] = (uint8_t)lg_choir_len(c);
        if (i && lg_pct((uint32_t)lg_clamp(c->ch[CH_REST], 0, 100)))
            lgr.tr[k].rest |= (uint16_t)(1u << i);
    }
    lgr.tr[k].vlen = (uint8_t)lg_clamp(c->ch[CH_VSTEP], 2, 16);
    for (i = 0; i < 16u; i++)
        lgr.tr[k].vv[i] = (uint8_t)(lg_rand() % 128u);
    lgr.tr[k].made = 1;
}
static void lg_choir_evolve(const lg_track_t *c, uint32_t k)   /* a pass ended */
{
    uint32_t n = (uint32_t)lg_clamp(c->ch[CH_LEN], 2, 16), pool = lg_pool(c), i, pe = (uint32_t)c->ch[CH_PEV] / 2u,
             re = (uint32_t)c->ch[CH_REV] / 2u, ve = (uint32_t)c->ch[CH_VEV];
    int32_t rest = c->ch[CH_REST] + (50 - (int32_t)lgr.dens) / 2;   /* DENSITY: more or fewer rests */
    for (i = n > lgr.tr[k].mlen ? lgr.tr[k].mlen : n; i < n; i++)   /* MOTIF grew: new slots from the shape */
        lg_choir_slot_pitch(c, k, i, n, pool);
    lgr.tr[k].mlen = (uint8_t)n;
    for (i = 0; i < n; i++) {
        if (lg_pct(pe))
            lg_choir_slot_pitch(c, k, i, n, pool);
        lgr.tr[k].deg[i] = (int8_t)lg_clamp(lgr.tr[k].deg[i], 0, (int32_t)pool - 1);   /* (a smaller RANGE) */
        if (lg_pct(re)) {
            lgr.tr[k].len[i] = (uint8_t)lg_choir_len(c);
            lgr.tr[k].rest = (uint16_t)((lgr.tr[k].rest & ~(1u << i)) |
                                        (uint32_t)(i && lg_pct((uint32_t)lg_clamp(rest, 0, 90))) << i);
        }
    }
    lgr.tr[k].vlen = (uint8_t)lg_clamp(c->ch[CH_VSTEP], 2, 16);
    for (i = 0; i < 16u; i++)
        if (lg_pct(ve))
            lgr.tr[k].vv[i] = (uint8_t)(lg_rand() % 128u);
}
static uint32_t lg_vowel(const lg_track_t *c, uint32_t k, uint32_t len)   /* the next vowel, 0..127 (A E I O U) */
{
    uint32_t v = lgr.tr[k].vv[lgr.tr[k].vstep % 16u], open = (uint32_t)lg_clamp(c->ch[CH_OPEN], 0, 100), lo, hi;
    lgr.tr[k].vstep = (uint8_t)((lgr.tr[k].vstep + 1u) % (lgr.tr[k].vlen ? lgr.tr[k].vlen : 2u));
    lo = lgr.col > 50u ? 0u : (50u - lgr.col) * 2u * 80u / 100u;          /* COLOR: low o/u .. high a/e */
    hi = lgr.col < 50u ? 127u : 127u - (lgr.col - 50u) * 2u * 87u / 100u;
    v = lo + v * (hi - lo) / 127u;
    if (len >= 4u) {                                       /* a long note opens toward A or O */
        uint32_t t = v < 64u ? 0u : 95u;
        v = (uint32_t)((int32_t)v + ((int32_t)t - (int32_t)v) * (int32_t)open / 100);
    }
    return v;
}
static void lg_choir(track_t *t, const lg_track_t *c, uint32_t T)
{
    static const int8_t HARM[5][3] = {{7, 0, 0}, {4, 7, 0}, {2, 4, 0}, {2, 4, 5}, {2, 6, 8}};
    static const uint8_t HARM_N[5] = {1, 2, 2, 3, 3};
    uint32_t k = (uint32_t)(t - trk), i, s, len, h;
    int32_t base;
    (void)T;
    if (!lgr.tr[k].made)
        lg_choir_new(c, k);
    if (lgr.tr[k].left > 1u) {
        lgr.tr[k].left--;
        return;
    }
    if (lgr.tr[k].left == 1u) {                            /* the slot ended: the next */
        lgr.tr[k].slot++;
        if (lgr.tr[k].slot >= lgr.tr[k].mlen) {
            lgr.tr[k].slot = 0;
            lg_choir_evolve(c, k);
        }
    }
    s = lgr.tr[k].slot % 16u;
    len = lgr.tr[k].len[s] ? lgr.tr[k].len[s] : 2u;
    lgr.tr[k].left = (uint8_t)len;
    lg_release(t);
    if ((lgr.tr[k].rest >> s) & 1u)
        return;
    base = 48 + lgr.root + (c->ch[CH_OCT] + lg_reg_oct()) * 12;
    lgr.tr[k].vtgt = (int32_t)lg_vowel(c, k, len) << 8;
    lg_play(t, (uint32_t)lg_snap(base + lg_degree(lgr.tr[k].deg[s])), 92,
            len * (LG_PPQ / 4u) * 9u / 10u);                /* the gate 90 % */
    h = (uint32_t)lg_clamp(c->ch[CH_HARM], 0, 100);
    if (h >= 5u) {
        uint32_t lv = h * 5u / 101u;
        for (i = 0; i < HARM_N[lv]; i++) {
            int32_t n = lg_snap(base + lg_degree(lgr.tr[k].deg[s] + HARM[lv][i]));
            while (n > 84)
                n -= 12;                                   /* the top stays singable */
            lg_play(t, (uint32_t)n, 70, 0);
        }
    }
    lgr.tr[k].last = lgr.tr[k].note[0];
}
static void lg_choir_block(track_t *t, const lg_track_t *c, uint32_t n)   /* the vowel glides (every block) */
{
    uint32_t k = (uint32_t)(t - trk), ms10 = TIME_MS_X10[(uint32_t)lg_clamp(c->ch[CH_VGL], 0, 127)];
    int32_t cur = lgr.tr[k].vcur, tg = lgr.tr[k].vtgt, step;
    uint32_t span = ms10 * (FS / 100u) / 100u;             /* samples for the whole range */
    step = span > n ? (int32_t)((127u << 8) * n / span) : 127 << 8;   /* (n <= a block: 32 bits) */
    cur = cur < tg ? (cur + step > tg ? tg : cur + step) : (cur - step < tg ? tg : cur - step);
    lgr.tr[k].vcur = cur;
    t->p[P_E0] = (int16_t)(cur >> 8);                      /* VOWL of the VOICE engine (any engine's first value) */
}

/* ------------------------------------------------------ transport --- */
static void lg_start(void)                                 /* seq_start */
{
    uint32_t i, k;
    if (lg.magic != LG_MAGIC)
        return;
    lgr.T = 0;
    lgr.acc = beat_samples();                              /* tick 0 in the first block */
    lgr.running = 1;
    lgr.first = 1;
    lgr.last = 0;
    lgr.cue = 0;
    if (!lgr.rnd)
        lgr.rnd = 0x1234567u ^ fm1_ms;
    for (i = 0; i < NTRK; i++) {
        lgr.tr[i].prev = lgr.tr[i].gate = 0;
        lgr.tr[i].sc = 0;
        lgr.tr[i].slot = 0;
        lgr.tr[i].left = 0;
        lgr.tr[i].vstep = 0;
        lgr.tr[i].lfo = 0;
        lgr.tr[i].lfo_cyc = 0;
        lgr.tr[i].off = 0;
        lgr.tr[i].n = lgr.tr[i].lane_n = 0;
        for (k = 0; k < 16u; k++)
            if (lgr.tr[i].patt[k] == 0)
                lgr.tr[i].patt[k] = -1;                    /* (zeroed: never drawn) */
    }
}
static void lg_stop(void)                                  /* seq_stop */
{
    uint32_t i;
    if (!lgr.running)
        return;
    lgr.running = 0;
    for (i = 0; i < NTRK; i++) {
        lg_release(&trk[i]);
        lg_release_lanes(&trk[i]);
    }
}
static void lg_do_tick(uint32_t T)
{
    uint32_t i;
    if (T % (4u * LG_PPQ) == 0u)
        lg_bar(T);
    else if (T % (4u * LG_PPQ) == 3u * LG_PPQ)
        lg_anticipate();
    for (i = 0; i < NTRK; i++) {
        track_t *t = &trk[i];
        const lg_track_t *c = &lg.t[i];
        switch (lg_role(t)) {
        case LR_RHYTHM:
            if (T % (LG_PPQ / 4u) == 0u)
                lg_rhythm(t, c, T);
            break;
        case LR_MELODY:
            lg_melody(t, c, T);
            break;
        case LR_CHOIR:
            if (T % (LG_PPQ / 4u) == 0u)
                lg_choir(t, c, T);
            break;
        default:
            lgr.tr[i].gate = 0;
            break;
        }
    }
}
/* n samples on (events_block, after the sequencer): the requests of the UI, the note-offs due, the ticks due */
static void lg_tick(uint32_t n)
{
    uint32_t i, bs;
    if (lg.magic != LG_MAGIC)
        return;
    if (lg_chart_req) {
        lg_chart(lg_chart_req);
        lg_chart_req = 0;
    }
    if (lg_cue_req) {
        lgr.cue = 1;
        lg_cue_req = 0;
    }
    if (lg_clk_dirty) {
        lg_clk_dirty = 0;
        for (i = 0; i < LG_NCLK; i++) {
            lgr.sig[i] = 0xFFFFu;
            lg_clk_build(i);
        }
    }
    for (i = 0; i < NTRK; i++) {
        track_t *t = &trk[i];
        uint32_t r = lg_role(t);
        if (r != lgr.tr[i].role_was) {
            lg_release(t);
            lg_release_lanes(t);
            lgr.tr[i].role_was = (uint8_t)r;
            lgr.tr[i].prev = lgr.tr[i].gate = 0;
            lgr.tr[i].made = 0;
        }
        if (r == LR_MELODY) {                              /* the LFO runs from PLAY on (also stopped: a fresh draw) */
            uint32_t hz100 = LFO_HZ_X100[(uint32_t)lg_clamp(lg.t[i].mel[ME_RATE], 0, 127)];
            uint32_t was = lgr.tr[i].lfo;
            uint32_t x = n * hz100;                        /* 2^32 / (FS x 100) = 973.915 a sample and 0.01 Hz */
            lgr.tr[i].lfo += x * 973u + x * 915u / 1000u;
            if (lgr.tr[i].lfo < was)
                lgr.tr[i].lfo_cyc++;
        } else if (r == LR_CHOIR && lgr.running && ENGINES[t->engine % NENGINES] == &ENG_FORMANT) {
            lg_choir_block(t, &lg.t[i], n);
        }
        if (lgr.tr[i].off) {
            if (lgr.tr[i].off <= n)
                lg_release(t);
            else
                lgr.tr[i].off -= n;
        }
    }
    if (!song.playing || !lgr.running)
        return;
    bs = beat_samples();
    lgr.acc += n * LG_PPQ;
    while (lgr.acc >= bs) {
        lgr.acc -= bs;
        lg_do_tick(lgr.T++);
    }
}
