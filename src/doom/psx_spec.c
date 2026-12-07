//
// Daniel DOOM: PlayStation Doom gameplay specials.
//
// Behaviour follows PsyDoom by Darragh Coy (GPLv3),
// https://github.com/BodbDearg/PsyDoom
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 3
// of the License, or (at your option) any later version.
//
// The PlayStation runs its game logic at 15 Hz; times here are converted
// to Doom's 35 Hz tics.
//

#include <string.h>

#include "doomstat.h"
#include "info.h"
#include "m_random.h"
#include "r_data.h"
#include "r_gl.h"
#include "r_sky.h"
#include "r_state.h"
#include "p_local.h"
#include "p_spec.h"
#include "w_wad.h"
#include "z_zone.h"

#include "psx_conv.h"
#include "psx_spec.h"

// Glowing lights: 3 light units per 15 Hz tic is 9/7 per Doom tic.
typedef struct
{
    thinker_t thinker;
    sector_t *sector;
    int minlight, maxlight, direction, frac;
} psxglow_t;

static void T_PsxGlow(psxglow_t *g)
{
    sector_t *const sec = g->sector;
    int step;

    g->frac += 9;
    step = g->frac / 7;
    g->frac %= 7;

    if (g->direction < 0)
    {
        sec->lightlevel -= step;
        if (sec->lightlevel < g->minlight)
        {
            sec->lightlevel = g->minlight;
            g->direction = 1;
        }
    }
    else
    {
        sec->lightlevel += step;
        if (sec->lightlevel > g->maxlight)
        {
            sec->lightlevel = g->maxlight;
            g->direction = -1;
        }
    }
}

static void SpawnGlow(sector_t *sector, int minlight, int maxlight, int dir)
{
    psxglow_t *g = Z_Malloc(sizeof(*g), PU_LEVSPEC, 0);

    P_AddThinker(&g->thinker);
    g->thinker.function.acp1 = (actionf_p1) T_PsxGlow;
    g->sector = sector;
    g->minlight = minlight;
    g->maxlight = maxlight;
    g->direction = dir;
    g->frac = 0;
}

static void SpawnStrobe(sector_t *sector, int minlight, int dark, int bright,
                        int count)
{
    strobe_t *f = Z_Malloc(sizeof(*f), PU_LEVSPEC, 0);

    P_AddThinker(&f->thinker);
    f->thinker.function.acp1 = (actionf_p1) T_StrobeFlash;
    f->sector = sector;
    f->darktime = dark;
    f->brighttime = bright;
    f->maxlight = sector->lightlevel;
    f->minlight = minlight;
    if (f->minlight == f->maxlight)
    {
        f->minlight = 0;
    }
    f->count = count;
}

void PSX_SpawnSectorLight(sector_t *sector)
{
    switch (sector->special)
    {
      case 200:     // glow to dark
        SpawnGlow(sector, 10, sector->lightlevel, -1);
        break;
      case 201:     // glow to bright
        SpawnGlow(sector, sector->lightlevel, 255, 1);
        break;
      case 202:     // rapid strobe: a 15 Hz tic dark, one bright
        SpawnStrobe(sector, 10, 2, 2, 1);
        break;
      case 204:     // strobe: 4 tics dark, 3 bright (15 Hz)
        SpawnStrobe(sector,
                    P_FindMinSurroundingLight(sector, sector->lightlevel),
                    9, 7, (P_Random() & 7) + 1);
        break;
    }
    sector->special = 0;
}

// Tags 666-671 and the boss type each waits for.
static const struct
{
    int tag;
    mobjtype_t type;
    floor_e floor;  // or a door if 'door'
    boolean door;
} bosstags[] =
{
    { 666, MT_FATSO,   lowerFloorToLowest, false },
    { 667, MT_BABY,    raiseFloor24,       false },
    { 668, MT_SPIDER,  lowerFloorToLowest, false },
    { 669, MT_KNIGHT,  lowerFloorToLowest, false },
    { 670, MT_CYBORG,  lowerFloorToLowest, true  },
    { 671, MT_BRUISER, lowerFloorToLowest, false },
};

static unsigned int bossflags;

static void Trigger(int i)
{
    line_t junk;

    memset(&junk, 0, sizeof(junk));
    junk.tag = bosstags[i].tag;
    bossflags &= ~(1u << i);
    if (bosstags[i].door)
    {
        EV_DoDoor(&junk, vld_open);
    }
    else
    {
        EV_DoFloor(&junk, bosstags[i].floor);
    }
}

void PSX_InitBossSpecials(void)
{
    int s, i;

    // The PlayStation's Hell Knight calls A_BossDeath when it dies
    states[S_BOS2_DIE7].action.acp1 = (actionf_p1) A_BossDeath;

    bossflags = 0;
    for (s = 0; s < numsectors; s++)
    {
        for (i = 0; i < arrlen(bosstags); i++)
        {
            if (sectors[s].tag == bosstags[i].tag)
            {
                bossflags |= 1u << i;
            }
        }
    }

    // Without monsters nothing could open them
    if (nomonsters)
    {
        for (i = 0; i < arrlen(bosstags); i++)
        {
            if (bossflags & (1u << i))
            {
                Trigger(i);
            }
        }
    }
}

