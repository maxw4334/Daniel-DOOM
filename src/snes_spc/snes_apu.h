// Daniel DOOM: SNES Doom sound driver host. GPLv2 or later.
#ifndef SNES_APU_H
#define SNES_APU_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct snes_apu_s snes_apu_t;

// Boots the cartridge's driver and its common module. The ROM must stay
// valid while the handle is open. Output is stereo 32 kHz.
snes_apu_t *SAPU_Open(const uint8_t *rom, size_t romsize);
void SAPU_Close(snes_apu_t *a);

// song: (module << 8) | song, as in the cartridge's song table.
int SAPU_PlaySong(snes_apu_t *a, unsigned song);
void SAPU_StopSong(snes_apu_t *a);
int SAPU_LoadModule(snes_apu_t *a, int module);
int SAPU_Command(snes_apu_t *a, int cmd, unsigned param);
void SAPU_Render(snes_apu_t *a, int16_t *out, int pairs);

// Plays one effect from silence and returns it (malloc'd, stereo).
int16_t *SAPU_RenderEffect(snes_apu_t *a, int effect, int volume,
                           long *pairs);
int SAPU_NumEffects(snes_apu_t *a);
int SAPU_IsTurbo(snes_apu_t *a, int effect);

#ifdef __cplusplus
}
#endif

#endif
