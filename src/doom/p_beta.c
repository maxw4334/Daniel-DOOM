//
// Daniel DOOM: rules of the press release pre-beta (NEWDOOM.EXE, Oct 4 1993).
//
// Everything here is active only when gamebeta is true (DOOMPRES.WAD).  The
// behaviour is reimplemented from the beta executable and checked against a
// static recompilation of it; addresses in comments are NEWDOOM.EXE
// addresses (object 1 at 0x10000, object 2 at 0x50000).
//

#include <string.h>

#include "doomdef.h"
#include "doomstat.h"
#include "i_system.h"
#include "m_misc.h"
#include "p_local.h"
#include "p_beta.h"
#include "r_local.h"
#include "w_wad.h"
#include "z_zone.h"

extern int numtextures;

//
// The beta's texture registration level.  The beta checks for a lump named
// "texture2" (normally TEXTURE2.LMP, loaded from disk next to the WAD): with
// it, level-2 switches and animations are enabled.  (0x31f68, 0x31c18)
//
static int BetaLevel(void)
{
    return W_CheckNumForName("texture2") >= 0 ? 2 : 1;
}

//
// Switches (0x52b10, 0x31f68)
//

typedef struct
{
    const char *name1, *name2;
    int level;
} betaswitch_t;

static const betaswitch_t beta_switches[] =
{
    {"SW1BRCOM", "SW2BRCOM", 1}, {"SW1BRN1",  "SW2BRN1",  1},
    {"SW1BROWN", "SW2BROWN", 1}, {"SW1COMM",  "SW2COMM",  1},
    {"SW1COMP",  "SW2COMP",  1}, {"SW1DIRT",  "SW2DIRT",  1},
    {"SW1EXIT",  "SW2EXIT",  1}, {"SW1GRAY",  "SW2GRAY",  1},
    {"SW1GRAY1", "SW2GRAY1", 1}, {"SW1METAL", "SW2METAL", 1},
    {"SW1SLAD",  "SW2SLAD",  1}, {"SW1STON1", "SW2STON1", 1},
    {"SW1STON2", "SW2STON2", 1}, {"SW1PIPE",  "SW2PIPE",  1},
    {"SW1CMT",   "SW2CMT",   2}, {"SW1GARG",  "SW2GARG",  2},
    {"SW1GSTON", "SW2GSTON", 2}, {"SW1HOT",   "SW2HOT",   2},
    {"SW1LION",  "SW2LION",  2}, {"SW1SATYR", "SW2SATYR", 2},
    {"SW1SKIN",  "SW2SKIN",  2}, {"SW1WOOD",  "SW2WOOD",  2},
    {"SW1BLUE",  "SW2BLUE",  2},
};

void P_BetaInitSwitchList(int *list, int *count)
{
    int level = BetaLevel();
    int i, n = 0;

    for (i = 0; i < arrlen(beta_switches); i++)
    {
        if (beta_switches[i].level <= level)
        {
            list[n++] = R_TextureNumForName(beta_switches[i].name1);
            list[n++] = R_TextureNumForName(beta_switches[i].name2);
        }
    }
    *count = n / 2;
    list[n] = -1;
}

//
// Animated flats (0x52890, init 0x29f24, update 0x31840).
//
// Only the flat named first in each entry (the last frame, e.g. NUKAGE3) is
// translated; sectors using any other frame of the cycle stay still.
//

typedef struct
{
    const char *last, *first;
    int numpics, speed;
} betaflatanim_t;

static const betaflatanim_t beta_flatanims[] =
{
    {"NUKAGE3", "NUKAGE1", 3, 8},
    {"FWATER4", "FWATER1", 4, 8},
    {"SWATER4", "SWATER1", 4, 8},
    {"LAVA4",   "LAVA1",   4, 8},
    {"BLOOD3",  "BLOOD1",  3, 8},
};

typedef struct
{
    int pic, base, numpics, speed;
} betaflat_t;

static betaflat_t beta_flats[arrlen(beta_flatanims)];
static int num_beta_flats;

void P_BetaInitPicAnims(void)
{
    int i;

    num_beta_flats = 0;
    for (i = 0; i < arrlen(beta_flatanims); i++)
    {
        if (W_CheckNumForName(beta_flatanims[i].last) < 0)
        {
            continue;
        }
        beta_flats[num_beta_flats].pic = R_FlatNumForName(beta_flatanims[i].last);
        beta_flats[num_beta_flats].base = R_FlatNumForName(beta_flatanims[i].first);
        beta_flats[num_beta_flats].numpics = beta_flatanims[i].numpics;
        beta_flats[num_beta_flats].speed = beta_flatanims[i].speed;
        num_beta_flats++;
    }
}

