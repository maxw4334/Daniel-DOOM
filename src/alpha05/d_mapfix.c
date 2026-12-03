//-----------------------------------------------------------------------------
//
// Daniel DOOM: fixes to the 0.5 alpha's maps, applied as each map loads, for
// lifts that can't work, steps that can't be climbed and pits that can't be
// climbed out of.  Everything else
// about the maps and the game is left as it was.  -nomapfixes turns them off.
//
// tools/alphamap_audit.py finds these (it walks each map with the engine's
// own movement rules) and simulates the same fixes with --fixed.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
//-----------------------------------------------------------------------------

#include "doomdef.h"
#include "r_local.h"
#include "p_local.h"

int mapfixes = -1;      // -1 until the command line has been read

enum { FIX_LINE_SPECIAL, FIX_LINE_TAG, FIX_LINE_FLAGS, FIX_SECTOR_FLOOR, FIX_SECTOR_TAG, FIX_SECTOR_SPECIAL };

typedef struct
{
	const char* map;
	int what;
	int index;
	int value;
} mapfix_t;

static const mapfix_t fixes05[] =
{
	// E1M2: the switch in the room with the rocket launcher's pillar has
	// special 9, which 0.5 doesn't have; its tag is the pillar's.  It lowers
	// the pillar to the floor around it.
	{ "E1M2", FIX_LINE_SPECIAL, 267, 102 },
	// E1M2: the armour's ledge is 32 units up, more than anyone can climb.
	{ "E1M2", FIX_SECTOR_FLOOR, 183, 88 },
	// E1M6: dropping into the pit next to the soulsphere's room is a trap:
	// its floor is 72 below everything around it, and its switch (raise
	// floor) has tag 0, which raised every untagged floor in the map.  The
	// switch raises the pit to the floor around it, and stepping out of the
	// pit lowers the soulsphere's ledge (tag 773, which nothing used).
	{ "E1M6", FIX_SECTOR_TAG, 139, 900 },
	{ "E1M6", FIX_LINE_SPECIAL, 693, 18 },
	{ "E1M6", FIX_LINE_TAG, 693, 900 },
	{ "E1M6", FIX_LINE_SPECIAL, 703, 19 },
	{ "E1M6", FIX_LINE_TAG, 703, 773 },
	// E1M2: the pit around the rocket launcher's pillar is 72 deep with no way
	// out.  Part of it becomes a lift (sector special 4) between the pit's
	// floor and the pillar's, so the launcher and the way out both work.
	{ "E1M2", FIX_SECTOR_SPECIAL, 10, 4 },
	// E1M7: the low room under the ledge (sector 40) is 56 below the only way
	// out; the step between is put halfway.
	{ "E1M7", FIX_SECTOR_FLOOR, 50, 72 },
	// E1M9: the room below the ledge is 96 below everything around it; the
	// 160-unit square that rises to the floor above it becomes the lift it
	// looks like.
	{ "E1M9", FIX_SECTOR_SPECIAL, 218, 4 },
	// E1M10: two pits 120 deep with no way out; 24 deep instead.
	{ "E1M10", FIX_SECTOR_FLOOR, 11, 72 },
	{ "E1M10", FIX_SECTOR_FLOOR, 15, 72 },
	// E1M13: a lit alcove 32 high, which the engine lets a player step up
	// into but not out of.
	{ "E1M13", FIX_LINE_FLAGS, 838, ML_TWOSIDED | ML_BLOCKING },
	{ NULL }
};

static boolean IsManualDoor(int special)
{
	return special == 1 || special == 26 || special == 27 || special == 28;
}

// Swaps a line's sides (and ends), so that what was its back faces the front.
static void FlipLine(int i)
{
	line_t* l = &lines[i];
	short p = l->p1;
	int s = l->side[0];

	l->p1 = l->p2;
	l->p2 = p;
	l->side[0] = l->side[1];
	l->side[1] = s;
	R_SetLineTypeAndBox(i);
}

// A closed sector that a manual-door line opens is a door; the alpha maps
// often give only one of its faces the door special, so it opens from one
// side only.  The others get the same special (and face out if they didn't).
static int BothSidedDoors(void)
{
	int d, j, k, special, count = 0;

	for (d = 0; d < numsectors; d++)
	{
		sector_t* sec = &sectors[d];
		if (sec->ceilingheight > sec->floorheight)
			continue;
		special = 0;
		for (j = 0; j < sec->linecount && !special; j++)
		{
			line_t* l = &lines[sec->lines[j]];
			if (IsManualDoor(l->special) && (l->flags & ML_TWOSIDED) && sides[l->side[1]].sector == d)
				special = l->special;
		}
		if (!special)
			continue;
		for (j = 0; j < sec->linecount; j++)
		{
			k = sec->lines[j];
			if (lines[k].special || !(lines[k].flags & ML_TWOSIDED) || (lines[k].flags & ML_BLOCKING))
				continue;
			if (sides[lines[k].side[0]].sector == d)
				FlipLine(k);
			lines[k].special = special;
			count++;
		}
	}
	return count;
}

void P_FixAlphaMap(const char* name)
{
	const mapfix_t* f;
	int n = 0;

	if (mapfixes < 0)
		mapfixes = !D_CheckParm("nomapfixes");
	if (!mapfixes)
		return;

	for (f = fixes05; f->map; f++)
	{
		if (strcasecmp(f->map, name))
			continue;
		switch (f->what)
		{
		case FIX_LINE_SPECIAL: if (f->index < numlines) lines[f->index].special = f->value; break;
		case FIX_LINE_TAG: if (f->index < numlines) lines[f->index].tag = f->value; break;
		case FIX_LINE_FLAGS: if (f->index < numlines) lines[f->index].flags = f->value; break;
		case FIX_SECTOR_FLOOR: if (f->index < numsectors) sectors[f->index].floorheight = f->value << FRACBITS; break;
		case FIX_SECTOR_TAG: if (f->index < numsectors) sectors[f->index].tag = f->value; break;
		case FIX_SECTOR_SPECIAL: if (f->index < numsectors) sectors[f->index].special = f->value; break;
		}
		n++;
	}
	n += BothSidedDoors();
	if (n)
		printf("%s: %d map fixes\n", name, n);
}
