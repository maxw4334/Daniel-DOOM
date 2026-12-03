//-----------------------------------------------------------------------------
//
// Daniel DOOM: the 0.4 alpha's 3D view, drawn by the 0.5 alpha's renderer.
//
// 0.4 itself runs unchanged (recompiled from its DOS executable); its
// renderer is almost the same code as 0.5's.  This file keeps a copy of
// 0.4's map in 0.5's structures, updated from 0.4's memory every tic, and
// draws it at the display's resolution, widescreen and between tics, with
// the 0.5 port's modern renderer (r_modern.c) and presenter (sdl_gl.c).
// It only draws: nothing here is read back by the game.
//
// The interface (r_bridge04.h) uses plain C types, so the side that reads
// 0.4's memory doesn't need 0.5's headers.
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
#include "r_local.h"
#include "r_data.h"
#include "r_modern.h"
#include "v_video.h"
#include "r_bridge04.h"
#include <SDL.h>
#include <stdarg.h>

extern int centery_num, centery_den, maploaded;
extern byte* mbuf;
extern int mbufw, mbufh;
extern modernrect_t modernview;
extern int numflats, flatstartlump;

// --- what the renderer needs from the rest of 0.5 ---------------------------

int my_argc;
char** my_argv;
memzone_t* playzone;
byte screenbuffer[SCREENWIDTH * SCREENHEIGHT];
byte* colormaps;
unsigned short* wordcolormaps;
int windowx, windowy, windoworg, screenblocks = 10, buffercrtc;
detail_t currentdetail;
int playscreenupdateneeded, lastscan, ticcount;
int viewplayer, viewplayerangle;
player_t playerobjs[MAXPLAYERS];
static shared_t sdstore;
shared_t* sd = &sdstore;

int D_CheckParm(char* check)
{
	int i;
	for (i = 1; i < my_argc; i++)
		if (my_argv[i][0] == '-' && !strcasecmp(check, my_argv[i] + 1))
			return i;
	return 0;
}

void IO_Error(char* error, ...)
{
	va_list ap;
	char msg[512];
	va_start(ap, error);
	vsnprintf(msg, sizeof(msg), error, ap);
	va_end(ap);
	fprintf(stderr, "0.4 view: %s\n", msg);
	nb_error(msg);
}

void R_InitVideoDevice(void)
{
	int lump = W_GetNumForName("COLORMAP");
	colormaps = (byte*)malloc(lumpinfo[lump].size + 256);
	memcpy(colormaps, (void*)lumpinfo[lump].position, lumpinfo[lump].size);
	wordcolormaps = NULL;
	R_ModernInit();
}

int R_ClearBuffer(void) { return 0; }
void P_SpawnSpecialSectors(void) {}
void P_InitThing(mapthing_t* mt) { (void)mt; }
void P_FixAlphaMap(const char* name) { (void)name; }
void IO_UpdateScreen(void) {}
void IO_NewFrame(void) {}
void IO_DoEvents(void) {}
int D_Synchronize() { return 0; }
double IO_TicPosition(void) { return 0; }

// --- startup ----------------------------------------------------------------

static char* wadnames[2];
static int started;

// 0.4's TEXTURES entries are 0.5's without the name: masked, width, height,
// column directory, patch count, patches.  Give each the name 0.5 expects.
static void ConvertTextures04(void)
{
	int lump = W_GetNumForName("TEXTURES");
	int* old = (int*)lumpinfo[lump].position;
	int n = old[0], i, size = 4 + n * 4;
	byte* out;
	int* dir;

	for (i = 0; i < n; i++)
	{
		byte* t = (byte*)old + old[i + 1];
		size += 8 + 14 + *(short*)(t + 12) * (int)sizeof(mappatch_t);
	}
	out = calloc(1, size);
	dir = (int*)out;
	dir[0] = n;
	size = 4 + n * 4;
	for (i = 0; i < n; i++)
	{
		byte* t = (byte*)old + old[i + 1];
		int len = 14 + *(short*)(t + 12) * (int)sizeof(mappatch_t);
		dir[i + 1] = size;
		snprintf((char*)out + size, 8, "T04_%d", i);
		memcpy(out + size + 8, t, len);
		size += 8 + len;
	}
	lumpinfo[lump].position = (void*)out;
	lumpinfo[lump].size = size;
}