void PSX_BossDeath(mobj_t *mo)
{
    thinker_t *th;
    int i;

    for (i = 0; i < arrlen(bosstags); i++)
    {
        if ((bossflags & (1u << i)) && mo->type == bosstags[i].type)
        {
            break;
        }
    }
    if (i == arrlen(bosstags))
    {
        return;
    }

    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        mobj_t *mo2;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker)
        {
            continue;
        }
        mo2 = (mobj_t *) th;
        if (mo2 != mo && mo2->type == mo->type && mo2->health > 0)
        {
            return;
        }
    }

    Trigger(i);
}

// ---------------------------------------------------------------------
// Semi-transparency.  A map thing's flags 0x20-0x80 pick a blend: any of
// them set makes it see-through, in mode (flags >> 6): 50%, additive,
// subtractive (a "nightmare" monster, with twice the health) or 25%
// additive.  Puffs and teleport/item fog are additive; an invisible
// player is 25% additive.

const byte *psxblend;

void PSX_LoadBlend(void)
{
    const int lump = W_CheckNumForName("PSXBLEND");

    psxblend = lump >= 0 && W_LumpLength(lump) >= 4 * 65536
             ? W_CacheLumpNum(lump, PU_STATIC) : NULL;
}

static int SpawnBlend(const mobj_t *mo)
{
    const int bits = (mo->spawnpoint.options >> 5) & 7;

    return bits ? bits >> 1 : -1;
}

int PSX_BlendMode(const mobj_t *mo)
{
    int b;

    if (mo->player)
    {
        return (mo->flags & MF_SHADOW) ? 3 : -1;
    }
    if (mo->type == MT_PUFF || mo->type == MT_TFOG || mo->type == MT_IFOG)
    {
        return 1;
    }
    b = SpawnBlend(mo);
    if (b >= 0)
    {
        return b;
    }
    return (mo->flags & MF_SHADOW) ? 0 : -1;
}

// After a map thing spawns or a monster is raised: blended monsters are
// harder to aim at, and nightmare ones have twice the health.
void PSX_ApplyBlend(mobj_t *mo)
{
    const int b = SpawnBlend(mo);

    if (b >= 0)
    {
        mo->flags |= MF_SHADOW;
        if (b == PSX_BLEND_SUB)
        {
            mo->health *= 2;
        }
    }
}

// ---------------------------------------------------------------------
// The fire sky (SKY09): a 64x128 field of heat that rises and spreads
// each 15 Hz tic, coloured by palette 15 (mapped to the main palette by
// the converter).  The update is the PlayStation's, after PsyDoom.

#define FIRE_W 64
#define FIRE_H 128

static byte fireheat[FIRE_W * FIRE_H];
static byte firecolor[256];
static int firetex = -1;
static int firerand;
static int firefrac;

static void FireStep(void)
{
    int x, y;

    for (x = 0; x < FIRE_W; x++)
    {
        for (y = 1; y < FIRE_H; y++)
        {
            const byte heat = fireheat[y * FIRE_W + x];
            byte *const dst = &fireheat[(y - 1) * FIRE_W];

            if (heat == 0)
            {
                dst[x] = 0;
            }
            else
            {
                const int dx = M_RandomTable(firerand++) & 3;
                const int decay = M_RandomTable(firerand++) & 1;

                dst[(x + 1 - dx) & (FIRE_W - 1)] = heat - decay;
            }
        }
    }
}

static void FirePaint(void)
{
    static byte pixels[FIRE_W * FIRE_H];
    int x, y;

    for (y = 0; y < FIRE_H; y++)
    {
        for (x = 0; x < FIRE_W; x++)
        {
            pixels[y * FIRE_W + x] = firecolor[fireheat[y * FIRE_W + x]];
        }
    }
    if (R_GL_Active())
    {
        R_GL_UpdateTexture(firetex, pixels);
    }
    else
    {
        for (x = 0; x < FIRE_W; x++)
        {
            byte *const col = R_GetColumn(firetex, x);

            for (y = 0; y < FIRE_H; y++)
            {
                col[y] = pixels[y * FIRE_W + x];
            }
        }
    }
}

void PSX_InitFireSky(void)
{
    extern int *texturewidth;
    const byte *d;
    int lump, i;

    firetex = -1;
    if (!psxmode || skytexture <= 0)
    {
        return;
    }
    lump = W_CheckNumForName("FIRESKY");
    if (skytexture != R_CheckTextureNumForName("SKY09") || lump < 0
     || W_LumpLength(lump) < 256 + FIRE_W * FIRE_H
     || texturewidth[skytexture] != FIRE_W
     || (textureheight[skytexture] >> FRACBITS) != FIRE_H)
    {
        return;
    }
    d = W_CacheLumpNum(lump, PU_STATIC);
    memcpy(firecolor, d, 256);
    memcpy(fireheat, d + 256, FIRE_W * FIRE_H);
    W_ReleaseLumpNum(lump);

    firetex = skytexture;
    firerand = 0;
    firefrac = 0;
    // get it going before the level is seen
    for (i = 0; i < 64; i++)
    {
        FireStep();
    }
    FirePaint();
}

// Each Doom tic; the fire moves at the PlayStation's 15 Hz.
void PSX_FireSkyTicker(void)
{
    if (firetex < 0)
    {
        return;
    }
    firefrac += 3;
    if (firefrac >= 7)
    {
        firefrac -= 7;
        FireStep();
        FirePaint();
    }
}
