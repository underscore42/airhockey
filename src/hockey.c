/* hockey.c - Air Hockey physics core
 *
 * Built on La Catrina's phys.c: same 8.8 fixed point, same sub-stepping,
 * same sign-safe helpers and reflect-about-normal. No gravity; the puck
 * glides with a little friction instead.
 *
 * cc900 rules observed throughout (as in phys.c):
 *   - declarations at block start only
 *   - no ternary operators
 *   - no raw signed multiply/divide: Multiply32bit() for products,
 *     sign-handled helpers for shifts and division
 */

#include "ngpc.h"
#include "library.h"
#include "hockey.h"

#define SUBSTEPS   4
#define P_VMAX     1280       /* puck speed clamp, 5 px/frame           */
#define M_ACC_P    64         /* player mallet: top speed ~8*acc = 2 px/f */
#define HIT_D      11         /* PUCK_R + MAL_R                          */
#define HIT_D2     121
#define SPIN_ADD   6          /* per quarter-step of a pad roll          */
#define WALL_SFX_V 200        /* don't click on slow touches             */
#define AI_THINK   3          /* frames between CPU decisions            */
#define CR         16         /* rink corner radius, matches the art     */

/* pixel -> 8.8, computed in u16 so no 16-bit int overflow (cc900 int is
   16 bits: 140 << 8 does not fit a signed int) */
#define PX(n)      ((u16)((u16)(n) << 8))

u16 puck_x, puck_y;
s16 puck_vx, puck_vy;
MALLET mal[2];
u8 sfx_req;
u8 guard_hits;

static u8 hit_cool;
static u8 wall_cool;
static u8 frame_n;
static u8 ai_timer;
static u8 ai_latch;

/* pad (U=1 D=2 L=4 R=8) -> direction 0..7 clockwise from up, 255 none */
static const u8 dir_of[16] = {
    255,   0,   4, 255,   6,   7,   5, 255,
      2,   1,   3, 255, 255, 255, 255, 255
};

/* ---------- sign-safe helpers (from phys.c) ------------------------- */

static s16 sar16(s16 v, u8 n) {
    u16 m;
    if (v >= 0) {
        m = (u16)v;
        return (s16)(m >> n);
    }
    m = (u16)(-v);
    return (s16)(0 - (s16)(m >> n));
}

static s32 sar32(s32 v, u8 n) {
    u32 m;
    if (v >= 0) {
        m = (u32)v;
        return (s32)(m >> n);
    }
    m = (u32)(0 - v);
    return (s32)(0 - (s32)(m >> n));
}

static s32 sdiv32(s32 a, s32 b) {
    u32 ua, ub, q;
    u8 neg;
    neg = 0;
    if (a < 0) { ua = (u32)(0 - a); neg = 1; }
    else       { ua = (u32)a; }
    if (b < 0) { ub = (u32)(0 - b); neg = (u8)(1 - neg); }
    else       { ub = (u32)b; }
    if (ub == 0) return 0;
    q = ua / ub;
    if (neg) return (s32)(0 - (s32)q);
    return (s32)q;
}

static s16 clamp_pv(s16 v) {
    if (v >  P_VMAX) return  P_VMAX;
    if (v < -P_VMAX) return -P_VMAX;
    return v;
}

static s16 iabs16(s16 v) {
    if (v < 0) return (s16)(0 - v);
    return v;
}

/* integer sqrt for small d2 (contact checks only, d2 < 1024) */
static u8 isqrt8(u16 d2) {
    u8 r;
    r = 0;
    while ((u16)((u16)(r + 1) * (u16)(r + 1)) <= d2) r++;
    return r;
}

/* reflect puck velocity about integer normal (nx,ny), ~12% damping */
static void reflect(s16 nx, s16 ny) {
    s32 dot, nn, k;
    nn = Multiply32bit(nx, nx) + Multiply32bit(ny, ny);
    if (nn == 0) return;
    dot = Multiply32bit(puck_vx, nx) + Multiply32bit(puck_vy, ny);
    if (dot >= 0) return;                      /* already separating */
    k = sdiv32(Multiply32bit(dot, 512), nn);   /* 2*dot/nn in 8.8    */
    puck_vx = (s16)(puck_vx - (s16)sar32(Multiply32bit(k, nx), 8));
    puck_vy = (s16)(puck_vy - (s16)sar32(Multiply32bit(k, ny), 8));
    puck_vx = (s16)(puck_vx - sar16(puck_vx, 3));
    puck_vy = (s16)(puck_vy - sar16(puck_vy, 3));
}

