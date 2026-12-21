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
//	Rendering main loop and setup functions,
//	 utility functions (BSP, geometry, trigonometry).
//	See tables.c, too.
//





#include <stdlib.h>
#include <math.h>
#include <string.h>


#include "doomdef.h"
#include "doomstat.h"
#include "mp_game.h" // [Daniel DOOM]
#include "psx_conv.h" // [Daniel DOOM] // [AM] leveltime, paused, menuactive
#include "d_loop.h"

#include "m_bbox.h"
#include "m_menu.h"

#include "i_system.h" // [crispy] I_Realloc()
#include "m_argv.h"
#include "p_local.h" // [crispy] MLOOKUNIT
#include "r_mt.h"
#include "r_local.h"
#include "jag_conv.h" // [Daniel DOOM]
#include "r_sky.h"
#include "st_stuff.h" // [crispy] ST_refreshBackground()
#include "a11y.h" // [crispy] A11Y

#include "p_mapformat.h" // [crispy] support extended node formats
#include "r_gl.h" // [Daniel DOOM] hardware renderer
#include "i_glvideo.h"
#include <math.h>

// [Daniel DOOM] the hardware renderer's view pitch, in radians (up > 0)
double r_gl_pitch;
double r_gl_shear;




// Fineangles in the SCREENWIDTH wide window.
#define FIELDOFVIEW		2048	



int			viewangleoffset;

// increment every time a check is made
int			validcount = 1;		


lighttable_t*		fixedcolormap;

int			centerx;
int			centery;

fixed_t			centerxfrac;
fixed_t			centeryfrac;
fixed_t			projection;
// [Daniel DOOM] heights on screen: with square pixels a unit of height
// takes 6/5 the pixels a unit of width does (Doom's pixels were tall)
fixed_t			pixelaspect = FRACUNIT;
fixed_t			projectiony;

// just for profiling purposes
int			framecount;	

int			sscount;
int			linecount;
int			loopcount;

fixed_t			viewx;
fixed_t			viewy;
fixed_t			viewz;

angle_t			viewangle;
localview_t		localview; // [crispy]

fixed_t			viewcos;
fixed_t			viewsin;

player_t*		viewplayer;

// 0 = high, 1 = low
int			detailshift;	

//
// precalculated math tables
//
angle_t			clipangle;

// The viewangletox[viewangle + FINEANGLES/4] lookup
// maps the visible view angles to screen X coordinates,
// flattening the arc to a flat projection plane.
// There will be many angles mapped to the same X. 
int			viewangletox[FINEANGLES/2];

// The xtoviewangleangle[] table maps a screen pixel
// to the lowest viewangle that maps back to x ranges
// from clipangle to -clipangle.
angle_t			xtoviewangle[MAXWIDTH+1];

// [crispy] parameterized for smooth diminishing lighting
lighttable_t***		scalelight = NULL;
lighttable_t**		scalelightfixed = NULL;
lighttable_t***		zlight = NULL;

// bumped light from gun blasts
int			extralight;			

// [crispy] parameterized for smooth diminishing lighting
int NUMCOLORMAPS;
int LIGHTLEVELS;
int LIGHTSEGSHIFT;
int LIGHTBRIGHT;
int MAXLIGHTSCALE;
int LIGHTSCALESHIFT;
int MAXLIGHTZ;
int LIGHTZSHIFT;


void (*colfunc) (void);
void (*basecolfunc) (void);
void (*fuzzcolfunc) (void);
void (*transcolfunc) (void);
void (*tlcolfunc) (void);
void (*spanfunc) (void);



//
// R_AddPointToBox
// Expand a given bbox
// so that it encloses a given point.
//
void
R_AddPointToBox
( int		x,
  int		y,
  fixed_t*	box )
{
    if (x< box[BOXLEFT])
	box[BOXLEFT] = x;
    if (x> box[BOXRIGHT])
	box[BOXRIGHT] = x;
    if (y< box[BOXBOTTOM])
	box[BOXBOTTOM] = y;
    if (y> box[BOXTOP])
	box[BOXTOP] = y;
}


//
// R_PointOnSide
// Traverse BSP (sub) tree,
//  check point against partition plane.
// Returns side 0 (front) or 1 (back).
//
int
R_PointOnSide
( fixed_t	x,
  fixed_t	y,
  node_t*	node )
{
    fixed_t	dx;
    fixed_t	dy;
    fixed_t	left;
    fixed_t	right;
	
    if (!node->dx)
    {
	if (x <= node->x)
	    return node->dy > 0;
	
	return node->dy < 0;
    }
    if (!node->dy)
    {
	if (y <= node->y)
	    return node->dx < 0;
	
	return node->dx > 0;
    }
	
    dx = (x - node->x);
    dy = (y - node->y);
	
    // Try to quickly decide by looking at sign bits.
    if ( (node->dy ^ node->dx ^ dx ^ dy)&0x80000000 )
    {
	if  ( (node->dy ^ dx) & 0x80000000 )
	{
	    // (left is negative)
	    return 1;
	}
	return 0;
    }

    left = FixedMul ( node->dy>>FRACBITS , dx );
    right = FixedMul ( dy , node->dx>>FRACBITS );
	
    if (right < left)
    {
	// front side
	return 0;
    }
    // back side
    return 1;			
}


