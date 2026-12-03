//-----------------------------------------------------------------------------
//
// Daniel DOOM: frames between the 0.5 alpha's 35 game tics per second.
//
// Before each game tic, where everything is gets noted.  A frame drawn
// between tics puts things, the view and moving floors and ceilings part of
// the way from there to where they are now, draws, and puts them back.  The
// game itself never sees the in-between positions.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
//-----------------------------------------------------------------------------

#include "doomdef.h"
#include "p_local.h"
#include "r_interp.h"

int uncapped = 1;
extern int ticcount;

static int stamp;
static sector_t* isectors;
static int inumsectors;
static fixed_t* ifloor, * iceiling;     // at the last tic
static fixed_t* cfloor, * cceiling;     // now, kept while drawing
static int iviewz, iviewsector, ivalid;

#define TELEPORTDIST (64 * FRACUNIT)

void R_InterpInit(void)
{
	if (D_CheckParm("capped"))
		uncapped = 0;
}

// The game is about to run a tic.
void R_InterpSnapshot(void)
{
	int i;
	thing_t* t;

	if (!uncapped)
		return;
	stamp++;
	if (sectors != isectors || numsectors != inumsectors)
	{
		free(ifloor);
		ifloor = malloc(sizeof(fixed_t) * 4 * (numsectors + 1));
		if (ifloor == NULL)
		{
			uncapped = 0;
			return;
		}
		iceiling = ifloor + numsectors;
		cfloor = iceiling + numsectors;
		cceiling = cfloor + numsectors;
		isectors = sectors;
		inumsectors = numsectors;
	}
	for (i = 0; i < numsectors; i++)
	{
		ifloor[i] = sectors[i].floorheight;
		iceiling[i] = sectors[i].ceilingheight;
		for (t = sectors[i].things; t; t = t->next)
		{
			t->ix = t->x;
			t->iy = t->y;
			t->iz = t->z;
			t->iangle = t->angle;
			t->istamp = stamp;
		}
	}
	iviewz = playerobjs[viewplayer].viewz;
	iviewsector = playerobjs[viewplayer].r ? playerobjs[viewplayer].r->sector : 0;
	ivalid = 1;
}

// A new level: nothing to come from.
void R_InterpReset(void)
{
	ivalid = 0;
	isectors = NULL;
}

static fixed_t Lerp(fixed_t a, fixed_t b, fixed_t frac)
{
	return a + (fixed_t)(((long long)(b - a) * frac) >> FRACBITS);
}

static int LerpAngle(int a, int b, fixed_t frac)
{
	int d = ((b - a + NUMANGLES / 2) & ANGLEMASK) - NUMANGLES / 2;
	return (a + (int)(((long long)d * frac) >> FRACBITS)) & ANGLEMASK;
}

// Even-odd test against the sector's own lines.
static boolean PointInSector(int s, fixed_t x, fixed_t y)
{
	sector_t* sec = &sectors[s];
	boolean in = false;
	int i;

	for (i = 0; i < sec->linecount; i++)
	{
		line_t* l = &lines[sec->lines[i]];
		point_t* a = &points[l->p1];
		point_t* b = &points[l->p2];
		if ((a->y > y) != (b->y > y))
		{
			double cx = a->x + (double)(b->x - a->x) * (double)(y - a->y) / (double)(b->y - a->y);
			if (x < cx)
				in = !in;
		}
	}
	return in;
}

static int FindViewSector(int cur, int prev, fixed_t x, fixed_t y)
{
	int i;

	if (PointInSector(cur, x, y))
		return cur;
	if (prev >= 0 && prev < numsectors && PointInSector(prev, x, y))
		return prev;
	for (i = 0; i < sectors[cur].linecount; i++)
	{
		line_t* l = &lines[sectors[cur].lines[i]];
		int s;
		if (!(l->flags & ML_TWOSIDED))
			continue;
		s = sides[l->side[0]].sector == cur ? sides[l->side[1]].sector : sides[l->side[0]].sector;
		if (PointInSector(s, x, y))
			return s;
	}
	return cur;
}

static boolean Near(thing_t* t)
{
	return abs(t->x - t->ix) < TELEPORTDIST && abs(t->y - t->iy) < TELEPORTDIST && abs(t->z - t->iz) < TELEPORTDIST;
}

// How far into the current tic the display is (0..FRACUNIT).
fixed_t R_InterpFrac(void)
{
	double f = IO_TicPosition() - ticcount;
	if (f < 0)
		f = 0;
	if (f > 1)
		f = 1;
	return (fixed_t)(f * FRACUNIT);
}

// R_RenderView for the view player, part of the way through the tic.
void R_InterpRenderView(void)
{
	player_t* pl = &playerobjs[viewplayer];
	thing_t* viewer = pl->r;
	fixed_t frac, x, y, z;
	int angle, sector, i;
	thing_t* t;

	if (!uncapped || !ivalid || isectors != sectors || numsectors != inumsectors)
	{
		R_RenderView(viewer->sector, viewer->x, viewer->y, pl->viewz, viewer->angle + viewplayerangle & ANGLEMASK);
		return;
	}

	frac = R_InterpFrac();
	for (i = 0; i < numsectors; i++)
	{
		cfloor[i] = sectors[i].floorheight;
		cceiling[i] = sectors[i].ceilingheight;
		sectors[i].floorheight = Lerp(ifloor[i], cfloor[i], frac);
		sectors[i].ceilingheight = Lerp(iceiling[i], cceiling[i], frac);
		for (t = sectors[i].things; t; t = t->next)
		{
			t->cx = t->x;
			t->cy = t->y;
			t->cz = t->z;
			t->cangle = t->angle;
			if (t->istamp == stamp && Near(t))
			{
				t->x = Lerp(t->ix, t->x, frac);
				t->y = Lerp(t->iy, t->y, frac);
				t->z = Lerp(t->iz, t->z, frac);
				t->angle = LerpAngle(t->iangle, t->angle, frac);
			}
		}
	}

	x = viewer->x;
	y = viewer->y;
	angle = viewer->angle;
	z = viewer->istamp == stamp && Near(viewer) ? Lerp(iviewz, pl->viewz, frac) : pl->viewz;
	sector = viewer->sector;
	if (x != viewer->cx || y != viewer->cy)
		sector = FindViewSector(viewer->sector, iviewsector, x, y);

	R_RenderView(sector, x, y, z, angle + viewplayerangle & ANGLEMASK);

	for (i = 0; i < numsectors; i++)
	{
		sectors[i].floorheight = cfloor[i];
		sectors[i].ceilingheight = cceiling[i];
		for (t = sectors[i].things; t; t = t->next)
		{
			t->x = t->cx;
			t->y = t->cy;
			t->z = t->cz;
			t->angle = t->cangle;
		}
	}
}