static void wall_sound(s16 v) {
    if (wall_cool == 0 && iabs16(v) > WALL_SFX_V) {
        sfx_req = SFX_WALL;
        wall_cool = 4;
    }
}

/* ---------- puck vs rink -------------------------------------------- */

/* Curved corner: (cx,cy) is the arc centre. Anything further than lim
   from it is outside the arc: push it back onto the arc. Returns the
   integer outward normal in *nx,*ny (0,0 if no contact). */
static u8 arc(s16 px, s16 py, s16 cx, s16 cy, s16 lim,
              u16 *x, u16 *y, s16 *nx, s16 *ny) {
    s16 dx, dy;
    s32 d2;
    u8 d;
    *nx = 0; *ny = 0;
    dx = (s16)(px - cx);
    dy = (s16)(py - cy);
    d2 = Multiply32bit(dx, dx) + Multiply32bit(dy, dy);
    if (d2 <= Multiply32bit(lim, lim)) return 0;
    d = isqrt8((u16)d2);
    if ((u16)((u16)d * (u16)d) < (u16)d2) d++;  /* round up: lands inside */
    if (d == 0) return 0;
    *x = (u16)((s32)PX(cx) + sdiv32(Multiply32bit(dx, (s32)lim << 8), d));
    *y = (u16)((s32)PX(cy) + sdiv32(Multiply32bit(dy, (s32)lim << 8), d));
    *nx = dx; *ny = dy;
    return 1;
}

/* which corner arc (if any) applies at pixel (px,py); 0 = none */
static u8 corner_of(s16 px, s16 py, s16 *cx, s16 *cy) {
    u8 top, bot;
    top = 0; bot = 0;
    if (py < RINK_T + CR) top = 1;
    if (py > RINK_B - CR) bot = 1;
    if (!top && !bot) return 0;
    if (px < RINK_L + CR)      *cx = RINK_L + CR;
    else if (px > RINK_R - CR) *cx = RINK_R - CR;
    else return 0;
    if (top) *cy = RINK_T + CR;
    else     *cy = RINK_B - CR;
    return 1;
}

static void puck_corners(void) {
    s16 px, py, cx, cy, nx, ny;
    px = (s16)(puck_x >> 8);
    py = (s16)(puck_y >> 8);
    if (!corner_of(px, py, &cx, &cy)) return;
    if (arc(px, py, cx, cy, CR - PUCK_R, &puck_x, &puck_y, &nx, &ny)) {
        wall_sound((s16)(iabs16(puck_vx) + iabs16(puck_vy)));
        reflect((s16)(0 - nx), (s16)(0 - ny));
    }
}

/* keep the puck in the rink; returns EV_GOAL_* when it is fully in a net */
static u8 walls(void) {
    s16 px, py;
    u8 mouth;
    px = (s16)(puck_x >> 8);
    py = (s16)(puck_y >> 8);
    mouth = 0;
    if (px >= GOAL_L + PUCK_R && px <= GOAL_R - PUCK_R) mouth = 1;

    if (py < RINK_T + PUCK_R || py > RINK_B - PUCK_R) {
        if (mouth) {
            /* inside the goal: net side walls, then the goal test */
            if (py < RINK_T - PUCK_R) return EV_GOAL_P;
            if (py > RINK_B + PUCK_R) return EV_GOAL_C;
        } else if (py < RINK_T + PUCK_R) {
            puck_y = PX(RINK_T + PUCK_R);
            if (puck_vy < 0) {
                wall_sound(puck_vy);
                puck_vy = (s16)(0 - puck_vy);
                puck_vy = (s16)(puck_vy - sar16(puck_vy, 3));
            }
        } else {
            puck_y = PX(RINK_B - PUCK_R);
            if (puck_vy > 0) {
                wall_sound(puck_vy);
                puck_vy = (s16)(0 - puck_vy);
                puck_vy = (s16)(puck_vy - sar16(puck_vy, 3));
            }
        }
    }

    py = (s16)(puck_y >> 8);
    if (py < RINK_T + PUCK_R || py > RINK_B - PUCK_R) {
        /* in a goal mouth: side walls are the mouth edges */
        if (px < GOAL_L + PUCK_R) {
            puck_x = PX(GOAL_L + PUCK_R);
            if (puck_vx < 0) puck_vx = (s16)(0 - puck_vx);
        }
        if (px > GOAL_R - PUCK_R) {
            puck_x = PX(GOAL_R - PUCK_R);
            if (puck_vx > 0) puck_vx = (s16)(0 - puck_vx);
        }
    } else {
        if (px < RINK_L + PUCK_R) {
            puck_x = PX(RINK_L + PUCK_R);
            if (puck_vx < 0) {
                wall_sound(puck_vx);
                puck_vx = (s16)(0 - puck_vx);
                puck_vx = (s16)(puck_vx - sar16(puck_vx, 3));
            }
        }
        if (px > RINK_R - PUCK_R) {
            puck_x = PX(RINK_R - PUCK_R);
            if (puck_vx > 0) {
                wall_sound(puck_vx);
                puck_vx = (s16)(0 - puck_vx);
                puck_vx = (s16)(puck_vx - sar16(puck_vx, 3));
            }
        }
    }

    puck_corners();
    return EV_NONE;
}