int
R_PointOnSegSide
( fixed_t	x,
  fixed_t	y,
  seg_t*	line )
{
    fixed_t	lx;
    fixed_t	ly;
    fixed_t	ldx;
    fixed_t	ldy;
    fixed_t	dx;
    fixed_t	dy;
    fixed_t	left;
    fixed_t	right;
	
    lx = line->v1->x;
    ly = line->v1->y;
	
    ldx = line->v2->x - lx;
    ldy = line->v2->y - ly;
	
    if (!ldx)
    {
	if (x <= lx)
	    return ldy > 0;
	
	return ldy < 0;
    }
    if (!ldy)
    {
	if (y <= ly)
	    return ldx < 0;
	
	return ldx > 0;
    }
	
    dx = (x - lx);
    dy = (y - ly);
	
    // Try to quickly decide by looking at sign bits.
    if ( (ldy ^ ldx ^ dx ^ dy)&0x80000000 )
    {
	if  ( (ldy ^ dx) & 0x80000000 )
	{
	    // (left is negative)
	    return 1;
	}
	return 0;
    }

    left = FixedMul ( ldy>>FRACBITS , dx );
    right = FixedMul ( dy , ldx>>FRACBITS );
	
    if (right < left)
    {
	// front side
	return 0;
    }
    // back side
    return 1;			
}


//
// R_PointToAngle
// To get a global angle from cartesian coordinates,
//  the coordinates are flipped until they are in
//  the first octant of the coordinate system, then
//  the y (<=x) is scaled and divided by x to get a
//  tangent (slope) value which is looked up in the
//  tantoangle[] table.

//




// [crispy] turned into a general R_PointToAngle() flavor
// called with either slope_div = SlopeDivCrispy() from R_PointToAngleCrispy()
// or slope_div = SlopeDiv() else
angle_t
R_PointToAngleSlope
( fixed_t	x,
  fixed_t	y,
  int (*slope_div) (unsigned int num, unsigned int den))
{	
    x -= viewx;
    y -= viewy;
    
    if ( (!x) && (!y) )
	return 0;

    if (x>= 0)
    {
	// x >=0
	if (y>= 0)
	{
	    // y>= 0

	    if (x>y)
	    {
		// octant 0
		return tantoangle[slope_div(y,x)];
	    }
	    else
	    {
		// octant 1
		return ANG90-1-tantoangle[slope_div(x,y)];
	    }
	}
	else
	{
	    // y<0
	    y = -y;

	    if (x>y)
	    {
		// octant 8
		return -tantoangle[slope_div(y,x)];
	    }
	    else
	    {
		// octant 7
		return ANG270+tantoangle[slope_div(x,y)];
	    }
	}
    }
    else
    {
	// x<0
	x = -x;

	if (y>= 0)
	{
	    // y>= 0
	    if (x>y)
	    {
		// octant 3
		return ANG180-1-tantoangle[slope_div(y,x)];
	    }
	    else
	    {
		// octant 2
		return ANG90+ tantoangle[slope_div(x,y)];
	    }
	}
	else
	{
	    // y<0
	    y = -y;

	    if (x>y)
	    {
		// octant 4
		return ANG180+tantoangle[slope_div(y,x)];
	    }
	    else
	    {
		 // octant 5
		return ANG270-1-tantoangle[slope_div(x,y)];
	    }
	}
    }
    return 0;
}

angle_t
R_PointToAngle
( fixed_t	x,
  fixed_t	y )
{
    return R_PointToAngleSlope (x, y, SlopeDiv);
}

// [crispy] overflow-safe R_PointToAngle() flavor
// called only from R_CheckBBox(), R_AddLine() and P_SegLengths()
angle_t
R_PointToAngleCrispy
( fixed_t	x,
  fixed_t	y )
{
    // [crispy] fix overflows for very long distances
    int64_t y_viewy = (int64_t)y - viewy;
    int64_t x_viewx = (int64_t)x - viewx;

    // [crispy] the worst that could happen is e.g. INT_MIN-INT_MAX = 2*INT_MIN
    if (x_viewx < INT_MIN || x_viewx > INT_MAX ||
        y_viewy < INT_MIN || y_viewy > INT_MAX)
    {
	// [crispy] preserving the angle by halfing the distance in both directions
	x = x_viewx / 2 + viewx;
	y = y_viewy / 2 + viewy;
    }

    return R_PointToAngleSlope (x, y, SlopeDivCrispy);
}

angle_t
R_PointToAngle2
( fixed_t	x1,
  fixed_t	y1,
  fixed_t	x2,
  fixed_t	y2 )
{	
    viewx = x1;
    viewy = y1;
    
    // [crispy] R_PointToAngle2() is never called during rendering
    return R_PointToAngleSlope (x2, y2, SlopeDiv);
}


fixed_t
R_PointToDist
( fixed_t	x,
  fixed_t	y )
{
    int		angle;
    fixed_t	dx;
    fixed_t	dy;
    fixed_t	temp;
    fixed_t	dist;
    fixed_t     frac;
	
    dx = abs(x - viewx);
    dy = abs(y - viewy);
	
    if (dy>dx)
    {
	temp = dx;
	dx = dy;
	dy = temp;
    }

    // Fix crashes in udm1.wad

    if (dx != 0)
    {
        frac = FixedDiv(dy, dx);
    }
    else
    {
	frac = 0;
    }
	
    angle = (tantoangle[frac>>DBITS]+ANG90) >> ANGLETOFINESHIFT;

    // use as cosine
    dist = FixedDiv (dx, finesine[angle] );	
	
    return dist;
}




