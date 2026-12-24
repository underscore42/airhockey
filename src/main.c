/* main.c - Air Hockey for the Neo Geo Pocket Color
 * Studio So Not Kansai
 *
 * You: bottom mallet. CPU: top mallet. First to 3.
 * Each match opens with the ice resurfacer clearing the scuffed rink
 * (A skips it).
 *
 * Controls:
 *   D-pad   move the mallet (it has momentum)
 *   Roll the D-pad round in circles to wind up: the mallet speeds up
 *   and the next hit carries an extra kick. The mallet glows as it builds.
 *   A       start / continue
 *
 * Sprites: 0 puck, 1-4 your mallet, 5-8 CPU mallet, 9-16 banner text.
 * Planes:  scroll 1 = rink, scroll 2 = HUD and text (tile 0 = clear).
 */

#define CARTHDR_IMPL
#include "carthdr.h"
#include "ngpc.h"
#include "library.h"
#include "art.h"
#include "font.h"
#include "sound.h"
#include "hockey.h"

#define FONT_BG    40           /* font tiles 40..78                    */
#define WIN_GOALS  3

/* scroll palettes */
#define PAL_RINK   0            /* 1 ice, 2 boards, 3 red               */
#define PAL_LINES  1            /* 1 ice, 2 blue line, 3 net            */
#define PAL_DARK   2            /* text on ice                          */
#define PAL_LIGHT  3            /* text on the boards                   */
#define PAL_SCUFF  4            /* 1 ice, 2 scratches, 3 snow           */

/* sprite palettes - 0..3 only (4-7 wrap, see the dev notes) */
#define SPAL_PUCK  0
#define SPAL_YOU   1
#define SPAL_CPU   2
#define SPAL_TEXT  3

#define SPR_PUCK   0
#define SPR_YOU    1
#define SPR_CPU    5
#define SPR_TEXT   9
#define N_TEXT_SPR 8

#define ST_TITLE   0
#define ST_PLAY    1
#define ST_GOAL    2
#define ST_OVER    3
#define ST_ZAMB    4

#define ZAMB_SPEED 4            /* px per frame                          */
#define ZAMB_LANES 9            /* 16 px lanes covering rows 1..18       */

#define GOAL_PAUSE 90

u8 pad_cur, pad_prev, pad_press;

static u8  g_state;
static u16 st_timer;
static u8  frame_ctr;
static u8  score_p, score_c;
static u8  last_goal;           /* EV_GOAL_P / EV_GOAL_C */
static u8  glow_level;
static u8  guard_shown;
static s16 zamb_x;              /* sprite left edge, pixels */
static u8  zamb_lane;

/* ---------- rink ---------------------------------------------------- */

/* tile and palette for rink cell (x,y); scuff = pre-resurfacer ice */
static void rink_tile(u8 x, u8 y, u8 scuff, u16 *t, u8 *pal) {
    *t = T_ICE; *pal = PAL_RINK;
    if (scuff) { *t = T_SCUFF; *pal = PAL_SCUFF; }
    if (y == 9) { *t = T_CENTRE; *pal = PAL_RINK; }
    if (y == 4 || y == 14) { *t = T_BLUE; *pal = PAL_LINES; }
    if (y == 0 || y == 18) {
        *t = T_WALL; *pal = PAL_RINK;
        if (x >= 8 && x <= 11) { *t = T_NET; *pal = PAL_LINES; }
    }
    /* curved corners: 2x2 tiles each, 16 px radius */
    if (y == 1 || y == 2 || y == 16 || y == 17) {
        if (x == 2 || x == 3 || x == 16 || x == 17) {
            *pal = PAL_RINK;
            if (y <= 2 && x <= 3)  *t = (u16)(T_CTL0 + ((y - 1) << 1) + (x - 2));
            if (y <= 2 && x >= 16) *t = (u16)(T_CTR0 + ((y - 1) << 1) + (x - 16));
            if (y >= 16 && x <= 3) *t = (u16)(T_CBL0 + ((y - 16) << 1) + (x - 2));
            if (y >= 16 && x >= 16) *t = (u16)(T_CBR0 + ((y - 16) << 1) + (x - 16));
        }
    }
    if (x <= 1 || x >= 18) { *t = T_WALL; *pal = PAL_RINK; }
}

static void put_rink(u8 x, u8 y, u8 scuff) {
    u16 t;
    u8 pal;
    rink_tile(x, y, scuff, &t, &pal);
    PutTile(SCR_1_PLANE, pal, x, y, t);
}