/* ---------- mallets ------------------------------------------------- */

/* mallet in a curved corner: back onto the arc, outward speed dropped */
static void mallet_corner(MALLET *m) {
    s16 px, py, cx, cy, nx, ny;
    s32 dot, nn, k;
    px = (s16)(m->x >> 8);
    py = (s16)(m->y >> 8);
    if (!corner_of(px, py, &cx, &cy)) return;
    if (!arc(px, py, cx, cy, CR - MAL_R, &m->x, &m->y, &nx, &ny)) return;
    dot = Multiply32bit(m->vx, nx) + Multiply32bit(m->vy, ny);
    if (dot <= 0) return;
    nn = Multiply32bit(nx, nx) + Multiply32bit(ny, ny);
    k = sdiv32(Multiply32bit(dot, 256), nn);
    m->vx = (s16)(m->vx - (s16)sar32(Multiply32bit(k, nx), 8));
    m->vy = (s16)(m->vy - (s16)sar32(Multiply32bit(k, ny), 8));
}

static void clamp_mallet(MALLET *m) {
    s32 lo, hi, v;
    v  = (s32)m->x;
    lo = (s32)(RINK_L + MAL_R) << 8;
    hi = (s32)(RINK_R - MAL_R) << 8;
    if (v < lo) { m->x = (u16)lo; if (m->vx < 0) m->vx = 0; }
    if (v > hi) { m->x = (u16)hi; if (m->vx > 0) m->vx = 0; }
    v  = (s32)m->y;
    lo = (s32)m->ymin << 8;
    hi = (s32)m->ymax << 8;
    if (v < lo) { m->y = (u16)lo; if (m->vy < 0) m->vy = 0; }
    if (v > hi) { m->y = (u16)hi; if (m->vy > 0) m->vy = 0; }
    mallet_corner(m);
}

/* Pad roll -> wind-up. Each step around the 8 directions in the same
   sense adds SPIN_ADD; reversing restarts it; idling bleeds it off. */
static void update_spin(MALLET *m, u8 pad) {
    u8 d, delta, s;
    d = dir_of[pad & 15];
    if (d == 255) {
        if (m->spin > 0) m->spin--;
        m->lastdir = 255;
        return;
    }
    if (m->lastdir != 255 && d != m->lastdir) {
        delta = (u8)((d - m->lastdir) & 7);
        s = 0;
        if (delta == 1) s = 1;
        if (delta == 7) s = 2;
        if (s == 0) {
            m->spin = (u8)(m->spin >> 1);      /* a jump, not a roll */
            m->sense = 0;
        } else if (s == m->sense) {
            m->spin = (u8)(m->spin + SPIN_ADD);
            if (m->spin > SPIN_MAX) m->spin = SPIN_MAX;
        } else {
            m->sense = s;
            m->spin = SPIN_ADD;
        }
    } else if ((frame_n & 3) == 0 && m->spin > 0) {
        m->spin--;                             /* holding steady bleeds it */
    }
    m->lastdir = d;
}

static void move_mallet(MALLET *m, u8 pad) {
    s16 a, ax, ay;
    s32 v;
    if (m->use_spin) update_spin(m, pad);
    a = (s16)((u16)m->acc + (u16)m->spin);
    ax = 0; ay = 0;
    if (pad & J_RIGHT) ax = a;
    if (pad & J_LEFT)  ax = (s16)(0 - a);
    if (pad & J_DOWN)  ay = a;
    if (pad & J_UP)    ay = (s16)(0 - a);
    if (ax != 0 && ay != 0) {                  /* diagonal ~0.69 */
        ax = (s16)(ax - sar16(ax, 2) - sar16(ax, 4));
        ay = (s16)(ay - sar16(ay, 2) - sar16(ay, 4));
    }
    m->vx = (s16)(m->vx + ax);
    m->vy = (s16)(m->vy + ay);
    m->vx = (s16)(m->vx - sar16(m->vx, 3));    /* friction: top speed ~8a */
    m->vy = (s16)(m->vy - sar16(m->vy, 3));
    v = (s32)m->x + m->vx;
    if (v < 0) v = 0;
    m->x = (u16)v;
    v = (s32)m->y + m->vy;
    if (v < 0) v = 0;
    m->y = (u16)v;
    clamp_mallet(m);
}

