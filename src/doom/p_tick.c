//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2005-2014 Simon Howard
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//	Archiving: SaveGame I/O.
//	Thinker, Ticker.
//


#include "z_zone.h"
#include "p_local.h"
#include "r_main.h"
#include "c_console.h"
#include "s_musinfo.h" // [crispy] T_MAPMusic()

#include "doomstat.h"


int	leveltime;

//
// THINKERS
// All thinkers should be allocated by Z_Malloc
// so they can be operated on uniformly.
// The actual structures will vary in size,
// but the first element must be thinker_t.
//



// Both the head and tail of the thinker list.
thinker_t	thinkercap;

int init_thinkers_count = 0;

//
// P_InitThinkers
//
void P_InitThinkers (void)
{
    thinkercap.prev = thinkercap.next  = &thinkercap;
    ++init_thinkers_count;
}




//
// P_AddThinker
// Adds a new thinker at the end of the list.
//
void P_AddThinker (thinker_t* thinker)
{
    thinkercap.prev->next = thinker;
    thinker->next = &thinkercap;
    thinker->prev = thinkercap.prev;
    thinkercap.prev = thinker;
}



//
// P_RemoveThinker
// Deallocation is lazy -- it will not actually be freed
// until its thinking turn comes up.
//
void P_RemoveThinker (thinker_t* thinker)
{
  // FIXME: NOP.
  thinker->function.acv = (actionf_v)(-1);
}



//
// P_AllocateThinker
// Allocates memory and adds a new thinker at the end of the list.
//
void P_AllocateThinker (thinker_t*	thinker)
{
}



//
// P_RunThinkers
//
// [Daniel DOOM] see c_console.c
boolean freeze_mode = false;

// [Daniel DOOM] With PlayStation speed, what runs at the world's 15 Hz:
// monsters, missiles and other things (not players), and the movers.
static boolean PSX_WorldThinker(thinker_t *th)
{
    const actionf_p1 f = th->function.acp1;

    if (f == (actionf_p1) P_MobjThinker)
    {
        return ((mobj_t *) th)->player == NULL;
    }
    return f == (actionf_p1) T_VerticalDoor || f == (actionf_p1) T_PlatRaise
        || f == (actionf_p1) T_MoveFloor || f == (actionf_p1) T_MoveCeiling;
}

void P_RunThinkers (void)
{
    thinker_t *currentthinker, *nextthinker;

    currentthinker = thinkercap.next;
    while (currentthinker != &thinkercap)
    {
	if ( currentthinker->function.acv == (actionf_v)(-1) )
	{
	    // time to remove it
            nextthinker = currentthinker->next;
	    currentthinker->next->prev = currentthinker->prev;
	    currentthinker->prev->next = currentthinker->next;
	    Z_Free(currentthinker);
	}
	else
	{
	    // [Daniel DOOM] console "freeze": monsters, projectiles and
	    // everything else that moves stand still; players do not.
	    if (currentthinker->function.acp1
	     && !(freeze_mode && !demoplayback && !netgame
	          && currentthinker->function.acp1 == (actionf_p1) P_MobjThinker
	          && ((mobj_t *) currentthinker)->player == NULL)
	     && (psx_worldtick || !PSX_WorldThinker(currentthinker)))
		currentthinker->function.acp1 (currentthinker);
            nextthinker = currentthinker->next;
	}
	currentthinker = nextthinker;
    }

    // [crispy] support MUSINFO lump (dynamic music changing)
    T_MusInfo();
}



//
// P_Ticker
//

void P_Ticker (void)
{
    int		i;
    
    // run the tic
    if (paused)
	return;
		
    // pause if in menu and at least one tic has been run
    // [Daniel DOOM] split screen is on one machine: the menu pauses it
    if ( (!netgame || D_AllPlayersLocal())
	 && (menuactive || consoleactive)
	 && !demoplayback
	 && players[consoleplayer].viewz != 1)
    {
	return;
    }
    
		
    PSX_TimingTic(); // [Daniel DOOM] PlayStation speed: a world tic?

    for (i=0 ; i<MAXPLAYERS ; i++)
	if (playeringame[i])
	    P_PlayerThink (&players[i]);
			
    P_RunThinkers ();
    P_UpdateSpecials ();
    P_RespawnSpecials ();

    // for par times
    leveltime++;	
}


//
// Demo regression testing: "-tichash <file>" writes one line per game tic
// with a hash of the simulation state (RNG, every mobj, every sector, the
// players).  Two builds that produce identical files play demos identically.
//

#include <stdio.h>
#include "m_argv.h"
#include "m_random.h"

static FILE *tichash_fp;
static boolean tichash_init;

static unsigned int TH_Mix(unsigned int h, int v)
{
    h ^= (unsigned int) v;
    return h * 16777619u;
}

void P_TicHash(void)
{
    extern int prndindex;
    unsigned int h = 2166136261u;
    thinker_t *th;
    int i;

    if (!tichash_init)
    {
        int p = M_CheckParmWithArgs("-tichash", 1);

        tichash_init = true;
        if (p)
        {
            tichash_fp = fopen(myargv[p + 1], "w");
        }
    }
    if (tichash_fp == NULL)
    {
        return;
    }

    h = TH_Mix(h, prndindex);
    // rndindex (M_Random) is left out: it drives only menus, wipes and
    // sound pitch, and Crispy calls it a different number of times.
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        if (th->function.acp1 == (actionf_p1) P_MobjThinker)
        {
            mobj_t *mo = (mobj_t *) th;

            // Puffs and blood are inert; their P_Random calls are already
            // in prndindex.  [crispy] moves them and adds cosmetic ones.
            if (mo->type == MT_PUFF || mo->type == MT_BLOOD)
            {
                continue;
            }

            h = TH_Mix(h, mo->type);
            h = TH_Mix(h, mo->x);
            h = TH_Mix(h, mo->y);
            h = TH_Mix(h, mo->z);
            h = TH_Mix(h, (int) mo->angle);
            h = TH_Mix(h, mo->momx);
            h = TH_Mix(h, mo->momy);
            h = TH_Mix(h, mo->momz);
            // [crispy] flips corpse and decoration sprites by changing the
            // low bit of health where it has no effect: hash only the
            // health of live, shootable things.
            h = TH_Mix(h, (mo->flags & MF_SHOOTABLE) && mo->health > 0
                          ? mo->health : mo->health > 0);
            h = TH_Mix(h, mo->flags & 0x0fffffff); // [crispy] high bits are cosmetic
            h = TH_Mix(h, (int) (mo->state - states));
            h = TH_Mix(h, mo->tics);
            h = TH_Mix(h, mo->movedir);
            h = TH_Mix(h, mo->movecount);
            h = TH_Mix(h, mo->reactiontime);
        }
    }
    for (i = 0; i < numsectors; i++)
    {
        h = TH_Mix(h, sectors[i].floorheight);
        h = TH_Mix(h, sectors[i].ceilingheight);
        h = TH_Mix(h, sectors[i].lightlevel);
        h = TH_Mix(h, sectors[i].special);
    }
    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (playeringame[i])
        {
            player_t *pl = &players[i];

            h = TH_Mix(h, pl->health);
            h = TH_Mix(h, pl->armorpoints);
            h = TH_Mix(h, pl->readyweapon);
            // viewz is camera only ([crispy] changes view bob).
            h = TH_Mix(h, pl->killcount);
            h = TH_Mix(h, pl->itemcount);
            h = TH_Mix(h, pl->secretcount);
        }
    }
    fprintf(tichash_fp, "%d %d %d %08x\n", gameepisode, gamemap, leveltime, h);
}