static void draw_rink(u8 scuff) {
    u8 x, y;
    for (y = 0; y < 19; y++)
        for (x = 0; x < 20; x++)
            put_rink(x, y, scuff);
}

static void clear_text(void) {
    u8 x, y;
    for (y = 0; y < 19; y++)
        for (x = 0; x < 20; x++)
            PutTile(SCR_2_PLANE, 0, x, y, 0);
}

static void text2(u8 x, u8 y, u8 pal, const char *s) {
    while (*s) {
        PutTile(SCR_2_PLANE, pal, x, y, (u16)(FONT_BG + font_idx(*s)));
        x++; s++;
    }
}

static void text2_centre(u8 y, u8 pal, const char *s) {
    u8 n;
    const char *p;
    n = 0;
    p = s;
    while (*p) { n++; p++; }
    text2((u8)(10 - (n >> 1)), y, pal, s);
}

static void erase_row(u8 y) {
    u8 x;
    for (x = 2; x < 18; x++) PutTile(SCR_2_PLANE, 0, x, y, 0);
}

static void draw_scores(void) {
    /* left boards: CPU score up top, yours at the bottom */
    PutTile(SCR_2_PLANE, PAL_LIGHT, 0, 2, (u16)(FONT_BG + font_idx('C')));
    PutTile(SCR_2_PLANE, PAL_LIGHT, 0, 3, (u16)(FONT_BG + font_idx((char)('0' + score_c))));
    PutTile(SCR_2_PLANE, PAL_LIGHT, 0, 15, (u16)(FONT_BG + font_idx((char)('0' + score_p))));
    PutTile(SCR_2_PLANE, PAL_LIGHT, 0, 16, (u16)(FONT_BG + font_idx('P')));
}

/* ---------- sprites ------------------------------------------------- */

static void hide_all(void) {
    u8 i;
    for (i = 0; i < 64; i++) UnsetSprite(i);
}

static void draw_mallet(u8 spr, MALLET *m, u8 pal) {
    u8 x, y;
    x = (u8)((m->x >> 8) - 8);
    y = (u8)((m->y >> 8) - 8);
    SetSprite(spr,               T_MAL_TL, 0, x,             y,             pal);
    SetSprite((u8)(spr + 1),     T_MAL_TR, 0, (u8)(x + 8),   y,             pal);
    SetSprite((u8)(spr + 2),     T_MAL_BL, 0, x,             (u8)(y + 8),   pal);
    SetSprite((u8)(spr + 3),     T_MAL_BR, 0, (u8)(x + 8),   (u8)(y + 8),   pal);
}

static void draw_puck(void) {
    SetSprite(SPR_PUCK, T_PUCK, 0,
              (u8)((puck_x >> 8) - 4), (u8)((puck_y >> 8) - 4), SPAL_PUCK);
}

static void draw_field(void) {
    draw_puck();
    draw_mallet(SPR_YOU, &mal[SIDE_P], SPAL_YOU);
    draw_mallet(SPR_CPU, &mal[SIDE_C], SPAL_CPU);
}

/* your mallet warms from red to gold as the wind-up builds */
static void update_glow(void) {
    u8 lv;
    lv = (u8)(mal[SIDE_P].spin >> 4);           /* 0..3 */
    if (lv == glow_level) return;
    glow_level = lv;
    if (lv == 0)      SetColors(SPRITE_PLANE, SPAL_YOU, RGB(5,0,0), RGB(13,2,2),  RGB(15,10,10));
    else if (lv == 1) SetColors(SPRITE_PLANE, SPAL_YOU, RGB(6,1,0), RGB(15,6,2),  RGB(15,12,8));
    else if (lv == 2) SetColors(SPRITE_PLANE, SPAL_YOU, RGB(7,2,0), RGB(15,10,2), RGB(15,14,8));
    else              SetColors(SPRITE_PLANE, SPAL_YOU, RGB(8,4,0), RGB(15,14,4), RGB(15,15,15));
}

/* banner: up to 8 characters of sprite text centred on y */
static void banner(const char *s, u8 y) {
    u8 n, i, x;
    const char *p;
    n = 0;
    p = s;
    while (*p && n < N_TEXT_SPR) { n++; p++; }
    x = (u8)(80 - ((u16)n << 2));
    for (i = 0; i < N_TEXT_SPR; i++) {
        if (i < n && s[i] != ' ') {
            SetSprite((u8)(SPR_TEXT + i), (u16)(FONT_BG + font_idx(s[i])), 0,
                      (u8)(x + ((u16)i << 3)), y, SPAL_TEXT);
        } else {
            UnsetSprite((u8)(SPR_TEXT + i));
        }
    }
}

