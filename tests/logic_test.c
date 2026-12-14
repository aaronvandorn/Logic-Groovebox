/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Aaron van Dorn; built on Felucca (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* LOGIC GROOVEBOX host test (src/logic.c, src/logic_params.c): the four default tracks (RHYTHM on DRUM, MELODY on
 * ANALOG and LOFI, CHOIR on VOICE) through the real sequencer, voices and FX, rendered to a WAV.
 *   build/host/logic_test [OUT.wav] [BARS]
 * Checks: Logic Rhythm's default rack plays its known first bar; the melody tracks trigger on their gates and stay in
 * the key; the linked voice follows; the choir sings, its vowel moves; the FORM walks AABA with its key changes and a
 * vamp that leaves by its rule; a cue; stopping leaves no voice; the render has no clipping; the cost. */
#include <stdio.h>
#include <time.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define __attribute__(x)
#define memset felucca_memset
#define memcpy felucca_memcpy
#define memcmp felucca_memcmp
#include "felucca_tables.h"
#include "../firmware/bsp/chip/libc.c"
#undef memset
#undef memcpy
#undef memcmp
static struct { volatile uint32_t notes, buttons; } fm1_in;
#include "../firmware/src/core.h"
#include "../firmware/src/engines.c"
#include "../firmware/src/params.c"
#include "../firmware/src/mod.c"
#include "../firmware/src/voice.c"
#include "../firmware/src/slicer.c"
#include "../firmware/src/fx.c"
static void fm1_delay_ms(uint32_t ms) { (void)ms; }
#include "../firmware/bsp/chip/usb.c"
#include "../firmware/src/midi_uart.c"
#include "../firmware/src/song_chain.c"
#include "../firmware/src/seq.c"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void wav_hdr(FILE *f, uint32_t frames)
{
    uint32_t v;
    uint16_t a = 1, ch = 2, ba = 4, bits = 16;
    uint32_t sr = FS, br = FS * 4;
    fwrite("RIFF", 1, 4, f); v = 36 + frames * 4; fwrite(&v, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f); v = 16; fwrite(&v, 4, 1, f);
    fwrite(&a, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f);
    fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); v = frames * 4; fwrite(&v, 4, 1, f);
}

/* the power-on as felucca_init has it (the sound of each track: its engine's preset, as ui.c apply_preset_to) */
static void init_tracks(void)
{
    static const uint8_t FX_DEF[4] = {0, 24, 28, 36};
    uint32_t i, k;
    for (i = 0; i < G_COUNT; i++)
        song.g[i] = GP[i].def;
    for (k = 0; k < NTRK; k++) {
        track_t *t = &trk[k];
        const preset_t *p = &ENGINES[LG_TRK_DEF[k][0]]->presets[LG_TRK_DEF[k][1]];
        for (i = 0; i < P_E0; i++)
            t->p[i] = TP[i].def;
        for (i = 0; i < NSTEP; i++)
            t->step[i].time = ST_REST;
        t->eng_req = LG_TRK_DEF[k][0];
        t->preset = LG_TRK_DEF[k][1];
        for (i = 0; i < 8u; i++)
            t->p[P_E0 + i] = p->e[i];
        t->p[P_ATK] = p->env[0]; t->p[P_DEC] = p->env[1]; t->p[P_SUS] = p->env[2]; t->p[P_REL] = p->env[3];
        t->p[P_ED_FLT] = p->fenv;
        t->p[P_VOICE] = p->mono ? V_LEGATO : V_POLY;
        for (i = 0; i < 4u; i++)
            t->p[P_DIST + i] = (int16_t)(p->fx[i] ? p->fx[i] - 1 : FX_DEF[i]);
        t->engine = t->eng_req;
        eng_mem_claim(t);
    }
    song.master_q12 = 4096;
    lg_defaults();
}

static uint32_t busy(void)
{
    uint32_t p, i, n = 0;
    for (p = 0; p < NPART; p++)
        for (i = 0; i < NVOICE; i++)
            n += trk[p].v[i].active;
    return n;
}

