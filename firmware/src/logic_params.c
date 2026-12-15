/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Aaron van Dorn; built on Felucca (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* LOGIC GROOVEBOX: the state and the knob pages of the generative layer (logic.c plays it).
 *
 * A track's ROLE says who writes its notes:
 *   OFF     Felucca's step sequencer, as ever
 *   RHYTHM  Logic Rhythm: eight drum lanes (the DRUM engine's KICK .. BELL), each two clocks of the shared bank
 *           through a gate (AND OR XOR NAND NOR XNOR A !A), on the 1/16 grid, with an accent clock
 *   MELODY  Boolean Melody Machine: a voice triggered on the rising edge of clock A <gate> clock B, its pitch the
 *           sample-and-hold of an LFO quantized to the key, remembered in a pattern that changes by chance; it can
 *           follow another melody track's note by a consonant interval (LINK)
 *   CHOIR   Choir: a motif of notes and rests that mutates on each pass, a vowel sequence stepping with its notes
 *           (the VOICE engine's VOWL, gliding), and a harmony stack in the key
 * The bank of eight clocks and the key belong to the whole instrument. The FORM (Form Link): a chart of sections A-D,
 * each a root, a mode, a length (bars, or a vamp that leaves on a gate of two bar counts or by chance), a way in
 * (HARD, PIVOT, ANTICIPATE) and a feel (DENSITY, REGISTER, COLOR); while it is on every logic track takes its key from it.
 *
 * The knob pages are the SC_LOGIC scope of params.c: a page's ids are LV_* below; lg_desc resolves one to its value
 * through the selection knobs (lane, clock, section, place in the order). */

#define LG_NCLK 8u
#define LG_NLANE 8u
#define LG_NSEC 4u
#define LG_NORD 16u
#define LG_PPQ 48u                     /* logic ticks a quarter note */
enum { LR_OFF, LR_RHYTHM, LR_MELODY, LR_CHOIR, LR_N };
enum { LG_OFF, LG_AND, LG_OR, LG_XOR, LG_NAND, LG_NOR, LG_XNOR, LG_A, LG_NOTA, LG_NOPS };
enum { CM_DIV, CM_EUCL, CM_RAND, CM_N };
enum { ML_FIX, ML_GATE, ML_NEXT };
enum { CT_ARCH, CT_RISE, CT_FALL, CT_WAVE, CT_FREE };
enum { EN_HARD, EN_PIVOT, EN_ANTIC };
enum { VR_AND, VR_OR, VR_XOR, VR_CHANCE };
enum { SL_FIX, SL_VAMP };

static const char *const N_ROLE[] = {"OFF", "RHYTHM", "MELODY", "CHOIR"};
static const char *const N_LGOP[] = {"OFF", "AND", "OR", "XOR", "NAND", "NOR", "XNOR", "A", "!A"};
static const char *const N_LGSRC[] = {"I", "II", "III", "IV", "V", "VI", "VII", "VIII",
                                      "T1", "T2", "T3", "T4", "!T1", "!T2", "!T3", "!T4"};
static const char *const N_LGCLK[] = {"I", "II", "III", "IV", "V", "VI", "VII", "VIII"};
static const char *const N_LGRATE[] = {"1/32", "16T", "1/16", "8T", "1/8", "3/16", "1/4", "5/16", "3/8", "7/16",
                                       "1/2", "3/4", "1BAR", "2BAR"};
static const uint16_t LG_RATE_TICKS[] = {6, 8, 12, 16, 24, 36, 48, 60, 72, 84, 96, 144, 192, 384};
static const char *const N_CMODE[] = {"DIV", "EUCL", "RAND"};
static const char *const N_LANE[] = {"KICK", "SNARE", "CLAP", "CH", "OH", "TOM", "RIM", "BELL"};
static const char *const N_LWV[] = {"SIN", "SQR", "SAW", "RND"};
static const char *const N_MLEN[] = {"FIX", "GATE", "NEXT"};
static const char *const N_MLINK[] = {"OFF", "T1", "T2", "T3", "T4"};
static const char *const N_CONT[] = {"ARCH", "RISE", "FALL", "WAVE", "FREE"};
static const char *const N_CNOTE[] = {"1/16", "1/8", "1/4", "1/2", "MIX"};
/* the modes of Boolean Melody Machine and Form Link (FORM-LINK.md mode ids), as pitch-class masks */
static const char *const N_LGMODE[] = {"MAJ", "MIN", "DOR", "PHRY", "LYD", "MIX", "LOC", "PENT", "MPEN", "BLUES",
                                       "HMIN", "CHR"};
static const uint16_t LG_MODE_MASK[] = {
    0xAB5, /* MAJ   0 2 4 5 7 9 11 */
    0x5AD, /* MIN   0 2 3 5 7 8 10 */
    0x6AD, /* DOR   0 2 3 5 7 9 10 */
    0x5AB, /* PHRY  0 1 3 5 7 8 10 */
    0xAD5, /* LYD   0 2 4 6 7 9 11 */
    0x6B5, /* MIX   0 2 4 5 7 9 10 */
    0x56B, /* LOC   0 1 3 5 6 8 10 */
    0x295, /* PENT  0 2 4 7 9 */
    0x4A9, /* MPEN  0 3 5 7 10 */
    0x4E9, /* BLUES 0 3 5 6 7 10 */
    0x9AD, /* HMIN  0 2 3 5 7 8 11 */
    0xFFF, /* CHR */
};
/* each mode's color tone (Form Link's brightness: the raised 6th in Dorian, the #4 in Lydian, ..), a pitch class */
static const uint8_t LG_MODE_COLOR[] = {11, 8, 9, 1, 6, 10, 6, 9, 3, 6, 11, 1};
static const char *const N_ENTER[] = {"HARD", "PIVOT", "ANTIC"};
static const char *const N_SLEN[] = {"FIX", "VAMP"};
static const char *const N_VRULE[] = {"AND", "OR", "XOR", "CHNC"};
static const char *const N_SECT[] = {"A", "B", "C", "D", "-"};
static const char *const N_CHART[] = {"--", "BRIDGE", "COLORS", "VAMP"};
static const char *const N_LGGO[] = {"--", "CUE"};

/* ------------------------------------------------------------ state --- */
enum { LN_A, LN_OP, LN_B, LN_ACC, LN_VEL, LN_NUDGE, LN_N };
enum { ME_A, ME_OP, ME_B, ME_WAVE, ME_RATE, ME_PLEN, ME_CHNG, ME_OCT, ME_LMODE, ME_LEN, ME_LINK, ME_CPLX, ME_N };
enum { CH_LEN, CH_PEV, CH_REV, CH_CONT, CH_RANGE, CH_LEAP, CH_HARM, CH_NOTE, CH_VSTEP, CH_VEV, CH_VGL, CH_OPEN,
       CH_REST, CH_OCT, CH_N };
enum { CK_RATE, CK_MODE, CK_ROT, CK_STEPS, CK_PULSE, CK_N };
enum { SE_ROOT, SE_MODE, SE_BARS, SE_LEN, SE_MAX, SE_ENTER, SE_RULE, SE_A, SE_B, SE_DENS, SE_REG, SE_COL, SE_N };
typedef struct {
    int16_t role;
    int16_t lane[LG_NLANE][LN_N];
    int16_t acdiv, acofs;
    int16_t mel[ME_N];
    int16_t ch[CH_N];
} lg_track_t;
typedef struct {
    uint32_t magic;                    /* LG_MAGIC once lg_defaults ran (a stored copy: lg_unpack) */
    lg_track_t t[NTRK];
    int16_t clk[LG_NCLK][CK_N];
    int16_t fon, kroot, kmode, olen;
    int16_t order[LG_NORD];
    int16_t sec[LG_NSEC][SE_N];
} lg_state_t;
#define LG_MAGIC 0x4C47524Fu           /* "LGRO" */
static lg_state_t lg;
static struct { int16_t lane, clk, sec, opos, chart, cue; } lgsel;   /* the selection knobs (not stored) */
static volatile uint8_t lg_cue_req, lg_chart_req, lg_clk_dirty;

static uint32_t lg_role(const track_t *t) { uint32_t r = (uint32_t)lg.t[(uint32_t)(t - trk) % NTRK].role; return r < LR_N ? r : 0u; }
static int lg_owns(const track_t *t) { return lg.magic == LG_MAGIC && lg_role(t) != LR_OFF; }

/* --------------------------------------------------- the knob pages --- */
enum {
    LV_ROLE,
    LV_LANE, LV_LA, LV_LOP, LV_LB, LV_LACC, LV_LVEL, LV_LNUDGE, LV_ACDIV, LV_ACOFS,
    LV_MA, LV_MOP, LV_MB, LV_MWAVE, LV_MRATE, LV_MPLEN, LV_MCHNG, LV_MOCT, LV_MLMODE, LV_MLEN, LV_MLINK, LV_MCPLX,
    LV_CLEN, LV_CPEV, LV_CREV, LV_CCONT, LV_CRANGE, LV_CLEAP, LV_CHARM, LV_CNOTE, LV_CVSTEP, LV_CVEV, LV_CVGL,
    LV_COPEN, LV_CREST, LV_COCT,
    LV_CSEL, LV_CRATE, LV_CMODE, LV_CROT, LV_CSTEPS, LV_CPULSE,
    LV_FON, LV_KROOT, LV_KMODE, LV_CHART, LV_OLEN, LV_OPOS, LV_OSEC, LV_CUE,
    LV_SSEL, LV_SROOT, LV_SMODE, LV_SBARS, LV_SLEN, LV_SMAX, LV_SENTER, LV_SRULE, LV_SA, LV_SB, LV_SDENS, LV_SREG,
    LV_SCOL,
    LV_COUNT
};
#define LD(l, f, a, b, d) {l, f, a, b, d, 0, 0}
#define LE(l, n, d) {l, F_ENUM, 0, (int16_t)(NELEM(n) - 1), d, n, 0}
#define LU(l, a, b, d, u) {l, F_INT, a, b, d, 0, u}
static const param_desc_t LGD[LV_COUNT] = {
    [LV_ROLE] = LE("ROLE", N_ROLE, 0),
    [LV_LANE] = LE("VOICE", N_LANE, 0),
    [LV_LA] = LE("CLK A", N_LGSRC, 0),
    [LV_LOP] = LE("GATE", N_LGOP, LG_AND),
    [LV_LB] = LE("CLK B", N_LGSRC, 0),
    [LV_LACC] = {"ACC", F_ONOFF, 0, 1, 0, 0, 0},
    [LV_LVEL] = LD("VEL", F_PCT, 0, 127, 100),
    [LV_LNUDGE] = LU("NUDGE", -4, 4, 0, "STEP"),
    [LV_ACDIV] = LU("ACC", 1, 32, 16, "STEP"),
    [LV_ACOFS] = LU("OFFS", 0, 31, 8, "STEP"),
    [LV_MA] = LE("CLK A", N_LGSRC, 0),
    [LV_MOP] = LE("GATE", N_LGOP, LG_AND),
    [LV_MB] = LE("CLK B", N_LGSRC, 1),
    [LV_MWAVE] = LE("LFO", N_LWV, 0),
    [LV_MRATE] = LD("RATE", F_LFOHZ, 0, 127, 30),
    [LV_MPLEN] = LD("PATT", F_STEPS, 1, 16, 8),
    [LV_MCHNG] = LD("CHNG", F_PCT, 0, 100, 35),
    [LV_MOCT] = LU("OCT", -2, 2, 0, 0),
    [LV_MLMODE] = LE("LEN", N_MLEN, ML_FIX),
    [LV_MLEN] = LU("NOTE", 1, 16, 2, "/16"),
    [LV_MLINK] = LE("LINK", N_MLINK, 0),
    [LV_MCPLX] = LD("CPLX", F_PCT, 0, 100, 35),
    [LV_CLEN] = LD("MOTIF", F_STEPS, 2, 16, 8),
    [LV_CPEV] = LD("P-EV", F_PCT, 0, 100, 25),
    [LV_CREV] = LD("R-EV", F_PCT, 0, 100, 15),
    [LV_CCONT] = LE("SHAPE", N_CONT, CT_ARCH),
    [LV_CRANGE] = LU("RANGE", 1, 3, 2, "OCT"),
    [LV_CLEAP] = LD("LEAP", F_PCT, 0, 100, 25),
    [LV_CHARM] = LD("HARM", F_PCT, 0, 100, 30),
    [LV_CNOTE] = LE("NOTES", N_CNOTE, 4),
    [LV_CVSTEP] = LD("VSTEP", F_STEPS, 2, 16, 5),
    [LV_CVEV] = LD("V-EV", F_PCT, 0, 100, 30),
    [LV_CVGL] = LD("GLIDE", F_TIME, 0, 127, 70),
    [LV_COPEN] = LD("OPEN", F_PCT, 0, 100, 50),
    [LV_CREST] = LD("REST", F_PCT, 0, 100, 15),
    [LV_COCT] = LU("OCT", -2, 2, 0, 0),
    [LV_CSEL] = LE("CLOCK", N_LGCLK, 0),
    [LV_CRATE] = LE("RATE", N_LGRATE, 2),
    [LV_CMODE] = LE("MODE", N_CMODE, CM_DIV),
    [LV_CROT] = LU("ROT", 0, 31, 0, "/16"),
    [LV_CSTEPS] = LD("STEPS", F_STEPS, 1, 32, 8),
    [LV_CPULSE] = LU("HITS", 0, 32, 5, 0),
    [LV_FON] = {"FORM", F_ONOFF, 0, 1, 0, 0, 0},
    [LV_KROOT] = LD("KEY", F_NOTE, 0, 11, 0),
    [LV_KMODE] = LE("MODE", N_LGMODE, 2),
    [LV_CHART] = LE("CHART", N_CHART, 0),
    [LV_OLEN] = LU("ORDER", 1, 16, 4, 0),
    [LV_OPOS] = LU("PLACE", 1, 16, 1, 0),
    [LV_OSEC] = LE("SECT", N_SECT, 0),
    [LV_CUE] = LE("NEXT", N_LGGO, 0),
    [LV_SSEL] = LE("SECT", N_SECT, 0),
    [LV_SROOT] = LD("ROOT", F_NOTE, 0, 11, 2),
    [LV_SMODE] = LE("MODE", N_LGMODE, 2),
    [LV_SBARS] = LU("BARS", 1, 64, 8, "BAR"),
    [LV_SLEN] = LE("LEN", N_SLEN, SL_FIX),
    [LV_SMAX] = LU("MAX", 1, 64, 16, "BAR"),
    [LV_SENTER] = LE("ENTER", N_ENTER, EN_HARD),
    [LV_SRULE] = LE("RULE", N_VRULE, VR_AND),
    [LV_SA] = LU("A", 1, 16, 3, 0),
    [LV_SB] = LU("B", 1, 16, 5, 0),
    [LV_SDENS] = LD("DENS", F_PCT, 0, 100, 50),
    [LV_SREG] = LD("REG", F_PCT, 0, 100, 50),
    [LV_SCOL] = LD("COLOR", F_PCT, 0, 100, 50),
};
#undef LD
#undef LE
#undef LU

/* the value id stands for (the selected track's, lane's, clock's, section's), and its descriptor */
static const param_desc_t *lg_desc(uint32_t id, int16_t **valp)
{
    lg_track_t *t = &lg.t[song.sel % NTRK];
    uint32_t ln = (uint32_t)lgsel.lane % LG_NLANE, ck = (uint32_t)lgsel.clk % LG_NCLK, sc = (uint32_t)lgsel.sec % LG_NSEC;
    int16_t *p = 0;
    if (id >= LV_COUNT) {
        *valp = 0;
        return 0;
    }
    if (id == LV_ROLE) p = &t->role;
    else if (id == LV_LANE) p = &lgsel.lane;
    else if (id >= LV_LA && id <= LV_LNUDGE) p = &t->lane[ln][id - LV_LA];
    else if (id == LV_ACDIV) p = &t->acdiv;
    else if (id == LV_ACOFS) p = &t->acofs;
    else if (id >= LV_MA && id <= LV_MCPLX) p = &t->mel[id - LV_MA];
    else if (id >= LV_CLEN && id <= LV_COCT) p = &t->ch[id - LV_CLEN];
    else if (id == LV_CSEL) p = &lgsel.clk;
    else if (id >= LV_CRATE && id <= LV_CPULSE) p = &lg.clk[ck][id - LV_CRATE];
    else if (id == LV_FON) p = &lg.fon;
    else if (id == LV_KROOT) p = &lg.kroot;
    else if (id == LV_KMODE) p = &lg.kmode;
    else if (id == LV_CHART) p = &lgsel.chart;
    else if (id == LV_OLEN) p = &lg.olen;
    else if (id == LV_OPOS) p = &lgsel.opos;
    else if (id == LV_OSEC) p = &lg.order[(uint32_t)(lgsel.opos - 1) % LG_NORD];
    else if (id == LV_CUE) p = &lgsel.cue;
    else if (id == LV_SSEL) p = &lgsel.sec;
    else if (id >= LV_SROOT && id <= LV_SCOL) p = &lg.sec[sc][id - LV_SROOT];
    *valp = p;
    return &LGD[id];
}

/* a turn of a logic knob happened (ui_input.c): what it starts */
static void lg_turned(uint32_t id)
{
    if (id >= LV_CRATE && id <= LV_CPULSE)
        lg_clk_dirty = 1;                                  /* the clock's pattern is drawn again (logic.c) */
    if (id == LV_OPOS && lgsel.opos > lg.olen)
        lgsel.opos = lg.olen;
    if (id == LV_CUE && lgsel.cue) {
        lg_cue_req = 1;                                    /* NEXT: leave the section after the next bar */
        lgsel.cue = 0;
    }
    if (id == LV_CHART && lgsel.chart)
        lg_chart_req = (uint8_t)lgsel.chart;               /* the chart picked is loaded (logic.c) */
}

/* the pages a track's ROLE shows (ui.c page_visible): LOGIC always; the rest by role */
static int lg_page_visible(const uint8_t *ids)
{
    uint32_t r = lg_role(TSEL), id = ids[0];
    if (id == LV_ROLE)
        return 1;
    if (id >= LV_LANE && id <= LV_ACOFS) return r == LR_RHYTHM;
    if (id >= LV_MA && id <= LV_MCPLX) return r == LR_MELODY;
    if (id >= LV_CLEN && id <= LV_COCT) return r == LR_CHOIR;
    return 1;
}