int nb_startup(const char* wadpath, char** spritenames)
{
	wadnames[0] = (char*)wadpath;
	wadnames[1] = NULL;
	W_InitMultipleFiles(wadnames);
	ConvertTextures04();
	playzone = Z_AllocateZone(16 * 1024 * 1024);
	R_Startup();
	R_InitSprites(spritenames);
	// 0.4's view: the top 320x168 of the screen, with the horizon on row 80
	windowx = windowy = 0;
	naturalwidth = SCREENWIDTH;
	naturalheight = SCREENHEIGHT - SBARHEIGHT;
	centery_num = 80;
	centery_den = SCREENHEIGHT - SBARHEIGHT;
	started = 1;
	if (modern_outw > 0)
		R_ModernLayout();
	return modernvideo;
}

int nb_key(void)
{
	return modernkey;
}

void nb_layout(int outw, int outh)
{
	if (!started)
		return;
	modern_outw = outw;
	modern_outh = outh;
	R_ModernLayout();
}

// --- the map ----------------------------------------------------------------

typedef struct
{
	fixed_t pfloor, pceil, floor, ceil;     // at the tic before, and now
} secstate_t;

static secstate_t* secstate;
static int nsecstate;

typedef struct nbthing_s
{
	thing_t t;
	unsigned key;
	int seen;
	fixed_t px, py, pz, x, y, z;
	int pangle, angle;
	struct nbthing_s* hnext;
} nbthing_t;

#define THINGHASH 1024
static nbthing_t* thinghash[THINGHASH];
static nbthing_t** thingpool;
static int numthings, maxthings, tic;

static void FreeThings(void)
{
	int i;
	for (i = 0; i < numthings; i++)
		free(thingpool[i]);
	numthings = 0;
	memset(thinghash, 0, sizeof(thinghash));
}

int nb_loadmap(const char* name)
{
	int i;

	if (!started)
		return 0;
	FreeThings();
	Z_ClearZone(playzone);
	maploaded = 0;
	R_LoadMap((char*)name);
	// The zone isn't cleared, and only drawing moves validcheck on here: lines
	// and sectors left from the last map can look done already (0.4's E1M8).
	for (i = 0; i < numlines; i++)
	{
		lines[i].validcheck = -1;
		lines[i].procline = -1;
	}
	for (i = 0; i < numsectors; i++)
		sectors[i].validcheck = -1;
	free(secstate);
	nsecstate = numsectors;
	secstate = calloc(numsectors + 1, sizeof(secstate_t));
	tic = 0;
	return numsectors;
}

int nb_numsectors(void) { return numsectors; }
int nb_numsides(void) { return numsides; }
int nb_numlines(void) { return numlines; }

void nb_side_textures(int i, int* top, int* mid, int* bottom)
{
	*top = sides[i].toptexture;
	*mid = sides[i].midtexture;
	*bottom = sides[i].bottomtexture;
}

void nb_sector_textures(int i, int* floorpic, int* ceilpic)
{
	*floorpic = sectors[i].floortexture;
	*ceilpic = sectors[i].ceilingtexture;
}

// Every tic, after the game has run it.
void nb_tic_begin(void)
{
	int i;
	tic++;
	for (i = 0; i < numsectors; i++)
		sectors[i].things = NULL;
}

void nb_set_sector(int i, int floor, int ceil, int floorpic, int ceilpic, int light)
{
	secstate_t* s;
	if (i < 0 || i >= numsectors)
		return;
	s = &secstate[i];
	s->pfloor = tic > 1 ? s->floor : floor;
	s->pceil = tic > 1 ? s->ceil : ceil;
	s->floor = floor;
	s->ceil = ceil;
	sectors[i].floorheight = floor;
	sectors[i].ceilingheight = ceil;
	sectors[i].floortexture = (short)floorpic;
	sectors[i].ceilingtexture = (short)ceilpic;
	sectors[i].lightlevel = (short)light;
}

