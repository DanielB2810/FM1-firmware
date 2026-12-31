/* Schermen van de sequencer. Onderdeel van app.c, na de gewone scherm-hulpfuncties. */
#pragma once

/* ------------------------------------------------------------ scherm */
#define SQ_TOP (HEAD_H + GRAPH_H)           /* 126: daaronder de knoppen, als op de andere pagina's */

/* een rij van 16 stappen */
static void seq_cells(int x, int y, int h, uint32_t on, uint32_t hold, int muted, int cursor)
{
    int i;
    for (i = 0; i < SEQ_STEPS; i++) {
        const int cx = x + i * 11 + (i / 4) * 3;
        uint16_t c = (on >> i) & 1 ? (muted ? C_GRAY : C_HI) : C_LINE;
        if (sq.playing && i == sq.step) cv_rect(cx - 1, y - 1, 11, h + 2, C_WHITE);
        cv_rect(cx, y, 9, h, c);
        if ((hold >> i) & 1) cv_rect(cx - 2, y + h / 2 - 1, 11, 3, muted ? C_GRAY : C_HI);
        if (i == cursor) cv_rect(cx + 3, y + h / 2 - 1, 3, 3, (on >> i) & 1 ? C_BLACK : C_WHITE);
    }
}

static void seq_draw_grid(void)
{
    static const char *const TITLE[4] = {"", "SEQ: TRACKS", "909 DRUMS", "SYNTH TRACK"};
    char t[40];
    int i, k;

    cv_begin(240, 22, LCD_BG);
    t[0] = 0; cat(t, TITLE[su.page]);
    if (su.page == SQ_SYNTH) { cat(t, " "); cat(t, num(su.track + 1)); }
    if (su.dirty) cat(t, "*");
    cv_text(6, 2, &FONT_B, t, LCD_INK);
    t[0] = 0; cat(t, su.rec ? "REC " : ""); cat(t, sq.want_play ? "PLAY " : "STOP "); cat(t, num(sq.d.bpm));
    text_right(236, 2, &FONT_B, t, LCD_INK);
    if (ui.msg_until > plat_ms()) {
        cv_rect(0, 0, 240, 22, LCD_INK);
        i = cv_text(6, 2, &FONT_B, ui.msg[0], LCD_BG);
        cv_text(i + 8, 2, &FONT_B, ui.msg[1], LCD_BG);
    }
    cv_blit(0, 0);

    cv_begin(240, SQ_TOP - 22, C_BLACK);
    if (su.page == SQ_TRACKS) {
        for (i = 0; i < SEQ_TRACKS; i++) {
            const int y = 1 + i * 13, m = (sq.d.mute >> i) & 1;
            uint32_t on = 0, hold = 0;
            if (i == 0) for (k = 0; k < D9_NINST; k++) on |= sq.d.drum[k];
            else for (k = 0; k < SEQ_STEPS; k++) {
                const uint8_t n = sq.d.note[i - 1][k];
                if (n == SEQ_HOLD) hold |= 1u << k; else if (n) on |= 1u << k;
            }
            if (i == su.track) cv_rect(0, y - 1, 46, 13, C_LINE);
            t[0] = 0; cat(t, num(i + 1)); cat(t, i ? " SYN" : " DRM");
            cv_text(3, y - 1, &FONT_XS, t, m ? C_GRAY : C_WHITE);
            if (m) cv_text(36, y - 1, &FONT_XS, "M", C_HI);
            seq_cells(50, y, 10, on, hold, m, -1);
        }
    } else if (su.page == SQ_DRUM) {
        for (i = 0; i < D9_NINST; i++) {
            const int y = 2 + i * 17, m = ((sq.d.dmute >> i) & 1) | (sq.d.mute & 1);
            if (i == su.inst) cv_rect(0, y - 1, 46, 16, C_LINE);
            cv_text(4, y - 1, &FONT_B, INST[i], m ? C_GRAY : C_WHITE);
            if (m) cv_text(32, y, &FONT_XS, "M", C_HI);
            seq_cells(50, y, 14, sq.d.drum[i], 0, m, i == su.inst ? su.cursor : -1);
        }
    } else {
        for (i = 0; i < SEQ_SYNTHS; i++) {
            const int y = 2 + i * 14, m = (sq.d.mute >> (i + 1)) & 1;
            uint32_t on = 0, hold = 0;
            for (k = 0; k < SEQ_STEPS; k++) {
                const uint8_t n = sq.d.note[i][k];
                if (n == SEQ_HOLD) hold |= 1u << k; else if (n) on |= 1u << k;
            }
            if (i + 1 == su.track) cv_rect(0, y - 1, 46, 13, C_LINE);
            t[0] = 0; cat(t, num(i + 2)); cat(t, " P"); cat(t, num(sq.d.preset[i] + 1));
            cv_text(3, y - 1, &FONT_XS, t, m ? C_GRAY : C_WHITE);
            if (m) cv_text(37, y - 1, &FONT_XS, "M", C_HI);
            seq_cells(50, y, 11, on, hold, m, i + 1 == su.track ? su.cursor : -1);
        }
    }
    cv_blit(0, 22);
}

static void seq_draw_knobs(void)
{
    static const char *const HINTS[4] = {"", "WHITE 1-8: MUTE   SEQ: DRUMS", "WHITE: STEP  BLACK 1-6: MUTE  ALGO",
                                         "ALGO: TRACK  SELECT: STEP  SEQ: PAGE"};
    const char *title = su.page == SQ_TRACKS ? "MIXER" : su.page == SQ_DRUM ? INST[su.inst] : "STEP EDIT";
    char t[32];
    int i;

    cv_begin(240, PAGE_H, C_BLACK);
    cv_rect(0, 0, 240, 2, C_LINE);
    cv_text(6, 3, &FONT_B, title, C_WHITE);
    t[0] = 0;
    if (su.page == SQ_TRACKS) {                     /* belasting en gemiste blokken: zo meet je op het apparaat */
        cat(t, "CPU "); cat(t, num((int)plat_cpu_pct())); cat(t, "%  X "); cat(t, num((int)plat_xruns()));
    } else if (su.page == SQ_DRUM && sq.d.rev_send && !set.rev.on) cat(t, "REVERB OFF");
    else cat(t, su.rec ? "REC: KEYS" : "REC: OFF");
    text_right(236, 3, &FONT_B, t, C_GRAY);
    for (i = 0; i < 4; i++) {
        const param_t p = seq_param(i);
        const int cx = 3 + (i % 2) * 120, cy = 22 + (i / 2) * 38;
        const char digit[2] = {(char)('1' + i), 0};
        const char *val;
        const felucca_font_t *f = &FONT_M;
        if (!p.name[0]) continue;
        cv_rect(cx, cy + 2, 11, 13, C_LINE);
        cv_text(cx + 3, cy + 1, &FONT_XS, digit, C_WHITE);
        cv_text(cx + 15, cy, &FONT_B, p.name, C_GRAY);
        val = p.text ? p.text : num(p.value);
        if (text_w(f, val) > 116) f = &FONT_B;
        if (text_w(f, val) > 116) f = &FONT_XS;
        cv_text(cx + 2, cy + 14, f, val, C_HI);
    }
    cv_text((240 - text_w(&FONT_XS, HINTS[su.page])) / 2, PAGE_H - 15, &FONT_XS, HINTS[su.page], C_GRAY);
    cv_blit(0, SQ_TOP);
}