static void banner_off(void) {
    u8 i;
    for (i = 0; i < N_TEXT_SPR; i++) UnsetSprite((u8)(SPR_TEXT + i));
}

/* ---------- states -------------------------------------------------- */

static void enter_title(void) {
    g_state = ST_TITLE;
    st_timer = 0;
    hide_all();
    clear_text();
    text2_centre(3, PAL_DARK, "AIR HOCKEY");
    text2_centre(6, PAL_DARK, "FIRST TO 3");
    text2_centre(12, PAL_DARK, "ROLL THE PAD");
    text2_centre(13, PAL_DARK, "TO WIND UP");
    text2_centre(15, PAL_DARK, "SO NOT KANSAI");
}

/* ---------- ice resurfacer ----------------------------------------- */

static void zamb_colours(void) {
    SetColors(SPRITE_PLANE, SPAL_PUCK, RGB(1,2,6), RGB(15,15,15), RGB(8,9,11));
}

static void puck_colours(void) {
    SetColors(SPRITE_PLANE, SPAL_PUCK, RGB(1,1,1), RGB(3,3,4), RGB(9,9,10));
}

static void draw_zamb(void) {
    u16 base;
    u8 x, y;
    base = T_ZAMR0;
    if (zamb_lane & 1) base = T_ZAML0;
    x = (u8)zamb_x;
    y = (u8)(8 + ((u16)zamb_lane << 4));
    SetSprite(SPR_YOU,           base,           0, x,           y,           SPAL_PUCK);
    SetSprite((u8)(SPR_YOU + 1), (u16)(base + 1), 0, (u8)(x + 8), y,           SPAL_PUCK);
    SetSprite((u8)(SPR_YOU + 2), (u16)(base + 2), 0, x,           (u8)(y + 8), SPAL_PUCK);
    SetSprite((u8)(SPR_YOU + 3), (u16)(base + 3), 0, (u8)(x + 8), (u8)(y + 8), SPAL_PUCK);
}

/* lay fresh ice on the column just behind the machine */
static void zamb_clean(void) {
    s16 c;
    u8 row;
    if (zamb_lane & 1) c = (s16)((zamb_x + 16) >> 3);   /* heading left  */
    else               c = (s16)((zamb_x >> 3) - 1);    /* heading right */
    if (c < 2 || c > 17) return;
    row = (u8)(1 + ((u16)zamb_lane << 1));
    put_rink((u8)c, row, 0);
    if (row + 1 < 18) put_rink((u8)c, (u8)(row + 1), 0);
}

static void begin_play(void) {
    u8 i;
    for (i = 0; i < 4; i++) UnsetSprite((u8)(SPR_YOU + i));
    draw_rink(0);
    puck_colours();
    hk_serve(SIDE_P);
    draw_field();
    g_state = ST_PLAY;
}

static void upd_zamb(void) {
    if (pad_press & J_A) { begin_play(); return; }
    if (zamb_lane & 1) zamb_x = (s16)(zamb_x - ZAMB_SPEED);
    else               zamb_x = (s16)(zamb_x + ZAMB_SPEED);
    zamb_clean();
    if (zamb_x > 144 || zamb_x < 0) {
        /* end of the lane: clean the last columns, turn, drop a lane */
        if (zamb_x > 144) zamb_x = 144;
        else              zamb_x = 0;
        zamb_lane++;
        if (zamb_lane >= ZAMB_LANES) { begin_play(); return; }
    }
    draw_zamb();
}

static void start_match(void) {
    score_p = 0;
    score_c = 0;
    glow_level = 255;
    guard_shown = 0;
    hk_init();
    hk_set_cpu_acc(CPU_ACC0);
    clear_text();
    draw_scores();
    hide_all();
    update_glow();
    draw_rink(1);
    zamb_colours();
    zamb_x = 0;
    zamb_lane = 0;
    draw_zamb();
    g_state = ST_ZAMB;
}

static void upd_title(void) {
    st_timer++;
    if (st_timer & 32) text2_centre(10, PAL_DARK, "PRESS A");
    else               erase_row(10);
    if (pad_press & (J_A | J_OPTION)) start_match();
}

