/* sound.c - Air Hockey SFX. Same driver setup and channel use as
 * La Catrina (channels 1 and 2); effect rows reused from its table. */
#include "sound.h"

static const SOUNDEFFECT game_sounds[] = {
 /* Ch  Len Rpt  Tone   Step  TSpd OWB  TLo    THi   Vol VS VSpd OWB VLo VHi */
 /*1 HIT  */ { 1, 2, 0, 0x00A0,0x0010,1,0, 0x0080,0x0100, 12,4,1,0,0,15 },
 /*2 WALL */ { 2, 2, 0, 0x0080,0x0008,1,0, 0x0080,0x0080, 13,4,1,0,0,15 },
 /*3 GOAL */ { 1, 9, 0, 0x0180,0x0018,1,0, 0x0080,0x0180, 14,1,2,0,0,15 },
 /*4 WIN  */ { 1,16, 0, 0x00A0,0x0010,1,0, 0x0060,0x00A0, 15,1,4,0,0,15 },
 /*5 LOSE */ { 2, 5, 0, 0x0140,0x0018,2,0, 0x0080,0x0180, 14,1,1,0,0,15 }
};
#define N_SOUNDS 5

void sound_init(void) {
    InstallSoundDriver();
    InstallSounds(game_sounds, N_SOUNDS);
    /* no stop-all call: the plural name is declared but not exported */
}