int main(int argc, char **argv)
{
    /* Logic Rhythm's default rack, bar 1 (clocks 1 2 3 4 5 sixteenths, 8 at offset 4): KICK SNARE CLAP CH OH TOM RIM */
    static const uint16_t BAR1[7] = {0x1111, 0x1010, 0x8259, 0x5555, 0x1041, 0x9530, 0x8001};
    const char *out = argc > 1 ? argv[1] : "build/host/logic.wav";
    uint32_t bars = argc > 2 ? (uint32_t)atoi(argv[2]) : 48u;
    uint32_t frames, f, i, step_seen = 0xFFFFFFFFu, lanes[64][8], clips = 0, bmax = 0, notes_out_key = 0, notes = 0;
    uint32_t sec_bars[8] = {0}, sec_seq[64], nsec = 0, last_sec = 0xFFu, vowel_min = 999, vowel_max = 0, choir_on = 0;
    uint32_t cue_bar = 0, cue_left = 0;
    uint8_t last_note[NTRK] = {0};
    uint64_t t0, t1;
    struct timespec ts;
    FILE *w;
    double peak = 0;

    init_tracks();
    song.g[G_BPM] = 120;
    lg.fon = 1;                                     /* the BRIDGE chart: A A B A, B a vamp of 4..16 that leaves on 3 AND 5 */
    lg.sec[1][SE_BARS] = 4;
    lg.sec[1][SE_MAX] = 16;
    memset(lanes, 0, sizeof lanes);
    frames = bars * 2u * FS;                        /* 120 BPM: 2 s a bar */
    if (!(w = fopen(out, "wb"))) {
        printf("cannot write %s\n", out);
        return 1;
    }
    wav_hdr(w, frames);
    transport_req = 1;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    t0 = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
    for (f = 0; f < frames; f += CTL) {
        int32_t o[2 * CTL];
        uint32_t k, bar;
        mix_block(o, CTL);
        for (i = 0; i < CTL; i++) {
            int16_t s[2];
            int32_t l = o[2 * i], r = o[2 * i + 1];
            if (l >= 32700 || l <= -32700) clips++;
            if (fabs((double)l) > peak) peak = fabs((double)l);
            s[0] = (int16_t)(l > 32767 ? 32767 : l < -32768 ? -32768 : l);
            s[1] = (int16_t)(r > 32767 ? 32767 : r < -32768 ? -32768 : r);
            fwrite(s, 2, 2, w);
        }
        if (busy() > bmax) bmax = busy();
        if (!lgr.T)
            continue;
        k = (lgr.T - 1u) / 12u;                    /* the 1/16 last played */
        bar = (lgr.T - 1u) / 192u;
        if (k != step_seen) {
            step_seen = k;
            if (k < 64u)
                for (i = 0; i < lgr.tr[0].lane_n; i++) {
                    uint32_t l;
                    for (l = 0; l < 8u; l++)
                        if (DRUM_LANE_NOTE[l] == lgr.tr[0].lane_note[i])
                            lanes[k][l] = 1;
                }
        }
        if (bar != last_sec) {                     /* a new bar: a new place in the order is a section entered */
            last_sec = bar;
            if (lg.fon && (nsec == 0u || lgr.bar_in == 0u) && nsec < 64u)
                sec_seq[nsec++] = lgr.sec | bar << 8;
            sec_bars[lgr.sec & 7u]++;
        }
        for (i = 1; i < NTRK; i++) {               /* every new melody / choir note: in the key sounding then */
            uint8_t n = lgr.tr[i].n ? lgr.tr[i].note[0] : 0;
            if (n && n != last_note[i]) {
                notes++;
                if (!((lgr.abs >> (n % 12u)) & 1u)) notes_out_key++;
            }
            last_note[i] = n;
        }
        if (lgr.tr[3].n) choir_on++;
        if ((uint32_t)trk[3].p[P_E0] < vowel_min) vowel_min = (uint32_t)trk[3].p[P_E0];
        if ((uint32_t)trk[3].p[P_E0] > vowel_max) vowel_max = (uint32_t)trk[3].p[P_E0];
        if (bar == 36u && !cue_bar && lgr.T % 192u == 10u) {   /* NEXT, from the knob, in bar 37 */
            lgsel.cue = 1;
            lg_turned(LV_CUE);
            cue_bar = bar;
            cue_left = lgr.pos;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &ts);
    t1 = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
    fclose(w);

    /* the rhythm's first bar against Logic Rhythm's */
    for (i = 0; i < 7u; i++) {
        uint32_t s, got = 0;
        for (s = 0; s < 16u; s++)
            got |= lanes[s][i] << s;
        CHECK(got == BAR1[i], "%s bar 1: %04X, Logic Rhythm plays %04X", N_LANE[i], got, BAR1[i]);
    }
    printf("rhythm bar 1:\n");
    for (i = 0; i < 8u; i++) {
        uint32_t s;
        printf("  %-5s ", N_LANE[i]);
        for (s = 0; s < 16u; s++) putchar(lanes[s][i] ? 'x' : '.');
        putchar('\n');
    }
    printf("melody: T2 %u notes, T3 %u notes; choir sounding %u blocks; vowel %u..%u\n", lgr.tr[1].sc, lgr.tr[2].sc,
           choir_on, vowel_min, vowel_max);
    CHECK(lgr.tr[1].sc >= bars * 2u, "T2 played %u notes in %u bars", lgr.tr[1].sc, bars);
    CHECK(lgr.tr[2].sc >= bars * 2u, "T3 played %u notes in %u bars", lgr.tr[2].sc, bars);
    CHECK(notes > 0 && notes_out_key == 0, "%u of %u notes outside the key sounding", notes_out_key, notes);
    CHECK(choir_on > 1000u, "the choir hardly sang (%u blocks)", choir_on);
    CHECK(vowel_max > vowel_min + 30u, "the vowel hardly moved (%u..%u)", vowel_min, vowel_max);
    printf("form (section@bar):");
    for (i = 0; i < nsec; i++) printf(" %c@%u", 'A' + (sec_seq[i] & 0xFFu), sec_seq[i] >> 8);
    printf("\n");
    CHECK(nsec >= 4u && (sec_seq[0] & 0xFF) == 0u, "the form did not start on A");
    {   /* AABA: A 8 bars, A 8, B a vamp (4..16, leaves at the first bar n with n % 3 == 0 && n % 5 == 0, else 16) */
        uint32_t b_at = 0, a_after = 0;
        for (i = 0; i < nsec; i++) {
            if ((sec_seq[i] & 0xFF) == 1u && !b_at) b_at = sec_seq[i] >> 8;
            if ((sec_seq[i] & 0xFF) == 0u && b_at && !a_after) a_after = sec_seq[i] >> 8;
        }
        CHECK(b_at == 16u, "B came in at bar %u (16: after A 8 + A 8)", b_at);
        CHECK(a_after == 31u, "A came back at bar %u (31: B's vamp leaves on bar 15, 3 AND 5)", a_after);
    }
    CHECK(!cue_bar || lgr.pos != cue_left || nsec > 4u, "NEXT did not move the form");
    transport_req = 2;
    for (f = 0; f < 4u * FS; f += CTL) {
        int32_t o[2 * CTL];
        mix_block(o, CTL);
    }
    CHECK(busy() == 0u, "%u voices still sound 4 s after STOP", busy());
    CHECK(clips == 0u, "%u clipped samples", clips);
    {   /* every knob of the groovebox turned at random while it plays (and the tempo, the roles, charts, cues); then
         * STOP: nothing hangs, nothing sounds after */
        uint32_t it, hung;
        srand(7);
        transport_req = 1;
        for (it = 0; it < 6000u; it++) {
            int32_t o[2 * CTL];
            uint32_t b;
            if (it % 4u == 0u) {
                uint32_t id = (uint32_t)rand() % LV_COUNT;
                int16_t *vp;
                const param_desc_t *d;
                song.sel = (uint8_t)(rand() % NTRK);
                d = lg_desc(id, &vp);
                if (d && vp) {
                    *vp = (int16_t)(d->min + rand() % (d->max - d->min + 1));
                    lg_turned(id);
                }
            }
            if (it % 500u == 0u) song.g[G_BPM] = (int16_t)(40 + rand() % 201);
            if (it % 1500u == 750u) { transport_req = 2; }
            if (it % 1500u == 800u) { transport_req = 1; }
            for (b = 0; b < 8u; b++) mix_block(o, CTL);
        }
        transport_req = 2;
        for (f = 0; f < 2u * FS; f += CTL) {
            int32_t o[2 * CTL];
            mix_block(o, CTL);
        }
        hung = 0;                                   /* a held key (gate) is a hang; a long cymbal still ringing is not */
        {
            uint32_t p2, v2;
            for (p2 = 0; p2 < NPART; p2++)
                for (v2 = 0; v2 < NVOICE; v2++)
                    hung += trk[p2].v[v2].active && trk[p2].v[v2].gate;
        }
        if (hung) {
            uint32_t p2, v2;
            for (p2 = 0; p2 < NPART; p2++)
                for (v2 = 0; v2 < NVOICE; v2++)
                    if (trk[p2].v[v2].active)
                        printf("  left: T%u voice %u note %u gate %u stage %u env %d; role %d engine %u vmode %d nmono %u mono_note %u\n",
                               p2 + 1, v2, trk[p2].v[v2].note, trk[p2].v[v2].gate, trk[p2].v[v2].stage, trk[p2].v[v2].env,
                               lg.t[p2].role, trk[p2].engine, trk[p2].p[P_VOICE], trk[p2].nmono, trk[p2].mono_note);
        }
        CHECK(hung == 0u, "random knobs: %u voices still held 2 s after STOP", hung);
        printf("random knobs: 6000 turns over %u s of play, tempo 40..240, stops and starts: %s\n",
               6000u * 8u * CTL / FS, hung ? "voices left" : "clean");
    }
    printf("peak %.0f, voices at most %u, render %.2f x real time (host)\n", peak, bmax,
           (double)(t1 - t0) / 1e9 / ((double)frames / FS));
    printf("%s\n", fails ? "LOGIC: FAILED" : "LOGIC: ok");
    return fails != 0;
}