//
// R_InitPointToAngle
//
void R_InitPointToAngle (void)
{
    // UNUSED - now getting from tables.c
#if 0
    int	i;
    long	t;
    float	f;
//
// slope (tangent) to angle lookup
//
    for (i=0 ; i<=SLOPERANGE ; i++)
    {
	f = atan( (float)i/SLOPERANGE )/(3.141592657*2);
	t = 0xffffffff*f;
	tantoangle[i] = t;
    }
#endif
}


// [crispy] WiggleFix: move R_ScaleFromGlobalAngle function to r_segs.c,
// above R_StoreWallRange
#if 0
//
// R_ScaleFromGlobalAngle
// Returns the texture mapping scale
//  for the current line (horizontal span)
//  at the given angle.
// rw_distance must be calculated first.
//
fixed_t R_ScaleFromGlobalAngle (angle_t visangle)
{
    fixed_t		scale;
    angle_t		anglea;
    angle_t		angleb;
    int			sinea;
    int			sineb;
    fixed_t		num;
    int			den;

    // UNUSED
#if 0
{
    fixed_t		dist;
    fixed_t		z;
    fixed_t		sinv;
    fixed_t		cosv;
	
    sinv = finesine[(visangle-rw_normalangle)>>ANGLETOFINESHIFT];	
    dist = FixedDiv (rw_distance, sinv);
    cosv = finecosine[(viewangle-visangle)>>ANGLETOFINESHIFT];
    z = abs(FixedMul (dist, cosv));
    scale = FixedDiv(projection, z);
    return scale;
}
#endif

    anglea = ANG90 + (visangle-viewangle);
    angleb = ANG90 + (visangle-rw_normalangle);

    // both sines are allways positive
    sinea = finesine[anglea>>ANGLETOFINESHIFT];	
    sineb = finesine[angleb>>ANGLETOFINESHIFT];
    num = FixedMul(projectiony,sineb)<<detailshift;
    den = FixedMul(rw_distance,sinea);

    if (den > num>>FRACBITS)
    {
	scale = FixedDiv (num, den);

	if (scale > 64*FRACUNIT)
	    scale = 64*FRACUNIT;
	else if (scale < 256)
	    scale = 256;
    }
    else
	scale = 64*FRACUNIT;
	
    return scale;
}
#endif


//
// R_InitTables
//
void R_InitTables (void)
{
    // UNUSED: now getting from tables.c
#if 0
    int		i;
    float	a;
    float	fv;
    int		t;
    
    // viewangle tangent table
    for (i=0 ; i<FINEANGLES/2 ; i++)
    {
	a = (i-FINEANGLES/4+0.5)*PI*2/FINEANGLES;
	fv = FRACUNIT*tan (a);
	t = fv;
	finetangent[i] = t;
    }
    
    // finesine table
    for (i=0 ; i<5*FINEANGLES/4 ; i++)
    {
	// OPTIMIZE: mirror...
	a = (i+0.5)*PI*2/FINEANGLES;
	t = FRACUNIT*sin (a);
	finesine[i] = t;
    }
#endif

}



// [crispy] in widescreen mode, make sure the same number of horizontal
// pixels shows the same part of the game scene as in regular rendering mode
int scaledviewwidth_nonwide; // [Daniel DOOM] used by r_gl.c
static int viewwidth_nonwide;
static fixed_t centerxfrac_nonwide;

// [Daniel DOOM] field of view.  Doom's 90 degrees span the 4:3 part of the
// view; other values change the focal length, horizontally and vertically
// alike.  At 90 every table comes out exactly as before.
#define FOV_MIN 60
#define FOV_MAX 130

int r_split_views = 1;
int r_split_view = 0;
static int tables_fov;	// the one the software renderer's tables are for

int R_FieldOfView(void)
{
    // split screen: players 2 to 4 may have their own
    const int own = r_split_views > 1 && r_split_view < MAXHUMANS
                    ? mp_player[r_split_view].fov : 0;
    const int fov = own ? own : crispy->fov;

    return fov < FOV_MIN ? FOV_MIN : fov > FOV_MAX ? FOV_MAX : fov;
}

// tan(fov/2), 1.0 at Doom's 90 degrees
static fixed_t FovTangent(void)
{
    const int fov = R_FieldOfView();

    if (fov == 90)
    {
        return FRACUNIT;
    }
    return (fixed_t) (tan(fov * 3.14159265358979 / 360.0) * FRACUNIT);
}

