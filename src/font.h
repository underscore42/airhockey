#ifndef FONT_H
#define FONT_H
#include "ngpc.h"
/* 8x8 font: A-Z 0-9 space . -  (index 0 transparent, 1 = ink) */
#define N_FONT 39
extern const u16 font_tiles[N_FONT][8];
u8 font_idx(char c);
#endif
