//
// Copyright(C) 2026 Daniel DOOM contributors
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
//    [Daniel DOOM] Multithreaded software rendering.
//
//    The BSP walk, clipping and sprite sorting stay on the main thread,
//    exactly as before. What changes is the drawing: every column and
//    span the renderer asks for is written down, sorted into vertical
//    strips of the view by the columns it touches, and once the frame is
//    walked the strips are drawn at the same time, one thread to a strip.
//    Every pixel gets the same draws in the same order as before, so the
//    picture is the same; no game state is touched, so demos stay in sync.
//

#include <stdlib.h>
#include <string.h>


#include "doomtype.h"
#include "crispy.h"
#include "i_system.h"
#include "i_threads.h"
#include "m_argv.h"
#include "m_misc.h"
#include "r_local.h"
#include "r_mt.h"

#define MAX_RENDER_THREADS 16 // as in i_threads.c
#define STRIPS_PER_THREAD  3   // smaller strips even out the work
#define FUZZTABLE          50  // as in r_draw.c

typedef struct
{
    drawargsfunc_t fn;
    drawargs_t a;
} drawcmd_t;

typedef struct
{
    drawcmd_t *cmds;
    int num, max;
    int x1, x2; // columns of the view this strip draws, inclusive
} strip_t;

int r_threads_active = 1; // threads drawing this frame (1: none extra)
boolean r_mt_single;       // draw this frame on the main thread alone

static int num_threads = 1; // drawing threads, counting the main one
static int num_strips;
static strip_t strips[MAX_RENDER_THREADS * STRIPS_PER_THREAD];
static byte strip_of_x[MAXWIDTH];
static int strips_width = -1;


// The real drawers, while the recording ones stand in for them.
static void (*real_base) (void);
static void (*real_fuzz) (void);
static void (*real_trans) (void);
static void (*real_tl) (void);
static void (*real_span) (void);
static boolean recording;

extern int fuzzpos; // r_draw.c

static inline drawcmd_t *NewCmd(strip_t *s)
{
    if (s->num == s->max)
    {
        s->max = s->max ? s->max * 2 : 1024;
        s->cmds = I_Realloc(s->cmds, s->max * sizeof(*s->cmds));
    }
    return &s->cmds[s->num++];
}

static drawargsfunc_t args_base, args_fuzz, args_trans, args_tl, args_span;

static void RecordColumn(drawargsfunc_t fn)
{
    drawcmd_t *c;

    if ((unsigned) dc_x >= (unsigned) strips_width)
    {
        return; // never happens: the renderer clips to the view
    }

    c = NewCmd(&strips[strip_of_x[dc_x]]);
    c->fn = fn;
    R_GetColumnArgs(&c->a);
}

static void RecBase(void)  { RecordColumn(args_base); }
static void RecTrans(void) { RecordColumn(args_trans); }
static void RecTL(void)    { RecordColumn(args_tl); }

// The fuzz drawer moves fuzzpos along one step a line; do the same here,
// so the next fuzz column starts where it would have.

static void RecFuzz(void)
{
    int yl = dc_yl ? dc_yl : 1;
    int yh = dc_yh == viewheight - 1 ? viewheight - 2 : dc_yh;

    RecordColumn(args_fuzz);

    if (yh >= yl)
    {
        fuzzpos = (fuzzpos + (yh - yl + 1)) % FUZZTABLE;
    }
}

// A span may cross strips: give each its own piece, starting the texture
// where the whole span would have been at that column.

static void RecSpan(void)
{
    int x1 = ds_x1, x2 = ds_x2;
    int s, last;

    if (x1 < 0 || x2 >= strips_width || x2 < x1)
    {
        real_span();
        return;
    }

    last = strip_of_x[x2];

    for (s = strip_of_x[x1]; s <= last; s++)
    {
        drawcmd_t *c = NewCmd(&strips[s]);
        const int a = MAX(x1, strips[s].x1);
        const unsigned n = a - x1;

        c->fn = args_span;
        R_GetSpanArgs(&c->a);
        c->a.s.xfrac = (fixed_t) ((unsigned) ds_xfrac + n * (unsigned) ds_xstep);
        c->a.s.yfrac = (fixed_t) ((unsigned) ds_yfrac + n * (unsigned) ds_ystep);
        c->a.s.x1 = a;
        c->a.s.x2 = MIN(x2, strips[s].x2);
    }
}

static void DrawStrip(strip_t *s)
{
    drawcmd_t *c = s->cmds, *const end = s->cmds + s->num;

    for (; c < end; c++)
    {
        c->fn(&c->a);
    }

    s->num = 0;
}

static void DrawStripItem(int i, void *unused)
{
    DrawStrip(&strips[i]);
}

static void SetupThreads(void)
{
    const int n = I_SetThreads(crispy->renderthreads);

    if (n != num_threads)
    {
        num_threads = n;
        strips_width = -1;
    }
}

// Cut the view into strips of even width, so low detail's column pairs
// never straddle two.

static void SetupStrips(void)
{
    int s, x;

    num_strips = num_threads * STRIPS_PER_THREAD;
    if (num_strips > viewwidth / 2)
    {
        num_strips = MAX(1, viewwidth / 2);
    }

    for (s = 0; s < num_strips; s++)
    {
        strips[s].x1 = (viewwidth * s / num_strips) & ~1;
        strips[s].x2 = ((viewwidth * (s + 1) / num_strips) & ~1) - 1;
        strips[s].num = 0;
    }
    strips[num_strips - 1].x2 = viewwidth - 1;

    for (s = 0; s < num_strips; s++)
    {
        for (x = strips[s].x1; x <= strips[s].x2; x++)
        {
            strip_of_x[x] = s;
        }
    }

    strips_width = viewwidth;
}

boolean R_MT_BeginFrame(void)
{
    SetupThreads();

    r_threads_active = r_mt_single ? 1 : num_threads;
    if (r_threads_active < 2)
    {
        return false;
    }

    if (strips_width != viewwidth)
    {
        SetupStrips();
    }

    real_base = basecolfunc;
    real_fuzz = fuzzcolfunc;
    real_trans = transcolfunc;
    real_tl = tlcolfunc;
    real_span = spanfunc;

    args_base = R_DrawFuncArgs(real_base);
    args_fuzz = R_DrawFuncArgs(real_fuzz);
    args_trans = R_DrawFuncArgs(real_trans);
    args_tl = R_DrawFuncArgs(real_tl);
    args_span = R_DrawFuncArgs(real_span);
    if (!args_base || !args_fuzz || !args_trans || !args_tl || !args_span)
    {
        r_threads_active = 1; // a drawer this file does not know
        return false;
    }

    colfunc = basecolfunc = RecBase;
    fuzzcolfunc = RecFuzz;
    transcolfunc = RecTrans;
    tlcolfunc = RecTL;
    spanfunc = RecSpan;
    recording = true;

    return true;
}

void R_MT_EndFrame(void)
{
    if (!recording)
    {
        return;
    }
    recording = false;

    colfunc = basecolfunc = real_base;
    fuzzcolfunc = real_fuzz;
    transcolfunc = real_trans;
    tlcolfunc = real_tl;
    spanfunc = real_span;

    I_ParallelFor(num_strips, DrawStripItem, NULL);
}