//
// R_InitTextureMapping
//
void R_InitTextureMapping (void)
{
    int			i;
    int			x;
    int			t;
    fixed_t		focallength;
    
    // Use tangent table to generate viewangletox:
    //  viewangletox will give the next greatest x
    //  after the view angle.
    //
    // Calc focallength
    //  so FIELDOFVIEW angles covers SCREENWIDTH.
    if (R_FieldOfView() == 90)
    focallength = FixedDiv (centerxfrac_nonwide,
			    finetangent[FINEANGLES/4+FIELDOFVIEW/2] );
    else
    focallength = FixedDiv (centerxfrac_nonwide, FovTangent());
	
    // [Daniel DOOM] a wide field of view reaches past tan 2 at the edges;
    // angles past the edge clamp to it either way.
    for (i=0 ; i<FINEANGLES/2 ; i++)
    {
	if (finetangent[i] > FRACUNIT*8)
	    t = -1;
	else if (finetangent[i] < -FRACUNIT*8)
	    t = viewwidth+1;
	else
	{
	    t = FixedMul (finetangent[i], focallength);
	    t = (centerxfrac - t+FRACUNIT-1)>>FRACBITS;

	    if (t < -1)
		t = -1;
	    else if (t>viewwidth+1)
		t = viewwidth+1;
	}
	viewangletox[i] = t;
    }
    
    // Scan viewangletox[] to generate xtoviewangle[]:
    //  xtoviewangle will give the smallest view angle
    //  that maps to x.	
    // [Daniel DOOM] the table only ever goes down, so one pass from the
    // right finds them all
    i = 0;
    for (x=viewwidth;x>=0;x--)
    {
	while (viewangletox[i]>x)
	    i++;
	xtoviewangle[x] = (i<<ANGLETOFINESHIFT)-ANG90;
    }
    
    // Take out the fencepost cases from viewangletox.
    for (i=0 ; i<FINEANGLES/2 ; i++)
    {
	t = FixedMul (finetangent[i], focallength);
	t = centerx - t;
	
	if (viewangletox[i] == -1)
	    viewangletox[i] = 0;
	else if (viewangletox[i] == viewwidth+1)
	    viewangletox[i]  = viewwidth;
    }
	
    clipangle = xtoviewangle[0];

    // [Daniel DOOM] Negating an angle steps the tangent table one entry
    // off, so with a widescreen view the right edge's angle mapped to the
    // last column but one, and that column was never drawn. Angles at the
    // right edge or past it belong at the edge.
    for (i = 0; i <= (int) ((ANG90 - clipangle) >> ANGLETOFINESHIFT); i++)
    {
        if (viewangletox[i] < viewwidth)
        {
            viewangletox[i] = viewwidth;
        }
    }
}



//
// R_InitLightTables
// Only inits the zlight table,
//  because the scalelight table changes with view size.
//
#define DISTMAP		2

void R_InitLightTables (void)
{
    int		i;
    int		j;
    int		level;
    int		startmap; 	
    int		scale;
    
    if (scalelight)
    {
	for (i = 0; i < LIGHTLEVELS; i++)
	{
		free(scalelight[i]);
	}
	free(scalelight);
    }

    if (scalelightfixed)
    {
	free(scalelightfixed);
    }

    if (zlight)
    {
	for (i = 0; i < LIGHTLEVELS; i++)
	{
		free(zlight[i]);
	}
	free(zlight);
    }

   // [crispy] smooth diminishing lighting
    if (crispy->smoothlight)
    {
#ifdef CRISPY_TRUECOLOR
    if (crispy->truecolor)
    {
	    // [crispy] if in TrueColor mode, use smoothest diminished lighting
	    LIGHTLEVELS =      16 << 4;
	    LIGHTSEGSHIFT =     4 -  4;
	    LIGHTBRIGHT =       1 << 4;
	    MAXLIGHTSCALE =    48 << 3;
	    LIGHTSCALESHIFT =  12 -  3;
	    MAXLIGHTZ =       128 << 6;
	    LIGHTZSHIFT =      20 -  6;
    }
    else
#endif
    {
	    // [crispy] else, use paletted approach
	    LIGHTLEVELS =      16 << 1;
	    LIGHTSEGSHIFT =     4 -  1;
	    LIGHTBRIGHT =       1 << 1;
	    MAXLIGHTSCALE =    48 << 0;
	    LIGHTSCALESHIFT =  12 -  0;
	    MAXLIGHTZ =       128 << 3;
	    LIGHTZSHIFT =      20 -  3;
    }
    }
    else
    {
	LIGHTLEVELS =      16;
	LIGHTSEGSHIFT =     4;
	LIGHTBRIGHT =       1;
	MAXLIGHTSCALE =    48;
	LIGHTSCALESHIFT =  12;
	MAXLIGHTZ =       128;
	LIGHTZSHIFT =      20;
    }

    scalelight = malloc(LIGHTLEVELS * sizeof(*scalelight));
    scalelightfixed = malloc(MAXLIGHTSCALE * sizeof(*scalelightfixed));
    zlight = malloc(LIGHTLEVELS * sizeof(*zlight));

    // Calculate the light levels to use
    //  for each level / distance combination.
    for (i=0 ; i< LIGHTLEVELS ; i++)
    {
	scalelight[i] = malloc(MAXLIGHTSCALE * sizeof(**scalelight));
	zlight[i] = malloc(MAXLIGHTZ * sizeof(**zlight));

	startmap = ((LIGHTLEVELS-LIGHTBRIGHT-i)*2)*NUMCOLORMAPS/LIGHTLEVELS;
	for (j=0 ; j<MAXLIGHTZ ; j++)
	{
	    scale = FixedDiv ((ORIGWIDTH/2*FRACUNIT), (j+1)<<LIGHTZSHIFT);
	    scale >>= LIGHTSCALESHIFT;
	    level = startmap - scale/DISTMAP;
	    
	    if (level < 0)
		level = 0;

	    if (level >= NUMCOLORMAPS)
		level = NUMCOLORMAPS-1;

	    // [Daniel DOOM] PSX flats: intensity 160 - distance / 2
	    if (psxmode && NUMCOLORMAPS == 32)
	    {
		level = PSX_LightRow(i * 256 / LIGHTLEVELS + 128 / LIGHTLEVELS,
		                     160 - (((j + 1) << LIGHTZSHIFT) >> FRACBITS) / 2);
	    }

	    zlight[i][j] = colormaps + level*256;
	}
    }
}



