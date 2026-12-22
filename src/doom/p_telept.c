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
//	Teleportation.
//




#include "doomdef.h"
#include "doomstat.h"

#include "s_sound.h"

#include "m_misc.h"
#include "m_random.h"
#include "p_local.h"
#include "mp_game.h"
#include "tables.h"


// Data.
#include "sounds.h"

// State.
#include "r_state.h"



// [Daniel DOOM] Is a teammate in the way at X, Y whom friendly fire off
// keeps from being telefragged?
static boolean P_TeammateAt(const mobj_t *thing, fixed_t x, fixed_t y)
{
    int i;

    if (!thing->player || !netgame || demoplayback || MP_FriendlyFire())
    {
	return false;
    }
    for (i = 0; i < MAXPLAYERS; i++)
    {
	const mobj_t *const mo = players[i].mo;

	if (playeringame[i] && mo != NULL && mo != thing && mo->health > 0
	 && MP_Allies(thing->player - players, i)
	 && abs(mo->x - x) < mo->radius + thing->radius
	 && abs(mo->y - y) < mo->radius + thing->radius)
	{
	    return true;
	}
    }
    return false;
}

//
// TELEPORTATION
//
int
EV_Teleport
( line_t*	line,
  int		side,
  mobj_t*	thing )
{
    int		i;
    int		tag;
    mobj_t*	m;
    mobj_t*	fog;
    unsigned	an;
    thinker_t*	thinker;
    sector_t*	sector;
    fixed_t	oldx;
    fixed_t	oldy;
    fixed_t	oldz;

    // don't teleport missiles
    if (thing->flags & MF_MISSILE)
	return 0;		

    // Don't teleport if hit back of line,
    //  so you can get out of teleporter.
    if (side == 1)		
	return 0;	

    
    tag = line->tag;
    for (i = 0; i < numsectors; i++)
    {
	if (sectors[ i ].tag == tag )
	{
	    for (thinker = thinkercap.next;
		 thinker != &thinkercap;
		 thinker = thinker->next)
	    {
		// not a mobj
		if (thinker->function.acp1 != (actionf_p1)P_MobjThinker)
		    continue;	

		m = (mobj_t *)thinker;
		
		// not a teleportman
		if (m->type != MT_TELEPORTMAN )
		    continue;		

		sector = m->subsector->sector;
		// wrong sector
		if (sector-sectors != i )
		    continue;	

		oldx = thing->x;
		oldy = thing->y;
		oldz = thing->z;
				
		// [Daniel DOOM] a teammate stands there who can not be
		// telefragged: arrive beside, not inside
		if (P_TeammateAt(thing, m->x, m->y)
		 && P_PlaceBeside(thing, m))
		    ;
		else
		if (!P_TeleportMove (thing, m->x, m->y))
		    return 0;

                // The first Final Doom executable does not set thing->z
                // when teleporting. This quirk is unique to this
                // particular version; the later version included in
                // some versions of the Id Anthology fixed this.

                if (gameversion != exe_final)
		    thing->z = thing->floorz;

		if (thing->player)
		{
		    thing->player->viewz = thing->z+thing->player->viewheight;
		    // [crispy] center view after teleporting
		    thing->player->centering = true;
		}

		// spawn teleport fog at source and destination
		fog = P_SpawnMobj (oldx, oldy, oldz, MT_TFOG);
		S_StartSound (fog, sfx_telept);
		an = m->angle >> ANGLETOFINESHIFT;
		fog = P_SpawnMobj (thing->x+20*finecosine[an], thing->y+20*finesine[an]
				   , thing->z, MT_TFOG);

		// emit sound, where?
		S_StartSound (fog, sfx_telept);
		
		// don't move for a bit
		if (thing->player)
		    thing->reactiontime = 18;	

		thing->angle = m->angle;
		thing->momx = thing->momy = thing->momz = 0;
		return 1;
	    }	
	}
    }
    return 0;
}

// [Daniel DOOM] An exit in a deathmatch that runs to its limit (see
// MP_ExitsOff): TRUE if it does nothing, and tells the player.
boolean P_ExitsOff(mobj_t *thing)
{
    static char text[2][48];

    if (!MP_ExitsOff())
    {
	return false;
    }
    if (thing->player)
    {
	char *const msg = text[thing->player == &players[displayplayer]];

	if (MP_FragLimit() > 0)
	    M_snprintf(msg, sizeof(text[0]), "No way out: first to %d wins",
	               MP_FragLimit());
	else
	    M_snprintf(msg, sizeof(text[0]), "No way out until time is up");
	thing->player->message = msg;
    }
    return true;
}

// Some exits are pits with no other way out, so a walk-over exit that does
// nothing puts the player at a deathmatch start.
void P_TeleportToStart(mobj_t *thing)
{
    const int starts = deathmatch_p - deathmatchstarts;
    const fixed_t oldx = thing->x, oldy = thing->y, oldz = thing->z;
    const mapthing_t *spot = NULL;
    unsigned an;
    mobj_t *fog;
    int i;

    if (!thing->player || starts <= 0)
    {
	return;
    }
    for (i = 0; i < 20; i++)
    {
	spot = &deathmatchstarts[P_Random() % starts];
	if (P_CheckPosition(thing, spot->x << FRACBITS, spot->y << FRACBITS))
	{
	    break;
	}
    }
    // (this also forgets the lines P_CheckPosition found there)
    if (!P_TeleportMove(thing, spot->x << FRACBITS, spot->y << FRACBITS))
    {
	return;
    }
    thing->z = thing->floorz;
    thing->player->viewz = thing->z + thing->player->viewheight;
    thing->player->centering = true;
    thing->angle = ANG45 * (spot->angle / 45);
    thing->momx = thing->momy = thing->momz = 0;
    thing->reactiontime = 18;
    fog = P_SpawnMobj(oldx, oldy, oldz, MT_TFOG);
    S_StartSound(fog, sfx_telept);
    an = thing->angle >> ANGLETOFINESHIFT;
    fog = P_SpawnMobj(thing->x + 20 * finecosine[an],
                      thing->y + 20 * finesine[an], thing->z, MT_TFOG);
    S_StartSound(fog, sfx_telept);
}
