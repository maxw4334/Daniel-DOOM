//-----------------------------------------------------------------------------
//
// Daniel DOOM: the 0.5 alpha's 3D view at the display's own resolution.
//
// The 1993 code draws the view into a 320x200 planar buffer.  Here it draws
// into a linear buffer as big as the view is on screen, widened to the
// display's shape when the view spans the screen.  The rest of the screen
// (status bar, menus, messages, automap) is still drawn at 320x200 by the
// original code; the view's part of that screen is filled with one colour
// (modernkey), and the presenter shows the 3D view wherever that colour is.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
//-----------------------------------------------------------------------------

#include "doomdef.h"
#include "w_wad.h"
#include "i_local.h"
#include "p_local.h"
#include "r_data.h"
#include "r_modern.h"
#include <SDL.h>

int modernvideo = 1;
int modern_outw, modern_outh;
float modern_renderscale = 1.0f;
byte modernkey;

byte* mbuf;
int mbufw, mbufh;
static size_t mbufcap;

modernrect_t modernview;            // where the last layout puts the view
static int updates, lastrender = -10;
static Uint64 rendstart, rendtotal;
modernpage_t modernpage[2];

static void R_PickKey(void)
{
	// The colour the 320x200 graphics use least: overlays drawn in it would
	// show the 3D view through them, so it should be one nobody draws with.
	static unsigned count[256];
	int i, best = 1;
	size_t j;

	for (i = 0; i < numlumps; i++)
	{
		const byte* p = lumpinfo[i].position;
		if (p == NULL || lumpinfo[i].size <= 0)
			continue;
		for (j = 0; j < (size_t)lumpinfo[i].size; j++)
			count[p[j]]++;
	}
	for (i = 1; i < 256; i++)
		if (count[i] < count[best])
			best = i;
	modernkey = (byte)best;
}

static void R_MapRowModern(void)
{
	byte* dest;
	byte* colormap;
	int x, spot;

	if (mr_x1 < 0 || mr_x2 > viewwidth || mr_x2 <= mr_x1 || mr_y < 0 || mr_y >= viewheight || mr_picture == NULL)
		return;

	colormap = &colormaps[mr_colormap * 256];
	dest = mbuf + mr_y * mbufw + mr_x1;
	for (x = mr_x1; x < mr_x2; x++)
	{
		spot = ((mr_yfrac >> 0x14) & 0xfc0U) + ((mr_xfrac >> 0x1a) & 0x3fU);
		*dest++ = colormap[mr_picture[spot]];
		mr_xfrac += mr_xstep;
		mr_yfrac += mr_ystep;
	}
}

static void R_RawScaleModern(void)
{
	byte* dest;
	byte* colormap;
	int count;
	unsigned int frac, step;

	if (sp_y1 < 0 || sp_y2 >= viewheight || sp_y2 < sp_y1 || sp_x < 0 || sp_x >= viewwidth || sp_source == NULL)
		return;

	// As R_RawScaleHigh: the texture repeats every 128 pixels.
	colormap = &colormaps[sp_colormap * 256];
	dest = mbuf + sp_y1 * mbufw + sp_x;
	count = sp_y2 - sp_y1 + 1;
	frac = sp_frac << 9;
	step = sp_fracstep << 9;
	while (count--)
	{
		*dest = colormap[sp_source[frac >> 25]];
		dest += mbufw;
		frac += step;
	}
}

void R_ModernInit(void)
{
	if (D_CheckParm("classic"))
		modernvideo = 0;
	if (D_CheckParm("renderscale"))
	{
		int p = D_CheckParm("renderscale");
		if (p + 1 < my_argc)
			modern_renderscale = (float)atof(my_argv[p + 1]);
		if (modern_renderscale < 0.1f)
			modern_renderscale = 0.1f;
		if (modern_renderscale > 1.0f)
			modern_renderscale = 1.0f;
	}
	if (modernvideo)
		R_PickKey();
}