//
// R_SetViewSize
// Do not really change anything here,
//  because it might be in the middle of a refresh.
// The change will take effect next refresh.
//
boolean		setsizeneeded;
int		setblocks;
int		setdetail;

// [crispy] lookup table for horizontal screen coordinates
int		flipscreenwidth[MAXWIDTH];
int		*flipviewwidth;

void
R_SetViewSize
( int		blocks,
  int		detail )
{
    setsizeneeded = true;
    setblocks = blocks;
    setdetail = detail;
}


//
// R_ExecuteSetViewSize
//
// [Daniel DOOM] split screen: how many views share the screen, top to
// bottom, and which one is being drawn
int r_split_layout = 0;     // two views: 0 top and bottom, 1 side by side

// the grid the views make: columns and rows
static void SplitGrid(int *cols, int *rows)
{
    if (r_split_views > 2)
    {
        *cols = *rows = 2;
    }
    else if (r_split_layout == 1)
    {
        *cols = 2;
        *rows = 1;
    }
    else
    {
        *cols = 1;
        *rows = r_split_views > 1 ? 2 : 1;
    }
}

void R_SetSplitLayout(int layout)
{
    if (layout != r_split_layout)
    {
	r_split_layout = layout;
	setsizeneeded = true;
    }
}

void R_SetSplitViews(int n)
{
    if (n != r_split_views)
    {
	r_split_views = n < 1 ? 1 : n;
	r_split_view = 0;
	setsizeneeded = true;
    }
}

void R_SetSplitView(int view)
{
    extern pixel_t *ylookup[];
    extern int columnofs[];
    int i, cols, rows;

    SplitGrid(&cols, &rows);
    r_split_view = view;
    // a view with another field of view needs its own tables
    if (R_FieldOfView() != tables_fov)
    {
	R_ExecuteSetViewSize();
    }
    viewwindowx = (view % cols) * scaledviewwidth;
    viewwindowy = (view / cols) * viewheight;
    for (i = 0; i < viewheight; i++)
    {
	ylookup[i] = I_VideoBuffer + (i + viewwindowy) * SCREENWIDTH;
    }
    for (i = 0; i < scaledviewwidth; i++)
    {
	columnofs[i] = viewwindowx + i;
    }
}

// The row slopes for free look at pitch J - LOOKDIRMIN, for the current view
// size and field of view
static boolean yslopes_done[LOOKDIRS];

static fixed_t *YSlopes (int j)
{
    if (!yslopes_done[j])
    {
	const fixed_t num0 = SQUAREPIXELS
	    ? FixedMul((viewwidth_nonwide<<detailshift)/2*FRACUNIT, pixelaspect)
	    : (viewwidth_nonwide<<detailshift)/2*FRACUNIT;
	const fixed_t num = FixedDiv(num0, FovTangent());
	const int horizon = viewheight/2 + HIRES(j-LOOKDIRMIN) * (screenblocks < 11 ? screenblocks : 11) / 10;
	int i;

	for (i = 0; i < viewheight; i++)
	{
	    const fixed_t dy = abs(((i-horizon)<<FRACBITS)+FRACUNIT/2);

	    yslopes[j][i] = FixedDiv (num, dy);
	}
	yslopes_done[j] = true;
    }
    return yslopes[j];
}