//
// Animated wall textures (0x52a0c, set up per level in 0x31c18).
//
// The beta collects the lines whose front side has a middle texture inside
// the cycle and rewrites those middle textures each tic; every such line
// shows the same frame.
//

typedef struct
{
    const char *last, *first;
    int speed, level;
} betatexanim_t;

static const betatexanim_t beta_texanims[] =
{
    {"BLODGR4",  "BLODGR1",  8, 1},
    {"SLADRIP3", "SLADRIP1", 8, 1},
    {"BLODRIP4", "BLODRIP1", 8, 2},
    {"FIREWALL", "FIREWALA", 8, 2},
    {"GSTFONT3", "GSTFONT1", 8, 2},
    {"FIRELAV3", "FIRELAVA", 8, 2},
    {"FIREMAG3", "FIREMAG1", 8, 2},
    {"FIREBLU2", "FIREBLU1", 8, 2},
    {"ROCKRED3", "ROCKRED1", 8, 2},
};

#define BETA_MAXANIMLINES 32   // 0x8a-byte records: header + 32 line pointers

typedef struct
{
    int first, numpics, speed;
    int numlines;
    line_t *lines[BETA_MAXANIMLINES];
} betawall_t;

static betawall_t beta_walls[arrlen(beta_texanims)];
static int num_beta_walls;

void P_BetaSpawnTextureAnims(void)
{
    int level = BetaLevel();
    int i, j;

    num_beta_walls = 0;
    for (i = 0; i < arrlen(beta_texanims); i++)
    {
        betawall_t *w = &beta_walls[num_beta_walls];
        int first, last;

        if (beta_texanims[i].level > level)
        {
            continue;
        }
        first = R_TextureNumForName(beta_texanims[i].first);
        last = R_TextureNumForName(beta_texanims[i].last);
        w->numlines = 0;
        for (j = 0; j < numlines; j++)
        {
            int mid = sides[lines[j].sidenum[0]].midtexture;

            if (mid >= first && mid <= last)
            {
                // The beta has no bound check here; more than 32 lines
                // would overwrite the next record.
                if (w->numlines < BETA_MAXANIMLINES)
                {
                    w->lines[w->numlines] = &lines[j];
                }
                w->numlines++;
            }
        }
        if (w->numlines > BETA_MAXANIMLINES)
        {
            w->numlines = BETA_MAXANIMLINES;
        }
        if (w->numlines != 0)
        {
            w->first = first;
            w->numpics = last - first + 1;
            w->speed = beta_texanims[i].speed;
            num_beta_walls++;
        }
    }
}

void P_BetaUpdateAnims(void)
{
    int i, j;

    for (i = 0; i < num_beta_flats; i++)
    {
        betaflat_t *f = &beta_flats[i];

        flattranslation[f->pic] = f->base + (leveltime / f->speed) % f->numpics;
    }
    for (i = 0; i < num_beta_walls; i++)
    {
        betawall_t *w = &beta_walls[i];
        short pic = (short) (w->first + (leveltime / w->speed) % w->numpics);

        for (j = 0; j < w->numlines; j++)
        {
            sides[w->lines[j]->sidenum[0]].midtexture = pic;
        }
    }
}

//
// Bonus items and lives (pickup code at 0x2b0xx, 0x2ae6c, 0x2ae90).
//
// The four bonus items (demonic dagger, skullchest, evil sceptre, unholy
// bible) only raise the ITEM count on the status bar; every 50 items give an
// extra life.  The score gives a life each time it passes a threshold that
// starts at 20000 and doubles.
//

void P_BetaGiveBonusItem(player_t *player, const char *message)
{
    player->betaitems++;
    if (player->betaitems > 50)
    {
        player->betalives++;
        player->betaitems -= 50;
    }
    player->message = message;
}

void P_BetaAddScore(player_t *player, int points)
{
    player->betascore += points;
    if (player->betascore > player->betanextlife)
    {
        player->betalives++;
        player->betanextlife <<= 1;
    }
}

//
// Levels.
//
// The beta's episode menu (0x2475c) starts E1M2, E2M5 or E3M2, the only map
// of each episode in DOOMPRES.WAD.  Daniel DOOM plays them as one short
// campaign: finishing a level moves on to the next episode's map, and the
// third ends the game.
//

int P_BetaEpisodeMap(int episode)
{
    static const int maps[] = {2, 5, 2};

    if (episode < 1 || episode > 3)
    {
        episode = 1;
    }
    return maps[episode - 1];
}