void nb_set_side(int i, int top, int mid, int bottom)
{
	if (i < 0 || i >= numsides)
		return;
	sides[i].toptexture = (short)top;
	sides[i].midtexture = (short)mid;
	sides[i].bottomtexture = (short)bottom;
}

void nb_set_extralight(int light)
{
	extralight = light;
}

// A thing in sector s; key is anything that names it from tic to tic.
// Things are added in the order 0.4 keeps them in the sector.
void nb_add_thing(unsigned key, int s, int x, int y, int z, int angle, int sprite, int frame)
{
	nbthing_t* n;
	thing_t* t;
	thing_t* last;
	unsigned h = (key >> 2) % THINGHASH;

	if (s < 0 || s >= numsectors || sprite < 0 || sprite >= numsprites)
		return;
	for (n = thinghash[h]; n; n = n->hnext)
		if (n->key == key)
			break;
	if (n == NULL)
	{
		if (numthings == maxthings)
		{
			maxthings = maxthings ? maxthings * 2 : 512;
			thingpool = realloc(thingpool, maxthings * sizeof(*thingpool));
		}
		n = calloc(1, sizeof(*n));
		thingpool[numthings++] = n;
		n->key = key;
		n->hnext = thinghash[h];
		thinghash[h] = n;
		n->x = x; n->y = y; n->z = z; n->angle = angle;
	}
	// where it was at the last tic; a jump (teleport, respawn) isn't smoothed
	if (n->seen == tic - 1 && abs(x - n->x) < 64 * FRACUNIT && abs(y - n->y) < 64 * FRACUNIT && abs(z - n->z) < 64 * FRACUNIT)
	{
		n->px = n->x; n->py = n->y; n->pz = n->z; n->pangle = n->angle;
	}
	else
	{
		n->px = x; n->py = y; n->pz = z; n->pangle = angle;
	}
	n->x = x; n->y = y; n->z = z; n->angle = angle;
	n->seen = tic;

	t = &n->t;
	memset(t, 0, sizeof(*t));
	t->sector = s;
	t->x = x; t->y = y; t->z = z; t->angle = angle;
	t->sprite = sprite;
	t->frame = frame;
	// append, keeping 0.4's order
	for (last = sectors[s].things; last && last->next; last = last->next)
		;
	t->prev = last;
	if (last)
		last->next = t;
	else
		sectors[s].things = t;
}

// --- drawing ----------------------------------------------------------------

static fixed_t Lerp(fixed_t a, fixed_t b, fixed_t frac)
{
	return a + (fixed_t)(((long long)(b - a) * frac) >> FRACBITS);
}

static int LerpAngle(int a, int b, fixed_t frac)
{
	int d = ((b - a + NUMANGLES / 2) & ANGLEMASK) - NUMANGLES / 2;
	return (a + (int)(((long long)d * frac) >> FRACBITS)) & ANGLEMASK;
}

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
	int i, s;

	if (PointInSector(cur, x, y))
		return cur;
	if (prev >= 0 && prev < numsectors && PointInSector(prev, x, y))
		return prev;
	for (i = 0; i < sectors[cur].linecount; i++)
	{
		line_t* l = &lines[sectors[cur].lines[i]];
		if (!(l->flags & ML_TWOSIDED))
			continue;
		s = sides[l->side[0]].sector == cur ? sides[l->side[1]].sector : sides[l->side[0]].sector;
		if (PointInSector(s, x, y))
			return s;
	}
	return cur;
}