void R_ExecuteSetViewSize (void)
{
    fixed_t	cosadj;
    int		i;
    int		j;
    int		level;
    int		startmap; 	

    setsizeneeded = false;
    tables_fov = R_FieldOfView();

    // [Daniel DOOM] split screen: each player's view is the screen's
    // full width and an equal share of its height (the status bar is
    // replaced by a small HUD in each view)
    if (r_split_views > 1)
    {
	int cols, rows;

	SplitGrid(&cols, &rows);
	scaledviewwidth_nonwide = NONWIDEWIDTH / cols;
	scaledviewwidth = (SCREENWIDTH / cols) & ~1;
	viewheight = (SCREENHEIGHT / rows) & ~1;
    }
    else
    if (setblocks >= 11) // [crispy] Crispy HUD
    {
	scaledviewwidth_nonwide = NONWIDEWIDTH;
	scaledviewwidth = SCREENWIDTH;
	viewheight = SCREENHEIGHT;
    }
    // [crispy] hard-code to SCREENWIDTH and SCREENHEIGHT minus status bar height
    else if (setblocks == 10)
    {
	scaledviewwidth_nonwide = NONWIDEWIDTH;
	scaledviewwidth = SCREENWIDTH;
	viewheight = SCREENHEIGHT-(HIRES(ST_HEIGHT));
	// [Daniel DOOM] the Jaguar's bar is eight rows taller
	if (JAG_OWNBAR)
	{
	    viewheight -= HIRES(8);
	}
    }
    else
    {
	scaledviewwidth_nonwide = HIRESX((setblocks*32));
	viewheight = HIRES(((setblocks*168/10)&~7));

	// [crispy] regular viewwidth in non-widescreen mode
	if (crispy->widescreen)
	{
		const int widescreen_edge_aligner = HIRESX(8) - 1;

		scaledviewwidth = viewheight*SCREENWIDTH/(SCREENHEIGHT-(HIRES(ST_HEIGHT)));
		// [crispy] make sure scaledviewwidth is an integer multiple of the bezel patch width
		scaledviewwidth = (scaledviewwidth + widescreen_edge_aligner) & (int)~widescreen_edge_aligner;
		scaledviewwidth = MIN(scaledviewwidth, SCREENWIDTH);
	}
	else
	{
		scaledviewwidth = scaledviewwidth_nonwide;
	}
    }
    
    detailshift = setdetail;
    viewwidth = scaledviewwidth>>detailshift;
    viewwidth_nonwide = scaledviewwidth_nonwide>>detailshift;
	
    centery = viewheight/2;
    centerx = viewwidth/2;
    centerxfrac = centerx<<FRACBITS;
    centeryfrac = centery<<FRACBITS;
    centerxfrac_nonwide = (viewwidth_nonwide/2)<<FRACBITS;
    projection = FixedDiv(centerxfrac_nonwide, FovTangent()); // [Daniel DOOM]
    pixelaspect = SQUAREPIXELS ? FRACUNIT * 6 / 5 : FRACUNIT;
    projectiony = SQUAREPIXELS ? FixedMul(projection, pixelaspect) : projection;

    if (!detailshift)
    {
	colfunc = basecolfunc = R_DrawColumn;
	fuzzcolfunc = R_DrawFuzzColumn;
	transcolfunc = R_DrawTranslatedColumn;
	tlcolfunc = R_DrawTLColumn;
	spanfunc = goobers_mode ? R_DrawSpanSolid : R_DrawSpan;
    }
    else
    {
	colfunc = basecolfunc = R_DrawColumnLow;
	fuzzcolfunc = R_DrawFuzzColumnLow;
	transcolfunc = R_DrawTranslatedColumnLow;
	tlcolfunc = R_DrawTLColumnLow;
	spanfunc = goobers_mode ? R_DrawSpanSolidLow : R_DrawSpanLow;
    }

    R_InitBuffer (scaledviewwidth, viewheight);
	
    R_InitTextureMapping ();
    
    // psprite scales
    pspritescale = FRACUNIT*viewwidth_nonwide/ORIGWIDTH;
    pspriteiscale = FRACUNIT*ORIGWIDTH/viewwidth_nonwide;

    // [Daniel DOOM] the weapon fits a split view's height
    if (r_split_views > 1)
    {
	int cols, rows;

	SplitGrid(&cols, &rows);
	if (rows > cols)
	{
	    pspritescale /= rows;
	    pspriteiscale *= rows;
	}
    }
    
    // thing clipping
    for (i=0 ; i<viewwidth ; i++)
	screenheightarray[i] = viewheight;
    
    // planes
    // [Daniel DOOM] worked out when a pitch is first looked at (YSlopes):
    // all of them at once is too slow for split views that differ
    memset(yslopes_done, 0, sizeof(yslopes_done));
    yslope = YSlopes(LOOKDIRMIN);
	
    for (i=0 ; i<viewwidth ; i++)
    {
	cosadj = abs(finecosine[xtoviewangle[i]>>ANGLETOFINESHIFT]);
	distscale[i] = FixedDiv (FRACUNIT,cosadj);
    }
    
    // Calculate the light levels to use
    //  for each level / scale combination.
    for (i=0 ; i< LIGHTLEVELS ; i++)
    {

	startmap = ((LIGHTLEVELS-LIGHTBRIGHT-i)*2)*NUMCOLORMAPS/LIGHTLEVELS;
	for (j=0 ; j<MAXLIGHTSCALE ; j++)
	{
	    // [Daniel DOOM] light by distance, whatever the field of view
	    level = startmap - (int) ((int64_t) j*NONWIDEWIDTH*FovTangent()
	                              / FRACUNIT)/(viewwidth_nonwide<<detailshift)/DISTMAP;
	    
	    if (level < 0)
		level = 0;

	    if (level >= NUMCOLORMAPS)
		level = NUMCOLORMAPS-1;

	    // [Daniel DOOM] PSX walls: intensity = 32768 / distance, which
	    // is 12.8 per unit of the 320-wide scale index above
	    if (psxmode && NUMCOLORMAPS == 32)
	    {
		const int t = (int) ((int64_t) j*NONWIDEWIDTH*FovTangent()
		                     / FRACUNIT)/(viewwidth_nonwide<<detailshift);
		level = PSX_LightRow(i * 256 / LIGHTLEVELS + 128 / LIGHTLEVELS,
		                     t * 128 / 10);
	    }

	    scalelight[i][j] = colormaps + level*256;
	}
    }

    // [crispy] lookup table for horizontal screen coordinates
    for (i = 0, j = SCREENWIDTH - 1; i < SCREENWIDTH; i++, j--)
    {
	flipscreenwidth[i] = crispy->fliplevels ? j : i;
    }

    flipviewwidth = flipscreenwidth + (crispy->fliplevels ? (SCREENWIDTH - scaledviewwidth) : 0);

    // [crispy] forcefully initialize the status bar backing screen
    ST_refreshBackground(true);

    pspr_interp = false; // interpolate weapon bobbing
}

boolean goobers_mode = false;

void R_SetGoobers (boolean mode)
{
    if (goobers_mode != mode)
    {
        goobers_mode = mode;
        R_ExecuteSetViewSize();
    }
}


//
// R_Init
//



