/* hockey.h - Air Hockey physics core (ported from La Catrina's phys.c)
 *
 * Positions are 8.8 fixed point screen pixels, velocities signed 8.8
 * px/frame - the same scheme as the pinball. Both mallets run through the
 * same physics from a pad byte, so the CPU (and later a link-cable
 * opponent) is just another pad source.
 */
#ifndef HOCKEY_H
#define HOCKEY_H

#include "ngpc.h"

/* rink geometry, screen pixels (matches the tile map in main.c) */
#define RINK_L    16
#define RINK_R    144
#define RINK_T    8
#define RINK_B    144
#define GOAL_L    64          /* goal mouth, x range       */
#define GOAL_R    96
#define CENTRE_Y  76
#define PUCK_R    4
#define MAL_R     7

#define SIDE_P    0           /* player: bottom half       */
#define SIDE_C    1           /* CPU / link opponent: top  */

/* hk_step() results */
#define EV_NONE   0
#define EV_GOAL_P 1           /* player scored (top goal)  */
#define EV_GOAL_C 2           /* CPU scored (bottom goal)  */

/* sfx requests, 1-based for PlaySound */
#define SFX_HIT   1
#define SFX_WALL  2
#define SFX_GOAL  3
#define SFX_WIN   4
#define SFX_LOSE  5

typedef struct {
    u16 x, y;                 /* 8.8 */
    s16 vx, vy;               /* 8.8 px/frame */
    u8  ymin, ymax;           /* allowed centre y, pixels */
    u8  acc;                  /* base acceleration */
    u8  spin;                 /* wind-up built by rolling the pad */
    u8  sense;                /* 0 none, 1 clockwise, 2 anticlockwise */
    u8  lastdir;              /* 0..7, 255 = no direction */
    u8  use_spin;
} MALLET;

extern u16 puck_x, puck_y;
extern s16 puck_vx, puck_vy;
extern MALLET mal[2];
extern u8 sfx_req;
extern u8 guard_hits;          /* debug: bounds guard fired */

#define SPIN_MAX  48
#define CPU_ACC0  44          /* CPU base acceleration; main ramps it */

void hk_init(void);
void hk_serve(u8 to_side);
void hk_set_cpu_acc(u8 acc);
u8   hk_step(u8 pad_p, u8 pad_c);
u8   ai_pad(void);

#endif