/* mallet vs puck: bounce in the mallet's frame, so the mallet's own
   speed carries into the puck, plus a kick from any wind-up */
static void strike(MALLET *m, s16 away) {
    s16 dx, dy, rvx, rvy, kick;
    s32 d2, dot, k;
    u8 d;
    dx = (s16)((s16)(puck_x >> 8) - (s16)(m->x >> 8));
    dy = (s16)((s16)(puck_y >> 8) - (s16)(m->y >> 8));
    d2 = Multiply32bit(dx, dx) + Multiply32bit(dy, dy);
    if (d2 >= HIT_D2) return;
    if (d2 == 0) { dx = 0; dy = away; d2 = 1; }
    d = isqrt8((u16)d2);
    if (d == 0) d = 1;

    rvx = (s16)(puck_vx - m->vx);
    rvy = (s16)(puck_vy - m->vy);
    dot = Multiply32bit(rvx, dx) + Multiply32bit(rvy, dy);
    if (dot < 0) {
        k = sdiv32(Multiply32bit(dot, 512), d2);
        rvx = (s16)(rvx - (s16)sar32(Multiply32bit(k, dx), 8));
        rvy = (s16)(rvy - (s16)sar32(Multiply32bit(k, dy), 8));
        rvx = (s16)(rvx - sar16(rvx, 3));
        rvy = (s16)(rvy - sar16(rvy, 3));
        puck_vx = (s16)(m->vx + rvx);
        puck_vy = (s16)(m->vy + rvy);
        kick = (s16)((u16)m->spin << 3);       /* up to 384 = 1.5 px/f */
        if (kick > 0) {
            puck_vx = (s16)(puck_vx + (s16)sdiv32(Multiply32bit(kick, dx), d));
            puck_vy = (s16)(puck_vy + (s16)sdiv32(Multiply32bit(kick, dy), d));
            m->spin = (u8)(m->spin >> 1);      /* spent on the hit */
        }
        puck_vx = clamp_pv(puck_vx);
        puck_vy = clamp_pv(puck_vy);
        if (hit_cool == 0) { sfx_req = SFX_HIT; hit_cool = 6; }
    }
    /* push the puck out to contact distance */
    puck_x = (u16)((s32)m->x + sdiv32(Multiply32bit(dx, HIT_D << 8), d));
    puck_y = (u16)((s32)m->y + sdiv32(Multiply32bit(dy, HIT_D << 8), d));
}

/* puck pinned against the boards: the mallet gives way instead */
static void unpin(MALLET *m) {
    s16 dx, dy;
    s32 d2;
    u8 d;
    dx = (s16)((s16)(puck_x >> 8) - (s16)(m->x >> 8));
    dy = (s16)((s16)(puck_y >> 8) - (s16)(m->y >> 8));
    d2 = Multiply32bit(dx, dx) + Multiply32bit(dy, dy);
    if (d2 >= HIT_D2 || d2 == 0) return;
    d = isqrt8((u16)d2);
    if (d == 0) d = 1;
    m->x = (u16)((s32)puck_x - sdiv32(Multiply32bit(dx, HIT_D << 8), d));
    m->y = (u16)((s32)puck_y - sdiv32(Multiply32bit(dy, HIT_D << 8), d));
    m->vx = 0;
    m->vy = 0;
    clamp_mallet(m);
}

/* ---------- public -------------------------------------------------- */

static void init_mallet(MALLET *m, u8 y, u8 ymin, u8 ymax, u8 acc, u8 spin) {
    m->x = PX(80);
    m->y = PX(y);
    m->vx = 0; m->vy = 0;
    m->ymin = ymin; m->ymax = ymax;
    m->acc = acc;
    m->spin = 0; m->sense = 0; m->lastdir = 255;
    m->use_spin = spin;
}

void hk_init(void) {
    /* halves overlap by a few px so there is no dead zone on the line */
    init_mallet(&mal[SIDE_P], 128, 80, RINK_B - MAL_R, M_ACC_P, 1);
    init_mallet(&mal[SIDE_C], 24, RINK_T + MAL_R, 72, CPU_ACC0, 0);
    sfx_req = 0;
    guard_hits = 0;
    hit_cool = 0; wall_cool = 0;
    ai_timer = 0; ai_latch = 0;
}