void R_Init (void)
{
    R_InitData ();
    printf (".");
    R_InitPointToAngle ();
    printf (".");
    R_InitTables ();
    // viewwidth / viewheight / detailLevel are set by the defaults
    printf (".");

    R_SetViewSize (screenblocks, detailLevel);
    R_InitPlanes ();
    printf (".");
    R_InitLightTables ();
    printf (".");
    R_InitSkyMap ();
    R_InitTranslationTables ();
    printf (".");
	
    framecount = 0;
}


//
// R_PointInSubsector
//
subsector_t*
R_PointInSubsector
( fixed_t	x,
  fixed_t	y )
{
    node_t*	node;
    int		side;
    int		nodenum;

    // single subsector is a special case
    if (!numnodes)				
	return subsectors;
		
    nodenum = numnodes-1;

    while (! (nodenum & NF_SUBSECTOR) )
    {
	node = &nodes[nodenum];
	side = R_PointOnSide (x, y, node);
	nodenum = node->children[side];
    }
	
    return &subsectors[nodenum & ~NF_SUBSECTOR];
}


// [crispy]
static inline boolean CheckLocalView(const player_t *player)
{
  return (
    // Don't use localview if the player is spying.
    player == &players[consoleplayer] &&
    // Don't use localview if the player is dead.
    player->playerstate != PST_DEAD &&
    // Don't use localview if the player just teleported.
    !player->mo->reactiontime &&
    // Don't use localview if a demo is playing.
    !demoplayback &&
    // Don't use localview during a netgame (single-player only).
    !netgame
  );
}


//
// R_SetupFrame
//
fixed_t worldfrac; // [Daniel DOOM]

void R_SetupFrame (player_t* player)
{
    int		i;
    int		tempCentery;
    int		pitch;

    worldfrac = PSX_WorldFrac(fractionaltic); // [Daniel DOOM] PlayStation speed
    double	finepitch = 0; // [Daniel DOOM] true pitch, in look units
    
    viewplayer = player;

    // [AM] Interpolate the player camera if the feature is enabled.
    if (crispy->uncapped &&
        // Don't interpolate on the first tic of a level,
        // otherwise oldviewz might be garbage.
        leveltime > 1 &&
        // Don't interpolate if the player did something
        // that would necessitate turning it off for a tic.
        player->mo->interp == true &&
        // Don't interpolate during a paused state
        leveltime > oldleveltime)
    {
        const boolean use_localview = CheckLocalView(player);

        // Interpolate player camera from their old position to their current one.
        viewx = LerpFixed(player->mo->oldx, player->mo->x);
        viewy = LerpFixed(player->mo->oldy, player->mo->y);
        viewz = LerpFixed(player->oldviewz, player->viewz);
        if (use_localview)
        {
            viewangle = (player->mo->angle + localview.angle -
                        localview.ticangle + LerpAngle(localview.oldticangle,
                                                       localview.ticangle)) + viewangleoffset;
        }
        else
        {
            viewangle = LerpAngle(player->mo->oldangle, player->mo->angle) + viewangleoffset;
        }

        pitch = LerpInt(player->oldlookdir, player->lookdir) / MLOOKUNIT
                + LerpFixed(player->oldrecoilpitch, player->recoilpitch);
        finepitch = LerpInt(player->oldlookdir, player->lookdir)
                    / (double) MLOOKUNIT
                  + LerpFixed(player->oldrecoilpitch, player->recoilpitch);
    }
    else
    {
        viewx = player->mo->x;
        viewy = player->mo->y;
        viewz = player->viewz;
        viewangle = player->mo->angle + viewangleoffset;

        // [crispy] pitch is actual lookdir and weapon pitch
        pitch = player->lookdir / MLOOKUNIT + player->recoilpitch;
        finepitch = player->lookdir / (double) MLOOKUNIT
                  + player->recoilpitch;
    }

    // [crispy] A11Y
    if (a11y_weapon_flash)
    {
    extralight = player->extralight;
    }
    else
        extralight = 0;
    // [crispy] A11Y
    extralight += a11y_extra_lighting;

    // [Daniel DOOM] hardware renderer: the camera turns by the pitch (in
    // degrees, up to about 89), and the 2D layer is not sheared
    r_gl_shear = 0.0;
    if (R_GL_Active() && gl_true_pitch)
    {
        r_gl_pitch = finepitch * TRUEPITCH_DEG * (M_PI / 180.0);
        if (r_gl_pitch > TRUEPITCH_MAX * TRUEPITCH_DEG * (M_PI / 180.0))
            r_gl_pitch = TRUEPITCH_MAX * TRUEPITCH_DEG * (M_PI / 180.0);
        if (r_gl_pitch < -TRUEPITCH_MAX * TRUEPITCH_DEG * (M_PI / 180.0))
            r_gl_pitch = -TRUEPITCH_MAX * TRUEPITCH_DEG * (M_PI / 180.0);
        pitch = 0;
    }
    else
    {
        r_gl_pitch = 0.0;
    }

    if (pitch > LOOKDIRMAX)
	pitch = LOOKDIRMAX;
    else
    if (pitch < -LOOKDIRMIN)
	pitch = -LOOKDIRMIN;

    // apply new yslope[] whenever "lookdir", "detailshift" or "screenblocks" change
    tempCentery = viewheight/2 + HIRES(pitch) * (screenblocks < 11 ? screenblocks : 11) / 10;
    if (centery != tempCentery)
    {
        centery = tempCentery;
        centeryfrac = centery << FRACBITS;
        yslope = YSlopes(LOOKDIRMIN + pitch);
    }
    // [Daniel DOOM] hardware renderer without true pitch: the same shear
    if (R_GL_Active() && !gl_true_pitch && viewheight > 0)
    {
        r_gl_shear = -(double) (centery - viewheight / 2) / (viewheight / 2.0);
    }
    
    viewsin = finesine[viewangle>>ANGLETOFINESHIFT];
    viewcos = finecosine[viewangle>>ANGLETOFINESHIFT];
	
    sscount = 0;
	
    if (player->fixedcolormap)
    {
	fixedcolormap =
	    colormaps
	    + player->fixedcolormap*(NUMCOLORMAPS / 32)*256; // [crispy] smooth diminishing lighting
	
	walllights = scalelightfixed;

	for (i=0 ; i<MAXLIGHTSCALE ; i++)
	    scalelightfixed[i] = fixedcolormap;
    }
    else
	fixedcolormap = 0;
		
    framecount++;
    validcount++;
}



