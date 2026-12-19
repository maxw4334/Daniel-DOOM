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
//    [Daniel DOOM] Multithreaded software rendering, as in Doom
//    (src/doom/r_mt.c): the BSP walk, clipping and sprite sorting stay on
//    the main thread; every column and span the renderer asks for is
//    written down, sorted into vertical strips of the view, and the
//    strips are drawn at the same time, one thread to a strip.  Each
//    pixel gets the same draws in the same order, so the picture is the
//    same.  The sky, drawn by the plane code itself, never overlaps the
//    walls and is drawn before the sprites, so it may be drawn at once.
//

#include <stdlib.h>
#include <string.h>

#include "crispy.h"
#include "i_system.h"
#include "i_threads.h"
#include "m_misc.h"
#include "h2def.h"
#include "r_local.h"

#define MAX_RENDER_THREADS 16 // as in i_threads.c
#define STRIPS_PER_THREAD  3   // smaller strips even out the work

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

static int num_threads = 1;
static int num_strips;
static strip_t strips[MAX_RENDER_THREADS * STRIPS_PER_THREAD];
static byte strip_of_x[MAXWIDTH];
static int strips_width = -1;
static boolean recording;
boolean r_mt_single; // draw this frame on the main thread alone (-mtcheck)

// the column drawers, their argument versions, and a recorder for each
static void (*const col_real[]) (void) = { R_DrawColumn, R_DrawColumnLow, R_DrawTLColumn, R_DrawAltTLColumn, R_DrawTranslatedColumn, R_DrawTranslatedTLColumn };
#define NUM_COLS ((int) arrlen(col_real))
static drawargsfunc_t col_args[NUM_COLS];

static void (*real_base) (void);
static void (*real_col) (void);
static void (*real_tl) (void);
static void (*real_span) (void);
static drawargsfunc_t args_span;

static inline drawcmd_t *NewCmd(strip_t *s)
{
    if (s->num == s->max)
    {
        s->max = s->max ? s->max * 2 : 1024;
        s->cmds = I_Realloc(s->cmds, s->max * sizeof(*s->cmds));
    }
    return &s->cmds[s->num++];
}

static void Record(int k)
{
    drawcmd_t *c;

    if ((unsigned) dc_x >= (unsigned) strips_width)
    {
        col_real[k]();  // never happens: the renderer clips to the view
        return;
    }
    c = NewCmd(&strips[strip_of_x[dc_x]]);
    c->fn = col_args[k];
    R_GetColumnArgs(&c->a);
}

static void Rec0(void) { Record(0); }
static void Rec1(void) { Record(1); }
static void Rec2(void) { Record(2); }
static void Rec3(void) { Record(3); }
static void Rec4(void) { Record(4); }
static void Rec5(void) { Record(5); }

static void (*const col_rec[]) (void) = { Rec0, Rec1, Rec2, Rec3, Rec4, Rec5 };

// A span may cross strips: each gets its own piece, its texture starting
// where the whole span's would be at that column.
static void RecSpan(void)
{
    const int x1 = ds_x1, x2 = ds_x2;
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
        const int from = MAX(x1, strips[s].x1);
        const unsigned n = from - x1;

        c->fn = args_span;
        R_GetSpanArgs(&c->a);
        c->a.s.xfrac = (fixed_t) ((unsigned) ds_xfrac + n * (unsigned) ds_xstep);
        c->a.s.yfrac = (fixed_t) ((unsigned) ds_yfrac + n * (unsigned) ds_ystep);
        c->a.s.x1 = from;
        c->a.s.x2 = MIN(x2, strips[s].x2);
    }
}

static int RecorderOf(void (*fn) (void))
{
    int k;

    for (k = 0; k < NUM_COLS; k++)
    {
        if (col_real[k] == fn)
        {
            return k;
        }
    }
    return -1;
}

void (*R_MT_Col(void (*fn) (void))) (void)
{
    const int k = recording ? RecorderOf(fn) : -1;

    return k >= 0 ? col_rec[k] : fn;
}

static void DrawStripItem(int i, void *unused)
{
    strip_t *s = &strips[i];
    drawcmd_t *c = s->cmds, *const end = s->cmds + s->num;

    for (; c < end; c++)
    {
        c->fn(&c->a);
    }
    s->num = 0;
}

// Strips of even width, so low detail's column pairs never straddle two.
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

void R_MT_BeginFrame(void)
{
    int k, n = I_SetThreads(crispy->renderthreads);

    if (n != num_threads)
    {
        num_threads = n;
        strips_width = -1;
    }
    if (num_threads < 2 || r_mt_single)
    {
        return;
    }
    for (k = 0; k < NUM_COLS; k++)
    {
        col_args[k] = R_DrawFuncArgs(col_real[k]);
    }
    args_span = R_DrawFuncArgs(spanfunc);
    if (RecorderOf(basecolfunc) < 0 || RecorderOf(tlcolfunc) < 0
     || RecorderOf(colfunc) < 0 || args_span == NULL)
    {
        return;     // a drawer this file does not know: draw as before
    }
    if (strips_width != viewwidth)
    {
        SetupStrips();
    }
    real_base = basecolfunc;
    real_col = colfunc;
    real_tl = tlcolfunc;
    real_span = spanfunc;
    basecolfunc = col_rec[RecorderOf(real_base)];
    colfunc = col_rec[RecorderOf(real_col)];
    tlcolfunc = col_rec[RecorderOf(real_tl)];
    spanfunc = RecSpan;
    recording = true;
}

// The walls recorded so far, drawn now: the plane code draws the sky
// itself, and it must land after them, as it does on one thread.
void R_MT_Flush(void)
{
    if (recording)
    {
        I_ParallelFor(num_strips, DrawStripItem, NULL);
    }
}

void R_MT_EndFrame(void)
{
    if (!recording)
    {
        return;
    }
    recording = false;
    basecolfunc = real_base;
    colfunc = real_col;
    tlcolfunc = real_tl;
    spanfunc = real_span;
    I_ParallelFor(num_strips, DrawStripItem, NULL);
}