/* puck to the centre of to_side's half, mallets home. The CPU keeps
   whatever acceleration hk_set_cpu_acc() last gave it. */
void hk_serve(u8 to_side) {
    u8 acc;
    acc = mal[SIDE_C].acc;
    init_mallet(&mal[SIDE_P], 128, 80, RINK_B - MAL_R, M_ACC_P, 1);
    init_mallet(&mal[SIDE_C], 24, RINK_T + MAL_R, 72, acc, 0);
    puck_x = PX(80);
    if (to_side == SIDE_P) puck_y = PX(108);
    else                   puck_y = PX(44);
    puck_vx = 0;
    puck_vy = 0;
}

void hk_set_cpu_acc(u8 acc) {
    mal[SIDE_C].acc = acc;
}

u8 hk_step(u8 pad_p, u8 pad_c) {
    u8 i, ev;
    s32 v;
    frame_n++;
    if (hit_cool > 0) hit_cool--;
    if (wall_cool > 0) wall_cool--;

    move_mallet(&mal[SIDE_P], pad_p);
    move_mallet(&mal[SIDE_C], pad_c);

    ev = EV_NONE;
    for (i = 0; i < SUBSTEPS; i++) {
        v = (s32)puck_x + sar16(puck_vx, 2);
        if (v < 0) v = 0;
        puck_x = (u16)v;
        v = (s32)puck_y + sar16(puck_vy, 2);
        if (v < 0) v = 0;
        puck_y = (u16)v;
        strike(&mal[SIDE_P], -1);
        strike(&mal[SIDE_C], 1);
        ev = walls();
        if (ev != EV_NONE) return ev;
        unpin(&mal[SIDE_P]);
        unpin(&mal[SIDE_C]);
    }

    /* last line of defence, independent of walls(): if the puck is ever
       outside the rink box here, put it back and count it (shown on the
       HUD so a hardware-only escape is visible) */
    if ((puck_x >> 8) < RINK_L + PUCK_R) { puck_x = PX(RINK_L + PUCK_R); puck_vx = 0; guard_hits++; }
    if ((puck_x >> 8) > RINK_R - PUCK_R) { puck_x = PX(RINK_R - PUCK_R); puck_vx = 0; guard_hits++; }
    if ((puck_y >> 8) < RINK_T - PUCK_R) { puck_y = PX(RINK_T + PUCK_R); puck_vy = 0; guard_hits++; }
    if ((puck_y >> 8) > RINK_B + PUCK_R) { puck_y = PX(RINK_B - PUCK_R); puck_vy = 0; guard_hits++; }

    /* air-table glide: ~0.8% drag per frame */
    puck_vx = (s16)(puck_vx - sar16(puck_vx, 7));
    puck_vy = (s16)(puck_vy - sar16(puck_vy, 7));
    return EV_NONE;
}

/* ---------- CPU opponent: produces a pad byte ----------------------- */

u8 ai_pad(void) {
    s16 px, py, mx, my, tx, ty, ex, ey;
    u8 pad;
    if (ai_timer > 0) { ai_timer--; return ai_latch; }
    ai_timer = AI_THINK;

    px = (s16)(puck_x >> 8);
    py = (s16)(puck_y >> 8);
    mx = (s16)(mal[SIDE_C].x >> 8);
    my = (s16)(mal[SIDE_C].y >> 8);

    if (py > CENTRE_Y + 4) {
        /* puck in your half: guard the goal, shading toward the puck */
        tx = (s16)(80 + sar16((s16)(px - 80), 1));
        ty = 26;
    } else if (py < my + 2) {
        /* puck behind the mallet: go round it, away from the goal */
        ty = (s16)(py - 12);
        if (px < 80) tx = (s16)(px + 16);
        else         tx = (s16)(px - 16);
    } else if (puck_vy < -300) {
        /* incoming fast: block in line with it */
        tx = px;
        ty = my;
    } else if (iabs16((s16)(mx - px)) < 6) {
        /* lined up above it: charge through */
        tx = px;
        ty = (s16)(py + 10);
    } else {
        /* line up behind the puck */
        tx = px;
        ty = (s16)(py - 14);
    }

    pad = 0;
    ex = (s16)(tx - mx);
    ey = (s16)(ty - my);
    if (ex >  2) pad |= J_RIGHT;
    if (ex < -2) pad |= J_LEFT;
    if (ey >  2) pad |= J_DOWN;
    if (ey < -2) pad |= J_UP;
    ai_latch = pad;
    return pad;
}