//
// R_RenderView
//
extern void R_DrawPlayerSprites (void);

static void R_RenderPlayerView2 (player_t* player);

// [Daniel DOOM] -mtcheck draws every frame twice, on one thread and on
// all of them, and counts the pixels that differ.
void R_RenderPlayerView (player_t* player)
{
    static int mtcheck = -1;
    static pixel_t *single;
    static int frames, badframes;
    int y, bad = 0;

    if (mtcheck < 0)
    {
        mtcheck = M_ParmExists("-mtcheck");
    }
    if (!mtcheck || R_GL_Active() || (automapactive && !crispy->automapoverlay))
    {
        R_RenderPlayerView2(player);
        return;
    }

    single = I_Realloc(single, SCREENWIDTH * SCREENHEIGHT * sizeof(*single));
    r_mt_single = true;
    R_RenderPlayerView2(player);
    r_mt_single = false;
    memcpy(single, I_VideoBuffer, SCREENWIDTH * SCREENHEIGHT * sizeof(*single));
    for (y = viewwindowy; y < viewwindowy + viewheight; ++y)
    {
        memset(I_VideoBuffer + y * SCREENWIDTH + viewwindowx, 0xfb,
               scaledviewwidth * sizeof(*single));
    }
    R_RenderPlayerView2(player);

    for (y = 0; y < SCREENWIDTH * SCREENHEIGHT; ++y)
    {
        if (single[y] != I_VideoBuffer[y])
        {
            if (bad < 3)
            {
                printf("mtcheck:   at %d,%d: %d vs %d\n", y % SCREENWIDTH,
                       y / SCREENWIDTH, single[y], I_VideoBuffer[y]);
            }
            bad++;
        }
    }
    frames++;
    if (bad)
    {
        badframes++;
        printf("mtcheck: frame %d (tic %d): %d pixels differ\n", frames, gametic, bad);
    }
    if (frames % 500 == 0)
    {
        printf("mtcheck: %d frames, %d differ\n", frames, badframes);
    }
}

static void R_RenderPlayerView2 (player_t* player)
{	
    extern void V_DrawFilledBox (int x, int y, int w, int h, int c);

    R_SetupFrame (player);

    // Clear buffers.
    R_ClearClipSegs ();
    R_ClearDrawSegs ();
    R_ClearPlanes ();
    R_ClearSprites ();
    if (automapactive && !crispy->automapoverlay)
    {
        R_RenderBSPNode (numnodes-1);
        return;
    }

    // [Daniel DOOM] hardware renderer: the GPU draws the 3D view at the
    // window's resolution.  Its own BSP walk marks the lines seen for the
    // automap.
    if (R_GL_Active())
    {
        int y;

        R_GL_RenderView (player);

        // Let the 3D view show through the 2D layer, then draw the weapon
        // on it like the software renderer does.
        for (y = viewwindowy; y < viewwindowy + viewheight; ++y)
        {
            memset(I_VideoBuffer + y * SCREENWIDTH + viewwindowx,
                   I_GL_HOLE, scaledviewwidth);
        }
        R_DrawPlayerSprites ();
        I_GL_UseHoles ();
        NetUpdate ();
        return;
    }
    
    // [crispy] flashing HOM indicator
    if (crispy->flashinghom)
    {
        V_DrawFilledBox(viewwindowx, viewwindowy,
            scaledviewwidth, viewheight,
#ifndef CRISPY_TRUECOLOR
            176 + (gametic % 16));
#else
            pal_color[176 + (gametic % 16)]);
#endif
    }

    // check for new console commands.
    NetUpdate ();

    // [crispy] smooth texture scrolling
    R_InterpolateTextureOffsets();

    // [Daniel DOOM] with more than one render thread, the draws below are
    // recorded, then drawn in parallel by R_MT_EndFrame
    R_MT_BeginFrame();

    // The head node is the last node output.
    R_RenderBSPNode (numnodes-1);
    
    // Check for new console commands.
    NetUpdate ();
    
    R_DrawPlanes ();
    
    // Check for new console commands.
    NetUpdate ();
    
    // [crispy] draw fuzz effect independent of rendering frame rate
    R_SetFuzzPosDraw();
    R_DrawMasked ();

    R_MT_EndFrame();

    // Check for new console commands.
    NetUpdate ();				
}