int P_BetaStartMap(int episode, int map)
{
    char name[9];

    M_snprintf(name, sizeof(name), "E%dM%d", episode, map);
    if (W_CheckNumForName(name) >= 0)
    {
        return map;
    }
    return P_BetaEpisodeMap(episode);
}

//
// Daniel DOOM: hall-of-mirrors fix for the press release levels.
//
// Some two-sided lines in the beta maps have no upper or lower texture
// where one shows, either from the start or once a door, lift or floor
// moves.  The engine then draws nothing there and the previous frame
// smears through ("hall of mirrors").  Fill every missing upper/lower
// texture on two-sided lines with a texture from the same wall or the
// room it belongs to.  Parts that never become visible are unaffected,
// since the renderer only draws them when the heights differ.
//

static int MostCommon(const short *counts_tex, const int *counts, int n)
{
    int i, best = -1;

    for (i = 0; i < n; ++i)
    {
        if (best < 0 || counts[i] > counts[best])
        {
            best = i;
        }
    }

    return best < 0 ? 0 : counts_tex[best];
}

// Most used one-sided wall texture of each sector, falling back to any
// texture used on its sides.
static short *SectorWallTextures(void)
{
    short *result = Z_Malloc(numsectors * sizeof(*result), PU_STATIC, NULL);
    int *counts = Z_Malloc(numtextures * sizeof(*counts), PU_STATIC, NULL);
    short *texlist = Z_Malloc(numtextures * sizeof(*texlist), PU_STATIC, NULL);
    int s, i, pass;

    for (i = 0; i < numtextures; ++i)
    {
        texlist[i] = i;
    }

    for (s = 0; s < numsectors; ++s)
    {
        result[s] = 0;

        for (pass = 0; pass < 2 && result[s] == 0; ++pass)
        {
            memset(counts, 0, numtextures * sizeof(*counts));

            for (i = 0; i < numsides; ++i)
            {
                side_t *side = &sides[i];

                if (side->sector != &sectors[s])
                {
                    continue;
                }
                if (pass == 0)
                {
                    if (side->midtexture > 0)
                    {
                        ++counts[side->midtexture];
                    }
                }
                else
                {
                    if (side->toptexture > 0) ++counts[side->toptexture];
                    if (side->bottomtexture > 0) ++counts[side->bottomtexture];
                    if (side->midtexture > 0) ++counts[side->midtexture];
                }
            }

            counts[0] = 0;
            result[s] = MostCommon(texlist, counts, numtextures);
            if (counts[result[s]] == 0)
            {
                result[s] = 0;
            }
        }
    }

    // Map-wide fallback for sectors with no textured sides at all.
    memset(counts, 0, numtextures * sizeof(*counts));
    for (i = 0; i < numsides; ++i)
    {
        if (sides[i].midtexture > 0)
        {
            ++counts[sides[i].midtexture];
        }
    }
    counts[0] = 0;
    i = MostCommon(texlist, counts, numtextures);
    for (s = 0; s < numsectors; ++s)
    {
        if (result[s] == 0)
        {
            result[s] = i;
        }
    }

    Z_Free(counts);
    Z_Free(texlist);
    return result;
}

static short FirstTexture(short a, short b, short c, short d)
{
    return a > 0 ? a : b > 0 ? b : c > 0 ? c : d;
}

void P_BetaFillMissingTextures(void)
{
    short *wall;
    int i, side, filled = 0;

    wall = SectorWallTextures();

    for (i = 0; i < numlines; ++i)
    {
        line_t *ld = &lines[i];

        if (ld->backsector == NULL)
        {
            continue;
        }

        for (side = 0; side < 2; ++side)
        {
            side_t *me = &sides[ld->sidenum[side]];
            side_t *other = &sides[ld->sidenum[side ^ 1]];
            int mysec = me->sector - sectors;
            int othersec = other->sector - sectors;

            // Original textures only, so fills don't feed each other.
            short mytop = me->toptexture, mybottom = me->bottomtexture;

            if (mytop <= 0)
            {
                me->toptexture = FirstTexture(other->toptexture, mybottom,
                                              wall[othersec], wall[mysec]);
                filled += me->toptexture > 0;
            }

            if (mybottom <= 0)
            {
                me->bottomtexture = FirstTexture(other->bottomtexture, mytop,
                                                 wall[othersec], wall[mysec]);
                filled += me->bottomtexture > 0;
            }
        }
    }

    Z_Free(wall);

    printf("P_BetaFillMissingTextures: filled %d missing wall textures\n",
           filled);
}