// Draws the view at frac (0: the tic before, FRACUNIT: the last tic) between
// two views; returns the view's buffer.
const unsigned char* nb_render(int frac, const nb_view_t* from, const nb_view_t* to, int* w, int* h)
{
	int i, sector;
	fixed_t x, y, z;
	int angle;
	thing_t* t;

	if (!started || !maploaded || numsectors != nsecstate || to->sector < 0 || to->sector >= numsectors)
		return NULL;
	if (frac < 0)
		frac = 0;
	if (frac > FRACUNIT)
		frac = FRACUNIT;

	for (i = 0; i < numsectors; i++)
	{
		sectors[i].floorheight = Lerp(secstate[i].pfloor, secstate[i].floor, frac);
		sectors[i].ceilingheight = Lerp(secstate[i].pceil, secstate[i].ceil, frac);
		for (t = sectors[i].things; t; t = t->next)
		{
			nbthing_t* n = (nbthing_t*)t;
			t->x = Lerp(n->px, n->x, frac);
			t->y = Lerp(n->py, n->y, frac);
			t->z = Lerp(n->pz, n->z, frac);
			t->angle = LerpAngle(n->pangle, n->angle, frac);
		}
	}

	if (from && abs(to->x - from->x) < 64 * FRACUNIT && abs(to->y - from->y) < 64 * FRACUNIT)
	{
		x = Lerp(from->x, to->x, frac);
		y = Lerp(from->y, to->y, frac);
		z = Lerp(from->z, to->z, frac);
		angle = LerpAngle(from->angle, to->angle, frac);
		sector = FindViewSector(to->sector, from->sector, x, y);
	}
	else
	{
		x = to->x; y = to->y; z = to->z; angle = to->angle & ANGLEMASK;
		sector = to->sector;
	}

	R_RenderView(sector, x, y, z, angle);
	IO_GL_UploadView(mbuf, mbufw, mbufh);
	*w = mbufw;
	*h = mbufh;
	return mbuf;
}

void nb_view_rect(int* vx, int* vy, int* vw, int* vh)
{
	*vx = modernview.x;
	*vy = modernview.y;
	*vw = modernview.w;
	*vh = modernview.h;
}

// --- the window and the presenter (sdl_gl.c) --------------------------------

#include "sdl_gl.h"

SDL_Window* window;
extern uint8_t* videoMemory;
extern int startAddress;
extern modernpage_t modernpage[2];
extern float modern_gamma;

void nb_args(int argc, char** argv)
{
	my_argc = argc;
	my_argv = argv;
}

void* nb_create_window(const char* title, int w, int h, unsigned flags)
{
	SDL_Rect r = { 0, 0, 320, 200 };

	IO_InitGLContextAttribs();
	window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, flags | SDL_WINDOW_OPENGL);
	if (window == NULL)
		return NULL;
	IO_StartupGL(window);
	IO_GL_SetVideoMode(320, 200, &r);
	memset(videoMemory, 0, 320 * 200);
	startAddress = 0;
	return window;
}

void nb_resize(void)
{
	int w, h;
	SDL_GL_GetDrawableSize(window, &w, &h);
	if (w == modern_outw && h == modern_outh)
		return;
	sglViewport(0, 0, w, h);
	modern_outw = w;
	modern_outh = h;
	if (started)
		R_ModernLayout();
}

// idx: the 320x200 screen as palette indices; pal: 768 bytes, 8 bits each
void nb_present(const unsigned char* idx, const unsigned char* pal, int has3d)
{
	memcpy(videoMemory, idx, 320 * 200);
	startAddress = 0;
	IO_GL_SetPalette((uint8_t*)pal);
	modernpage[0].has3d = has3d && started && modernvideo;
	modernpage[0].view = modernview;
	IO_GL_DrawFramebuffer();
	SDL_GL_SwapWindow(window);
}

void nb_set_gamma(float g)
{
	modern_gamma = g;
}

// An animated flat: flat (the map's number for it) shows lump flatstartlump + pic.
void nb_set_flat(int flat, int pic)
{
	if (!started || flat < 0 || flat >= numflats || pic < 0 || flatstartlump + pic >= numlumps)
		return;
	flatlookup[flat] = lumpinfo[flatstartlump + pic].position;
}