static void upd_play(void) {
    u8 ev;
    ev = hk_step(pad_cur, ai_pad());
    if (sfx_req) { PlaySound(sfx_req); sfx_req = 0; }
    update_glow();
    draw_field();
    if (guard_hits != guard_shown) {
        /* debug: the bounds guard caught the puck outside the rink */
        guard_shown = guard_hits;
        if (guard_shown > 9) guard_shown = 9;
        PutTile(SCR_2_PLANE, PAL_LIGHT, 19, 9,
                (u16)(FONT_BG + font_idx((char)('0' + guard_shown))));
        guard_hits = guard_shown;
    }
    if (ev != EV_NONE) {
        last_goal = ev;
        if (ev == EV_GOAL_P) score_p++;
        else                 score_c++;
        draw_scores();
        UnsetSprite(SPR_PUCK);
        PlaySound(SFX_GOAL);
        /* CPU gets a little quicker for each goal you score */
        hk_set_cpu_acc((u8)(CPU_ACC0 + ((u16)score_p << 2) + ((u16)score_p << 1)));
        g_state = ST_GOAL;
        st_timer = 0;
    }
}

static void upd_goal(void) {
    st_timer++;
    if (st_timer & 8) banner("GOAL", 68);
    else              banner_off();
    if (st_timer < GOAL_PAUSE) return;
    banner_off();
    if (score_p >= WIN_GOALS || score_c >= WIN_GOALS) {
        g_state = ST_OVER;
        st_timer = 0;
        if (score_p >= WIN_GOALS) PlaySound(SFX_WIN);
        else                      PlaySound(SFX_LOSE);
        return;
    }
    /* the side that conceded serves */
    if (last_goal == EV_GOAL_P) hk_serve(SIDE_C);
    else                        hk_serve(SIDE_P);
    draw_field();
    g_state = ST_PLAY;
}

static void upd_over(void) {
    st_timer++;
    if (score_p >= WIN_GOALS) banner("YOU WIN", 60);
    else                      banner("CPU WINS", 60);
    if (st_timer > 60) {
        if (st_timer & 32) text2_centre(11, PAL_DARK, "PRESS A");
        else               erase_row(11);
        if (pad_press & (J_A | J_OPTION)) enter_title();
    }
}

/* ---------- setup --------------------------------------------------- */

static void install_gfx(void) {
    static u16 blank[1][8];
    u8 i;
    for (i = 0; i < 8; i++) blank[0][i] = 0;
    InstallTileSetAt(blank, 8, 0);
    InstallTileSetAt(art_tiles, sizeof(art_tiles) / 2, ART_BASE);
    InstallTileSetAt(font_tiles, sizeof(font_tiles) / 2, FONT_BG);

    SetBackgroundColour(RGB(2, 3, 6));
    SetColors(SCR_1_PLANE, PAL_RINK,  RGB(13,15,15), RGB(2,3,6),  RGB(13,2,2));
    SetColors(SCR_1_PLANE, PAL_LINES, RGB(13,15,15), RGB(4,6,14), RGB(5,5,6));
    SetColors(SCR_1_PLANE, PAL_SCUFF, RGB(13,15,15), RGB(9,11,13), RGB(15,15,15));
    SetColors(SCR_2_PLANE, PAL_DARK,  RGB(2,3,6),    RGB(2,3,6),  RGB(2,3,6));
    SetColors(SCR_2_PLANE, PAL_LIGHT, RGB(15,15,15), RGB(15,15,15), RGB(15,15,15));

    SetColors(SPRITE_PLANE, SPAL_PUCK, RGB(1,1,1), RGB(3,3,4),   RGB(9,9,10));
    SetColors(SPRITE_PLANE, SPAL_YOU,  RGB(5,0,0), RGB(13,2,2),  RGB(15,10,10));
    SetColors(SPRITE_PLANE, SPAL_CPU,  RGB(0,1,5), RGB(2,5,14),  RGB(10,12,15));
    SetColors(SPRITE_PLANE, SPAL_TEXT, RGB(15,14,3), RGB(15,14,3), RGB(15,14,3));
}

void main(void) {
    InitNGPC();
    CpuSpeed(0);                 /* full 6.144 MHz: don't trust the gear the BIOS left */
    install_gfx();
    draw_rink(0);
    clear_text();
    pad_cur = 0; pad_prev = 0;
    enter_title();
    SwapPlanes();       /* same plane order as La Catrina */
    sound_init();       /* after graphics setup, as in La Catrina */

    while (1) {
        WaitVsync();
        frame_ctr++;
        pad_prev = pad_cur;
        pad_cur = JOYPAD & 0x7F;
        pad_press = pad_cur & (u8)(~pad_prev);

        if (g_state == ST_PLAY)       upd_play();
        else if (g_state == ST_GOAL)  upd_goal();
        else if (g_state == ST_OVER)  upd_over();
        else if (g_state == ST_ZAMB)  upd_zamb();
        else                          upd_title();
    }
}