// Called by R_SetViewSize once the original has set up its own window.
void R_ModernLayout(void)
{
	int W = modern_outw, H = modern_outh;
	int pw, ph, px, py, vx0, vx1, vy0, vy1, mw, mh;
	double sx, sy, projx, projy;
	size_t need;

	if (!modernvideo || W <= 0 || H <= 0)
		return;

	// The 320x200 screen as big as fits at 4:3, centred.
	ph = H;
	pw = H * 4 / 3;
	if (pw > W)
	{
		pw = W;
		ph = W * 3 / 4;
	}
	px = (W - pw) / 2;
	py = (H - ph) / 2;
	sx = pw / 320.0;
	sy = ph / 200.0;

	vy0 = py + (int)(windowy * sy + 0.5);
	vy1 = py + (int)((windowy + naturalheight) * sy + 0.5);
	if (screenblocks >= 10)
	{
		// The view spans the screen: let it span the display too.
		vx0 = 0;
		vx1 = W;
	}
	else
	{
		vx0 = px + (int)(windowx * sx + 0.5);
		vx1 = px + (int)((windowx + naturalwidth) * sx + 0.5);
	}

	mw = (int)((vx1 - vx0) * modern_renderscale) & ~3;
	mh = (int)((vy1 - vy0) * modern_renderscale);
	if (mw > MAXWIDTH)
		mw = MAXWIDTH;
	if (mh > MAXHEIGHT)
		mh = MAXHEIGHT;
	if (mw < 16)
		mw = 16;
	if (mh < 16)
		mh = 16;

	need = (size_t)mw * mh;
	if (need > mbufcap)
	{
		free(mbuf);
		mbuf = malloc(need);
		if (mbuf == NULL)
			IO_Error("R_ModernLayout: no memory for a %ix%i view", mw, mh);
		mbufcap = need;
	}
	memset(mbuf, 0, need);
	mbufw = mw;
	mbufh = mh;

	modernview.x = vx0;
	modernview.y = vy0;
	modernview.w = vx1 - vx0;
	modernview.h = vy1 - vy0;
	modernview.pagex = px;
	modernview.pagey = py;
	modernview.pagew = pw;
	modernview.pageh = ph;
	modernview.wx = windowx;
	modernview.wy = windowy;
	modernview.ww = naturalwidth;
	modernview.wh = naturalheight;

	// The middle 4:3 of the view sees what the original's 90 degrees did,
	// with the original's tall pixels.
	projx = naturalwidth / 2.0 * sx * ((double)mw / (vx1 - vx0));
	projy = naturalwidth / 2.0 * sy * ((double)mh / (vy1 - vy0));
	R_ChangeWindowEx(mw, mh, (fixed_t)(projx * FRACUNIT), (fixed_t)(projy * FRACUNIT));
	R_MapRow = R_MapRowModern;
	R_RawScale = R_RawScaleModern;
}

// R_RenderView, before drawing: the 320x200 view area gets the key colour.
void R_ModernBeginFrame(void)
{
	int p, y;

	if (!modernvideo)
		return;
	for (p = 0; p < 4; p++)
		for (y = 0; y < naturalheight; y++)
			memset(screenbuffer + p * SCREENSIZE + (windowy + y) * SCREENBWIDE + windowx / 4, modernkey, naturalwidth / 4);
	lastrender = updates;
	rendstart = SDL_GetPerformanceCounter();
}

// IO_BlitPlayScreen: the 320x200 view area (key colour and whatever was
// drawn over it) goes to the page like the original's view did.
void R_ModernBlitPlayScreen(void)
{
	int p, y, c, len;
	byte* source;
	int dest;

	len = naturalwidth / 4;
	for (p = 0; p < 4; p++)
	{
		IO_SetMapMask(1 << p);
		source = screenbuffer + p * SCREENSIZE + windoworg;
		dest = windoworg + buffercrtc;
		for (y = 0; y < naturalheight; y++)
		{
			for (c = 0; c < len >> 2; c++)
				IO_WriteMungeDWord(((unsigned int*)source)[c], dest + (c << 2));
			source += SCREENBWIDE;
			dest += SCREENBWIDE;
		}
	}
}

// IO_UpdateScreen, before the page flip.
void R_ModernPageDone(void)
{
	int page = buffercrtc ? 1 : 0;
	static int fpslog = -1, frames;
	static Uint32 since;

	if (fpslog < 0)
	{
		fpslog = D_CheckParm("fpslog") != 0;
		since = SDL_GetTicks();
	}
	if (fpslog)
	{
		if (lastrender == updates)
			rendtotal += SDL_GetPerformanceCounter() - rendstart;
		frames++;
		if (SDL_GetTicks() - since >= 1000)
		{
			printf("%d frames/s (view %dx%d), drawing %.2f ms a frame\n", frames, mbufw, mbufh,
				frames ? rendtotal * 1000.0 / SDL_GetPerformanceFrequency() / frames : 0.0);
			rendtotal = 0;
			fflush(stdout);
			frames = 0;
			since = SDL_GetTicks();
		}
	}
	if (!modernvideo)
		return;
	updates++;
	modernpage[page].has3d = lastrender >= updates - 1;
	modernpage[page].view = modernview;
	if (lastrender == updates - 1)
		IO_GL_UploadView(mbuf, mbufw, mbufh);
}

modernpage_t* R_ModernShownPage(int startaddress)
{
	return &modernpage[startaddress ? 1 : 0];
}
