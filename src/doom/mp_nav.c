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
//	Finding the way for bots.
//
//	The level is covered with a grid of points 16 units apart.  For
//	each, the map tells whether a player fits there (no wall within its
//	box) and which sectors its box touches; the floor it would stand on
//	and the ceiling above follow from those sectors as they are now, as
//	in P_CheckPosition.  Going from one point to the next follows
//	P_TryMove: a step up of at most 24, and 56 of headroom.
//
//	A search (Dijkstra) runs outward from the bot and meets its goals in
//	the order of the real walking distance.  Where the way is shut by a
//	door, a lift or a floor that a line can move, it goes on if the bot
//	can work that line: right there, or somewhere the search has already
//	been, in which case the route leads to that line first.
//
//	A search is spread over several tics, so that it costs no frames.
//

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "doomdef.h"
#include "doomstat.h"
#include "i_system.h"
#include "m_bbox.h"
#include "mp_game.h"
#include "p_local.h"
#include "p_spec.h"
#include "r_state.h"
#include "mp_nav.h"

#define MAXTOUCH 6          // sectors one point can touch
#define MAXGOALS 400
#define MAXPATH 1500
#define MAXACTIONS 400
#define MAXPENDING 1024
#define MAXSECACT 6
#define MAXSPOTS 16
#define POPS_PER_TIC 6000   // how far a search goes in one tic

// Points
#define PF_SOLID 1          // a player does not fit
#define PF_HURT 2           // the floor hurts
#define PF_WALL 4           // next to a solid point
#define PF_AVOID 8          // touches a line that stops a crusher or lift
#define PF_TRIGGER 16       // an action line is worked from here

static int step = 16;
static int nav_w, nav_h, nav_n;
static int org_x, org_y;
static boolean nav_ready;
static int nav_sectors;     // of the level the grid is for

static byte *flags;
static byte *numtouch;
static unsigned short (*touch)[MAXTOUCH];
static byte *tele;          // teleport line touched + 1
static byte *busy;          // a barrel stands here (as of the last search)

typedef struct
{
    line_t *line;
    int dest;
} teleline_t;

static teleline_t teles[255];
static int numteles;

// Lines that open a way
typedef enum
{
    ACT_DOOR, ACT_LIFT,
    ACT_LOWEST, ACT_HIGHEST,    // a floor comes down
    ACT_RAISE, ACT_STAIRS8, ACT_STAIRS16
} acteffect_t;

typedef struct
{
    line_t *line;
    acteffect_t effect;
    boolean walk;           // walked over; else used
    boolean manual;         // the door behind the line itself
    int node;               // where it is worked from
    int bad_until;          // it did not work: not before this
} action_t;

static action_t actions[MAXACTIONS];
static int numactions;

// Sectors, as of the start of the search
typedef struct
{
    int floor, ceil;        // now
    int lowfloor, highceil; // once opened, or at the end of its move
    int highfloor;          // a lift's top
    boolean moving;
    int numact;
    short act[MAXSECACT];
} navsec_t;

static navsec_t *secs;

// The search
static int *dist, *prev;
static unsigned short *remote;      // the action + 1 this step needs first
static byte *settled;
static short *goalat;               // goal + 1 at this point
static int *heap_node, *heap_key;
static int heap_num, heap_max;

typedef struct
{
    int a, b, sec;
} pending_t;

static pending_t pending[MAXPENDING];
static int numpending;

static navgoal_t goals[MAXGOALS];
static int goalnode[MAXGOALS];
static int goalnext[MAXGOALS];      // others at the same point
static int numgoals, maxwant;
static int best_goal;
static double best_score;
static int searching = -1;          // the bot it is for
static int last_served;
static int last_tic;

typedef struct
{
    boolean asked;
    boolean valid;
    int *path;
    int num, idx;
    navgoal_t goal;
    int action;             // at the end of the path, or -1
    int action_until;       // give up on it then
    int use_after;          // no use press before this
    int off_since;
    int tele_since;         // waiting for a teleporter          // off the route since
    int facing;             // tics it has turned to a line without reaching it
} navbot_t;

static navbot_t navbot[MAXPLAYERS];

static struct
{
    fixed_t x, y;
    int until;
} spots[MAXSPOTS];
static int nextspot;

// --- points ------------------------------------------------------------------

static int NodeAt(fixed_t x, fixed_t y)
{
    const int ix = ((x >> FRACBITS) - org_x + step / 2) / step;
    const int iy = ((y >> FRACBITS) - org_y + step / 2) / step;

    if (ix < 1 || iy < 1 || ix >= nav_w - 1 || iy >= nav_h - 1)
    {
        return -1;
    }
    return iy * nav_w + ix;
}

static fixed_t NodeX(int n)
{
    return (org_x + (n % nav_w) * step) * FRACUNIT;
}

static fixed_t NodeY(int n)
{
    return (org_y + (n / nav_w) * step) * FRACUNIT;
}

static void NodeHeights(int n, int *floor, int *ceil)
{
    int i, f = INT_MIN, c = INT_MAX;

    for (i = 0; i < numtouch[n]; i++)
    {
        const sector_t *s = &sectors[touch[n][i]];

        f = MAX(f, s->floorheight >> FRACBITS);
        c = MIN(c, s->ceilingheight >> FRACBITS);
    }
    *floor = f;
    *ceil = c;
}

// The nearest point to x, y where a player fits (and stands within reach
// of z, unless z is INT_MIN), or -1.
static int NearestNode(fixed_t x, fixed_t y, int z, int reach)
{
    const int c = NodeAt(x, y);
    int best = -1, dx, dy;
    double bestd = 1e30;

    if (c < 0)
    {
        return -1;
    }
    for (dy = -reach; dy <= reach; dy++)
    {
        for (dx = -reach; dx <= reach; dx++)
        {
            const int cx = c % nav_w + dx, cy = c / nav_w + dy;
            const int n = cy * nav_w + cx;
            double ex, ey, d;
            int f, cl;

            if (cx < 1 || cy < 1 || cx >= nav_w - 1 || cy >= nav_h - 1
             || flags[n] & PF_SOLID)
            {
                continue;
            }
            ex = (NodeX(n) - (double) x) / FRACUNIT;
            ey = (NodeY(n) - (double) y) / FRACUNIT;
            d = ex * ex + ey * ey;
            if (z != INT_MIN)
            {
                NodeHeights(n, &f, &cl);
                if (z - f > 48 || f - z > 40)
                {
                    d += 1e6;       // only if there is nothing else
                    if (z - f > 48)
                    {
                        continue;
                    }
                }
            }
            if (d < bestd)
            {
                bestd = d;
                best = n;
            }
        }
    }
    return best;
}

// --- reading the level ---------------------------------------------------------

static boolean BoxTouchesLine(const line_t *l, double x, double y, double r)
{
    const double x1 = l->v1->x / 65536.0, y1 = l->v1->y / 65536.0;
    const double x2 = l->v2->x / 65536.0, y2 = l->v2->y / 65536.0;
    const double dx = x2 - x1, dy = y2 - y1;
    double s, e;

    if (x + r <= MIN(x1, x2) || x - r >= MAX(x1, x2)
     || y + r <= MIN(y1, y2) || y - r >= MAX(y1, y2))
    {
        return false;
    }
    // the middle's distance from the line against the box's reach
    s = dx * (y - y1) - dy * (x - x1);
    e = (fabs(dx) + fabs(dy)) * r;
    return fabs(s) < e;
}

static void AddTouch(int n, const sector_t *s)
{
    const int k = (int) (s - sectors);
    int i;

    for (i = 0; i < numtouch[n]; i++)
    {
        if (touch[n][i] == k)
        {
            return;
        }
    }
    if (numtouch[n] < MAXTOUCH)
    {
        touch[n][numtouch[n]++] = (unsigned short) k;
    }
}

static boolean HurtSector(const sector_t *s)
{
    switch (s->special)
    {
        case 4: case 5: case 7: case 11: case 16:
            return true;
        default:
            return false;
    }
}

// What a line does, if it can open a way.
static boolean ActionOf(int special, action_t *a)
{
    a->walk = false;
    a->manual = false;
    a->effect = ACT_DOOR;
    switch (special)
    {
        case 1: case 26: case 27: case 28: case 31: case 32: case 33:
        case 34: case 117: case 118:
            a->manual = true;
            return true;
        case 29: case 61: case 63: case 99: case 103: case 111: case 112:
        case 114: case 115: case 133: case 134: case 135: case 136:
        case 137:
            return true;
        case 2: case 4: case 86: case 90: case 105: case 106: case 108:
        case 109:
            a->walk = true;
            return true;
        case 21: case 62: case 122: case 123:
            a->effect = ACT_LIFT;
            return true;
        case 10: case 88: case 120: case 121:
            a->effect = ACT_LIFT;
            a->walk = true;
            return true;
        case 23: case 60:
            a->effect = ACT_LOWEST;
            return true;
        case 38: case 82:
            a->effect = ACT_LOWEST;
            a->walk = true;
            return true;
        case 45: case 70: case 71: case 102:
            a->effect = ACT_HIGHEST;
            return true;
        case 19: case 36: case 83: case 98:
            a->effect = ACT_HIGHEST;
            a->walk = true;
            return true;
        case 18: case 20: case 68: case 69: case 131: case 132:
            a->effect = ACT_RAISE;
            return true;
        case 22: case 95: case 119: case 128: case 129: case 130:
            a->effect = ACT_RAISE;
            a->walk = true;
            return true;
        case 7: case 127:
            a->effect = special == 7 ? ACT_STAIRS8 : ACT_STAIRS16;
            return true;
        case 8: case 100:
            a->effect = special == 8 ? ACT_STAIRS8 : ACT_STAIRS16;
            a->walk = true;
            return true;
        default:
            return false;
    }
}

static boolean HasKeyFor(const player_t *p, int special)
{
    switch (special)
    {
        case 26: case 32: case 99: case 133:
            return p->cards[it_bluecard] || p->cards[it_blueskull];
        case 27: case 34: case 136: case 137:
            return p->cards[it_yellowcard] || p->cards[it_yellowskull];
        case 28: case 33: case 134: case 135:
            return p->cards[it_redcard] || p->cards[it_redskull];
        default:
            return true;
    }
}

static double LineDistance(const line_t *l, double x, double y,
                           double *nearx, double *neary)
{
    const double x1 = l->v1->x / 65536.0, y1 = l->v1->y / 65536.0;
    const double dx = l->dx / 65536.0, dy = l->dy / 65536.0;
    const double len2 = dx * dx + dy * dy;
    double t = len2 > 0 ? ((x - x1) * dx + (y - y1) * dy) / len2 : 0;
    // not its very end: the use trace must meet it
    const double margin = len2 > 0 ? MIN(8.0 / sqrt(len2), 0.4) : 0;

    t = t < margin ? margin : t > 1 - margin ? 1 - margin : t;
    *nearx = x1 + dx * t;
    *neary = y1 + dy * t;
    return hypot(x - *nearx, y - *neary);
}

static boolean OnFront(const line_t *l, double x, double y)
{
    return (l->dx / 65536.0) * (y - l->v1->y / 65536.0)
         - (l->dy / 65536.0) * (x - l->v1->x / 65536.0) < 0;
}

// Where a line is worked from.
static int ActionNode(const action_t *a)
{
    const line_t *l = a->line;
    const double mx = (l->v1->x + l->dx / 2) / 65536.0;
    const double my = (l->v1->y + l->dy / 2) / 65536.0;
    const int c = NodeAt((fixed_t) (mx * FRACUNIT), (fixed_t) (my * FRACUNIT));
    int best = -1, dx, dy;
    double bestd = 1e30;

    if (c < 0)
    {
        return -1;
    }
    for (dy = -4; dy <= 4; dy++)
    {
        for (dx = -4; dx <= 4; dx++)
        {
            const int cx = c % nav_w + dx, cy = c / nav_w + dy;
            const int n = cy * nav_w + cx;
            double x, y, d, nx, ny;

            if (cx < 1 || cy < 1 || cx >= nav_w - 1 || cy >= nav_h - 1
             || flags[n] & PF_SOLID)
            {
                continue;
            }
            x = NodeX(n) / 65536.0;
            y = NodeY(n) / 65536.0;
            if (a->walk)
            {
                d = hypot(x - mx, y - my);
            }
            else
            {
                if (!OnFront(l, x, y) || LineDistance(l, x, y, &nx, &ny) > 48
                 || (l->frontsector != NULL
                  && R_PointInSubsector(NodeX(n), NodeY(n))->sector
                     != l->frontsector))
                {
                    continue;
                }
                d = hypot(x - mx, y - my);
            }
            if (d < bestd)
            {
                bestd = d;
                best = n;
            }
        }
    }
    return best;
}

static void FreeLevel(void)
{
    int i;

    free(flags); free(numtouch); free(touch); free(tele); free(busy);
    free(secs); free(dist); free(prev); free(remote); free(settled);
    free(goalat);
    flags = numtouch = tele = busy = settled = NULL;
    touch = NULL;
    secs = NULL;
    dist = prev = NULL;
    remote = NULL;
    goalat = NULL;
    for (i = 0; i < MAXPLAYERS; i++)
    {
        free(navbot[i].path);
        memset(&navbot[i], 0, sizeof(navbot[i]));
    }
    memset(spots, 0, sizeof(spots));
    searching = -1;
    nav_ready = false;
}

void NAV_Reset(void)
{
    FreeLevel();
}

static void NodesNear(const line_t *l, int r, int *x1, int *y1, int *x2, int *y2)
{
    *x1 = MAX(1, ((l->bbox[BOXLEFT] >> FRACBITS) - r - org_x) / step);
    *y1 = MAX(1, ((l->bbox[BOXBOTTOM] >> FRACBITS) - r - org_y) / step);
    *x2 = MIN(nav_w - 2, ((l->bbox[BOXRIGHT] >> FRACBITS) + r - org_x) / step + 1);
    *y2 = MIN(nav_h - 2, ((l->bbox[BOXTOP] >> FRACBITS) + r - org_y) / step + 1);
}

static void ReadLevel(void)
{
    int minx = INT_MAX, miny = INT_MAX, maxx = INT_MIN, maxy = INT_MIN;
    int i, x, y, x1, y1, x2, y2;
    thinker_t *th;

    FreeLevel();
    nav_sectors = numsectors;
    for (i = 0; i < numvertexes; i++)
    {
        minx = MIN(minx, vertexes[i].x >> FRACBITS);
        maxx = MAX(maxx, vertexes[i].x >> FRACBITS);
        miny = MIN(miny, vertexes[i].y >> FRACBITS);
        maxy = MAX(maxy, vertexes[i].y >> FRACBITS);
    }
    for (step = 16; ; step += 8)
    {
        nav_w = (maxx - minx) / step + 7;
        nav_h = (maxy - miny) / step + 7;
        if (nav_w * (double) nav_h < 1500000)
        {
            break;
        }
    }
    org_x = minx - 3 * step;
    org_y = miny - 3 * step;
    nav_n = nav_w * nav_h;
    flags = calloc(nav_n, 1);
    numtouch = calloc(nav_n, 1);
    touch = calloc(nav_n, sizeof(*touch));
    tele = calloc(nav_n, 1);
    busy = calloc(nav_n, 1);
    dist = malloc(nav_n * sizeof(*dist));
    prev = malloc(nav_n * sizeof(*prev));
    remote = malloc(nav_n * sizeof(*remote));
    settled = malloc(nav_n);
    goalat = calloc(nav_n, sizeof(*goalat));
    secs = calloc(numsectors + 1, sizeof(*secs));
    if (!flags || !numtouch || !touch || !tele || !busy || !dist || !prev
     || !remote || !settled || !goalat || !secs)
    {
        I_Error("ReadLevel: no memory for the bots' map");
    }

    for (y = 1; y < nav_h - 1; y++)
    {
        for (x = 1; x < nav_w - 1; x++)
        {
            const int n = y * nav_w + x;
            const sector_t *s = R_PointInSubsector(NodeX(n), NodeY(n))->sector;

            AddTouch(n, s);
            if (HurtSector(s))
            {
                flags[n] |= PF_HURT;
            }
        }
    }

    numteles = 0;
    numactions = 0;
    for (i = 0; i < numlines; i++)
    {
        line_t *l = &lines[i];
        const boolean solid = l->backsector == NULL || (l->flags & ML_BLOCKING);
        boolean avoid = false;
        int t = 0;

        switch (l->special)
        {
            case 54: case 57: case 74: case 89:
                avoid = true;
                break;
            case 39: case 97:
                if (numteles < 255)
                {
                    int dest = -1;

                    for (th = thinkercap.next; th != &thinkercap && dest < 0;
                         th = th->next)
                    {
                        const mobj_t *m = (const mobj_t *) th;

                        if (th->function.acp1 == (actionf_p1) P_MobjThinker
                         && m->type == MT_TELEPORTMAN
                         && m->subsector->sector->tag == l->tag)
                        {
                            dest = NodeAt(m->x, m->y);
                        }
                    }
                    teles[numteles].line = l;
                    teles[numteles].dest = dest;
                    t = ++numteles;
                }
                break;
            default:
                break;
        }

        NodesNear(l, 16, &x1, &y1, &x2, &y2);
        for (y = y1; y <= y2; y++)
        {
            for (x = x1; x <= x2; x++)
            {
                const int n = y * nav_w + x;

                if (!BoxTouchesLine(l, org_x + x * step, org_y + y * step, 16))
                {
                    continue;
                }
                if (solid)
                {
                    flags[n] |= PF_SOLID;
                    continue;
                }
                AddTouch(n, l->frontsector);
                AddTouch(n, l->backsector);
                if (avoid)
                {
                    flags[n] |= PF_AVOID;
                }
                if (t)
                {
                    tele[n] = t;
                }
            }
        }
    }

    // things in the way that never move
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        const mobj_t *m = (const mobj_t *) th;
        int r;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker
         || !(m->flags & MF_SOLID) || m->flags & MF_SHOOTABLE
         || m->player != NULL)
        {
            continue;
        }
        r = (m->radius >> FRACBITS) + 16;
        x1 = MAX(1, ((m->x >> FRACBITS) - r - org_x) / step);
        y1 = MAX(1, ((m->y >> FRACBITS) - r - org_y) / step);
        x2 = MIN(nav_w - 2, ((m->x >> FRACBITS) + r - org_x) / step + 1);
        y2 = MIN(nav_h - 2, ((m->y >> FRACBITS) + r - org_y) / step + 1);
        for (y = y1; y <= y2; y++)
        {
            for (x = x1; x <= x2; x++)
            {
                if (abs(org_x + x * step - (m->x >> FRACBITS)) < r
                 && abs(org_y + y * step - (m->y >> FRACBITS)) < r)
                {
                    flags[y * nav_w + x] |= PF_SOLID;
                }
            }
        }
    }
    for (y = 1; y < nav_h - 1; y++)
    {
        for (x = 1; x < nav_w - 1; x++)
        {
            const int n = y * nav_w + x;

            if (!(flags[n] & PF_SOLID)
             && ((flags[n - 1] | flags[n + 1] | flags[n - nav_w]
                | flags[n + nav_w] | flags[n - nav_w - 1] | flags[n - nav_w + 1]
                | flags[n + nav_w - 1] | flags[n + nav_w + 1]) & PF_SOLID))
            {
                flags[n] |= PF_WALL;
            }
        }
    }

    for (i = 0; i < numlines && numactions < MAXACTIONS; i++)
    {
        action_t *a = &actions[numactions];

        if (!ActionOf(lines[i].special, a)
         || (a->manual ? lines[i].backsector == NULL : lines[i].tag == 0))
        {
            continue;
        }
        a->line = &lines[i];
        a->bad_until = 0;
        a->node = ActionNode(a);
        if (a->node >= 0)
        {
            flags[a->node] |= PF_TRIGGER;
        }
        numactions++;
    }

    for (i = 0; i < MAXPLAYERS; i++)
    {
        navbot[i].action = -1;
    }
    last_tic = -1;
    nav_ready = true;
}

// --- the search ----------------------------------------------------------------

static void HeapPush(int node, int key)
{
    int i = heap_num++;

    if (heap_num > heap_max)
    {
        heap_max = heap_max ? heap_max * 2 : 4096;
        heap_node = I_Realloc(heap_node, heap_max * sizeof(*heap_node));
        heap_key = I_Realloc(heap_key, heap_max * sizeof(*heap_key));
    }
    while (i > 0 && heap_key[(i - 1) / 2] > key)
    {
        heap_key[i] = heap_key[(i - 1) / 2];
        heap_node[i] = heap_node[(i - 1) / 2];
        i = (i - 1) / 2;
    }
    heap_key[i] = key;
    heap_node[i] = node;
}

static int HeapPop(int *key)
{
    const int node = heap_node[0];
    int k, n, i = 0;

    *key = heap_key[0];
    --heap_num;
    k = heap_key[heap_num];
    n = heap_node[heap_num];
    while (i * 2 + 1 < heap_num)
    {
        int c = i * 2 + 1;

        if (c + 1 < heap_num && heap_key[c + 1] < heap_key[c])
        {
            c++;
        }
        if (heap_key[c] >= k)
        {
            break;
        }
        heap_key[i] = heap_key[c];
        heap_node[i] = heap_node[c];
        i = c;
    }
    heap_key[i] = k;
    heap_node[i] = n;
    return node;
}

// The steps a line builds, as in EV_BuildStairs: from the tagged sector on
// through neighbours with the same floor.
static void ReadStairs(int first, int rise, int act)
{
    int cur = first, height = secs[first].floor, guard, i;

    for (guard = 0; guard < 64; guard++)
    {
        const sector_t *s = &sectors[cur];
        int next = -1;

        height += rise;
        secs[cur].highfloor = MAX(secs[cur].highfloor, height);
        if (cur != first && secs[cur].numact < MAXSECACT)
        {
            secs[cur].act[secs[cur].numact++] = act;
        }
        for (i = 0; i < s->linecount && next < 0; i++)
        {
            const line_t *l = s->lines[i];

            if (l->flags & ML_TWOSIDED && l->frontsector == s
             && l->backsector != NULL && l->backsector->floorpic == s->floorpic
             && secs[l->backsector - sectors].highfloor
                == secs[l->backsector - sectors].floor)
            {
                next = (int) (l->backsector - sectors);
            }
        }
        if (next < 0)
        {
            break;
        }
        cur = next;
    }
}

// The sectors as they are, and as the lines this bot can work would make them.
static void ReadSectors(const player_t *p)
{
    int i, k;

    for (i = 0; i < numsectors; i++)
    {
        sector_t *s = &sectors[i];
        navsec_t *n = &secs[i];

        n->floor = n->lowfloor = n->highfloor = s->floorheight >> FRACBITS;
        n->ceil = n->highceil = s->ceilingheight >> FRACBITS;
        n->numact = 0;
        n->moving = s->specialdata != NULL;
        if (s->specialdata != NULL)
        {
            const thinker_t *th = s->specialdata;

            if (th->function.acp1 == (actionf_p1) T_PlatRaise)
            {
                const plat_t *plat = s->specialdata;

                n->lowfloor = MIN(n->floor, plat->low >> FRACBITS);
                n->highfloor = MAX(n->floor, plat->high >> FRACBITS);
            }
            else if (th->function.acp1 == (actionf_p1) T_VerticalDoor)
            {
                n->highceil = MAX(n->ceil, ((vldoor_t *) s->specialdata)->topheight >> FRACBITS);
            }
            else if (th->function.acp1 == (actionf_p1) T_MoveFloor)
            {
                const int d = ((floormove_t *) s->specialdata)->floordestheight >> FRACBITS;

                n->lowfloor = MIN(n->floor, d);
                n->highfloor = MAX(n->floor, d);
            }
            else if (th->function.acp1 == (actionf_p1) T_MoveCeiling)
            {
                n->highceil = MAX(n->ceil, ((ceiling_t *) s->specialdata)->topheight >> FRACBITS);
            }
        }
    }
    for (k = 0; k < numactions; k++)
    {
        const action_t *a = &actions[k];
        action_t now;

        // used up, not yet to be tried again, or no key
        if (!ActionOf(a->line->special, &now) || now.effect != a->effect
         || leveltime < a->bad_until || !HasKeyFor(p, a->line->special))
        {
            continue;
        }
        // in co-op the map's switches are the people's to work
        if (!deathmatch && !a->manual && a->effect != ACT_LIFT)
        {
            continue;
        }
        for (i = 0; i < numsectors; i++)
        {
            sector_t *s = &sectors[i];
            navsec_t *n = &secs[i];

            if (a->manual ? s != a->line->backsector : s->tag != a->line->tag)
            {
                continue;
            }
            if (n->numact < MAXSECACT)
            {
                n->act[n->numact++] = k;
            }
            if (n->moving)
            {
                continue;
            }
            switch (a->effect)
            {
                case ACT_DOOR:
                    n->highceil = MAX(n->highceil,
                        (P_FindLowestCeilingSurrounding(s) >> FRACBITS) - 4);
                    break;
                case ACT_HIGHEST:
                    n->lowfloor = MIN(n->lowfloor,
                        P_FindHighestFloorSurrounding(s) >> FRACBITS);
                    break;
                case ACT_RAISE:
                    n->highfloor = MAX(n->highfloor,
                        P_FindNextHighestFloor(s, s->floorheight) >> FRACBITS);
                    break;
                case ACT_STAIRS8:
                case ACT_STAIRS16:
                    ReadStairs(i, a->effect == ACT_STAIRS8 ? 8 : 16, k);
                    break;
                default:
                    n->lowfloor = MIN(n->lowfloor,
                        P_FindLowestFloorSurrounding(s) >> FRACBITS);
                    break;
            }
        }
    }
}

// Things that stand in the way for now
static void ReadBusy(void)
{
    thinker_t *th;

    memset(busy, 0, nav_n);
    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
        const mobj_t *m = (const mobj_t *) th;
        int r, x, y, cx, cy;

        if (th->function.acp1 != (actionf_p1) P_MobjThinker
         || m->type != MT_BARREL || !(m->flags & MF_SOLID))
        {
            continue;
        }
        r = (m->radius >> FRACBITS) + 16;
        cx = ((m->x >> FRACBITS) - org_x) / step;
        cy = ((m->y >> FRACBITS) - org_y) / step;
        for (y = MAX(1, cy - 3); y <= MIN(nav_h - 2, cy + 3); y++)
        {
            for (x = MAX(1, cx - 3); x <= MIN(nav_w - 2, cx + 3); x++)
            {
                if (abs(org_x + x * step - (m->x >> FRACBITS)) < r
                 && abs(org_y + y * step - (m->y >> FRACBITS)) < r)
                {
                    busy[y * nav_w + x] = 1;
                }
            }
        }
    }
}

static void StopSearch(void)
{
    int i;

    for (i = 0; i < numgoals; i++)
    {
        if (goalnode[i] >= 0)
        {
            goalat[goalnode[i]] = 0;
        }
    }
    numgoals = 0;
    searching = -1;
}

static boolean StartSearch(int pn)
{
    const player_t *p = &players[pn];
    int i, start;

    navbot[pn].asked = false;
    numgoals = B_CollectGoals(pn, goals, MAXGOALS);
    maxwant = 0;
    for (i = 0; i < numgoals; i++)
    {
        goalnode[i] = NearestNode(goals[i].x, goals[i].y, goals[i].z >> FRACBITS, 2);
        goalnext[i] = -1;
        if (goalnode[i] < 0)
        {
            continue;
        }
        goalnext[i] = goalat[goalnode[i]] - 1;
        goalat[goalnode[i]] = i + 1;
        maxwant = MAX(maxwant, goals[i].want);
    }
    start = NearestNode(p->mo->x, p->mo->y, INT_MIN, 3);
    if (start < 0 || maxwant == 0)
    {
        StopSearch();
        navbot[pn].valid = false;
        return false;
    }
    ReadSectors(p);
    ReadBusy();
    for (i = 0; i < nav_n; i++)
    {
        dist[i] = INT_MAX;
    }
    memset(settled, 0, nav_n);
    memset(remote, 0, nav_n * sizeof(*remote));
    heap_num = 0;
    numpending = 0;
    best_goal = -1;
    best_score = 0;
    dist[start] = 0;
    prev[start] = -1;
    HeapPush(start, 0);
    searching = pn;
    return true;
}

static void Relax(int a, int b, int key, int act)
{
    if (!settled[b] && key < dist[b])
    {
        dist[b] = key;
        prev[b] = a;
        remote[b] = act;
        HeapPush(b, key);
    }
}

// The teleport line crossed on the way from a to b, or NULL.
static const teleline_t *TeleCrossed(int a, int b)
{
    const int t = tele[b] ? tele[b] : tele[a];
    const line_t *l;

    if (!t)
    {
        return NULL;
    }
    l = teles[t - 1].line;
    if ((l->special != 39 && l->special != 97) || teles[t - 1].dest < 0
     || !OnFront(l, NodeX(a) / 65536.0, NodeY(a) / 65536.0)
     || OnFront(l, NodeX(b) / 65536.0, NodeY(b) / 65536.0))
    {
        return NULL;
    }
    return &teles[t - 1];
}

// Can action k be worked from around point n?
static boolean ActionHere(int k, int n)
{
    const action_t *a = &actions[k];
    double nx, ny;
    const double x = NodeX(n) / 65536.0, y = NodeY(n) / 65536.0;

    return !a->walk && OnFront(a->line, x, y)
        && LineDistance(a->line, x, y, &nx, &ny) < 40;
}

static int StepCost(int a, int b)
{
    int c = (b == a - 1 || b == a + 1 || b == a - nav_w || b == a + nav_w)
          ? step : step * 23 / 16;
    int i;

    if (flags[b] & PF_WALL)
    {
        c += 7;
    }
    if (flags[b] & PF_HURT)
    {
        c += 70;
    }
    if (flags[b] & PF_AVOID)
    {
        c += 1500;
    }
    if (busy[b])
    {
        c += 150;
    }
    for (i = 0; i < MAXSPOTS; i++)
    {
        if (spots[i].until > leveltime
         && abs(NodeX(b) - spots[i].x) < 40 * FRACUNIT
         && abs(NodeY(b) - spots[i].y) < 40 * FRACUNIT)
        {
            c += 100;
        }
    }
    return c;
}

static void TryStep(int a, int b)
{
    int i, fa = INT_MIN, ca = INT_MAX, fah = INT_MIN, fb = INT_MIN, cb = INT_MAX;
    int fbo = INT_MIN, cbo = INT_MAX, sec = -1, cost;
    const teleline_t *t;

    if (settled[b] || flags[b] & PF_SOLID)
    {
        return;
    }
    for (i = 0; i < numtouch[a]; i++)
    {
        const navsec_t *s = &secs[touch[a][i]];

        fa = MAX(fa, s->floor);
        ca = MIN(ca, s->ceil);
        fah = MAX(fah, s->highfloor);
    }
    for (i = 0; i < numtouch[b]; i++)
    {
        const navsec_t *s = &secs[touch[b][i]];

        fb = MAX(fb, s->floor);
        cb = MIN(cb, s->ceil);
        fbo = MAX(fbo, s->lowfloor);
        cbo = MIN(cbo, s->highceil);
    }
    cost = dist[a] + StepCost(a, b);
    if (fb - fa <= 24 && cb - MAX(fa, fb) >= 56)
    {
        t = TeleCrossed(a, b);
        if (t != NULL)
        {
            Relax(a, t->dest, cost + 64, 0);
            return;
        }
        Relax(a, b, cost, 0);
        return;
    }
    // shut now: would it open?
    if (fbo - fah > 24 || cbo - MAX(fa, fbo) < 56)
    {
        return;
    }
    for (i = 0; i < numtouch[b] && sec < 0; i++)
    {
        const navsec_t *s = &secs[touch[b][i]];

        if ((s->ceil < s->highceil && s->ceil - MAX(fa, fbo) < 56)
         || (s->floor > s->lowfloor && s->floor - fa > 24))
        {
            sec = touch[b][i];
        }
    }
    for (i = 0; i < numtouch[a] && sec < 0; i++)
    {
        const navsec_t *s = &secs[touch[a][i]];

        if (s->highfloor > s->floor)
        {
            sec = touch[a][i];
        }
    }
    if (sec < 0)
    {
        return;
    }
    if (secs[sec].moving)
    {
        Relax(a, b, cost + 100, 0);
        return;
    }
    // under a shut door already: the way in opened it
    if (ca - fa < 56)
    {
        for (i = 0; i < numtouch[a]; i++)
        {
            if (touch[a][i] == sec)
            {
                Relax(a, b, cost, 0);
                return;
            }
        }
    }
    for (i = 0; i < secs[sec].numact; i++)
    {
        if (ActionHere(secs[sec].act[i], a))
        {
            Relax(a, b, cost + 100, 0);
            return;
        }
    }
    for (i = 0; i < secs[sec].numact; i++)
    {
        const int k = secs[sec].act[i], n = actions[k].node;

        if (n >= 0 && settled[n] && !actions[k].manual)
        {
            Relax(a, b, MAX(cost, dist[n]) + 400, k + 1);
            return;
        }
    }
    if (secs[sec].numact > 0 && numpending < MAXPENDING)
    {
        pending[numpending].a = a;
        pending[numpending].b = b;
        pending[numpending].sec = sec;
        numpending++;
    }
}

static void FinishSearch(void)
{
    const int pn = searching;
    navbot_t *b = &navbot[pn];
    int end, i, n, action = -1, guard;

    if (best_goal < 0 && deathmatch && numgoals < MAXGOALS)
    {
        // nothing it wants can be reached: somewhere that can
        for (i = 0; i < 400 && best_goal < 0; i++)
        {
            n = (rand() % nav_h) * nav_w + rand() % nav_w;
            if (settled[n] && dist[n] > 200 && !(flags[n] & (PF_HURT | PF_WALL)))
            {
                memset(&goals[numgoals], 0, sizeof(goals[0]));
                goals[numgoals].x = NodeX(n);
                goals[numgoals].y = NodeY(n);
                goals[numgoals].want = 1;
                goalnode[numgoals] = n;
                best_goal = numgoals++;
            }
        }
    }
    if (best_goal < 0)
    {
        b->valid = false;
        b->num = 0;
        StopSearch();
        return;
    }
    b->goal = goals[best_goal];
    end = goalnode[best_goal];
    // the first step that needs a line worked elsewhere: go there instead
    for (guard = 0; guard < 16; guard++)
    {
        int first = -1;

        for (n = end, i = 0; n >= 0 && i < nav_n; n = prev[n], i++)
        {
            if (remote[n])
            {
                first = remote[n] - 1;
            }
        }
        if (first < 0 || actions[first].node < 0)
        {
            break;
        }
        action = first;
        end = actions[first].node;
    }
    for (n = end, i = 0; n >= 0 && i < nav_n; n = prev[n])
    {
        i++;
    }
    if (b->path == NULL)
    {
        b->path = malloc(MAXPATH * sizeof(*b->path));
        if (b->path == NULL)
        {
            I_Error("FinishSearch: no memory for a bot's route");
        }
    }
    b->num = MIN(i, MAXPATH);
    if (i > MAXPATH)
    {
        action = -1;
    }
    for (n = end; n >= 0 && i > 0; n = prev[n])
    {
        if (--i < MAXPATH)
        {
            b->path[i] = n;
        }
    }
    b->idx = 0;
    b->action = action;
    b->action_until = 0;
    b->off_since = 0;
    b->facing = 0;
    b->valid = true;
    StopSearch();
}

static void Search(int pops)
{
    while (heap_num > 0 && pops-- > 0)
    {
        int key, i;
        const int n = HeapPop(&key);

        if (settled[n] || key != dist[n])
        {
            continue;
        }
        // nothing further out can be worth more
        if (best_goal >= 0 && maxwant * 1000.0 / (key + 400) <= best_score)
        {
            FinishSearch();
            return;
        }
        settled[n] = 1;
        for (i = goalat[n] - 1; i >= 0; i = goalnext[i])
        {
            const double score = goals[i].want * 1000.0 / (key + 400);

            if (goals[i].maxwalk > 0 && key > goals[i].maxwalk)
            {
                continue;
            }

            if (score > best_score)
            {
                best_score = score;
                best_goal = i;
            }
        }
        if (flags[n] & PF_TRIGGER)
        {
            int k, j, m;

            for (k = 0; k < numactions; k++)
            {
                if (actions[k].node != n || actions[k].manual)
                {
                    continue;
                }
                for (j = 0; j < numpending; j++)
                {
                    const navsec_t *s = &secs[pending[j].sec];

                    for (m = 0; m < s->numact; m++)
                    {
                        if (s->act[m] == k)
                        {
                            Relax(pending[j].a, pending[j].b, key + 400, k + 1);
                            break;
                        }
                    }
                }
            }
        }
        {
            const boolean w = !(flags[n - 1] & PF_SOLID);
            const boolean e = !(flags[n + 1] & PF_SOLID);
            const boolean s = !(flags[n - nav_w] & PF_SOLID);
            const boolean t = !(flags[n + nav_w] & PF_SOLID);

            TryStep(n, n - 1);
            TryStep(n, n + 1);
            TryStep(n, n - nav_w);
            TryStep(n, n + nav_w);
            if (s && w) TryStep(n, n - nav_w - 1);
            if (s && e) TryStep(n, n - nav_w + 1);
            if (t && w) TryStep(n, n + nav_w - 1);
            if (t && e) TryStep(n, n + nav_w + 1);
        }
    }
    if (heap_num == 0)
    {
        FinishSearch();
    }
}

void NAV_Ticker(void)
{
    int i;

    if (!nav_ready || nav_sectors != numsectors)
    {
        ReadLevel();
    }
    if (last_tic == leveltime)
    {
        return;
    }
    last_tic = leveltime;
    if (searching >= 0 && (!playeringame[searching]
                        || players[searching].playerstate != PST_LIVE))
    {
        StopSearch();
    }
    for (i = 1; searching < 0 && i <= MAXPLAYERS; i++)
    {
        const int pn = (last_served + i) % MAXPLAYERS;

        if (navbot[pn].asked && playeringame[pn] && players[pn].mo != NULL
         && players[pn].playerstate == PST_LIVE)
        {
            last_served = pn;
            StartSearch(pn);
        }
    }
    if (searching >= 0)
    {
        Search(POPS_PER_TIC);
    }
}

void NAV_Request(int pn)
{
    navbot[pn].asked = true;
}

boolean NAV_Pending(int pn)
{
    return navbot[pn].asked || searching == pn;
}

void NAV_Clear(int pn)
{
    if (searching == pn)
    {
        StopSearch();
    }
    navbot[pn].asked = false;
    navbot[pn].valid = false;
}

boolean NAV_Goal(int pn, navgoal_t *goal)
{
    if (!nav_ready || !navbot[pn].valid)
    {
        return false;
    }
    *goal = navbot[pn].goal;
    return true;
}

void NAV_Blocked(fixed_t x, fixed_t y)
{
    spots[nextspot].x = x;
    spots[nextspot].y = y;
    spots[nextspot].until = leveltime + 6 * TICRATE;
    nextspot = (nextspot + 1) % MAXSPOTS;
}

// --- following the route -----------------------------------------------------------

// Can a player go from point a to its neighbour b as things stand?
static boolean StepOpen(int a, int b)
{
    int fa, ca, fb, cb;

    if (flags[b] & PF_SOLID)
    {
        return false;
    }
    NodeHeights(a, &fa, &ca);
    NodeHeights(b, &fb, &cb);
    return fb - fa <= 24 && cb - MAX(fa, fb) >= 56;
}

static boolean Walkable(fixed_t x1, fixed_t y1, fixed_t x2, fixed_t y2,
                        boolean hurt)
{
    const double dx = (x2 - (double) x1) / FRACUNIT;
    const double dy = (y2 - (double) y1) / FRACUNIT;
    const int n = (int) (hypot(dx, dy) / 8) + 1;
    int i, last = NodeAt(x1, y1);

    if (last < 0)
    {
        return false;
    }
    for (i = 1; i <= n; i++)
    {
        const int k = NodeAt(x1 + (fixed_t) (dx * i / n * FRACUNIT),
                             y1 + (fixed_t) (dy * i / n * FRACUNIT));

        if (k == last)
        {
            continue;
        }
        if (k < 0 || !StepOpen(last, k) || busy[k] || tele[k]
         || flags[k] & PF_AVOID || (!hurt && flags[k] & PF_HURT))
        {
            return false;
        }
        last = k;
    }
    return true;
}

boolean NAV_CanWalk(const mobj_t *mo, fixed_t x, fixed_t y)
{
    const int n = nav_ready ? NodeAt(mo->x, mo->y) : -1;

    return n < 0 || Walkable(mo->x, mo->y, x, y, flags[n] & PF_HURT);
}

// Would pressing use, facing as the mobj does, work this line?
static boolean UseMeets(const mobj_t *mo, const line_t *want)
{
    const double x = mo->x / 65536.0, y = mo->y / 65536.0;
    const double ang = mo->angle * (2 * M_PI / 4294967296.0);
    const double rx = cos(ang) * 64, ry = sin(ang) * 64;
    double mine = -1;
    int pass, i;

    for (pass = 0; pass < 2; pass++)
    {
        for (i = 0; i < (pass ? numlines : 1); i++)
        {
            const line_t *l = pass ? &lines[i] : want;
            const double x1 = l->v1->x / 65536.0, y1 = l->v1->y / 65536.0;
            const double dx = l->dx / 65536.0, dy = l->dy / 65536.0;
            const double den = rx * dy - ry * dx;
            double t, u;

            if (fabs(den) < 1e-9)
            {
                continue;
            }
            t = ((x1 - x) * dy - (y1 - y) * dx) / den;
            u = ((x1 - x) * ry - (y1 - y) * rx) / den;
            if (t < 0 || t > 0.97 || u < 0.01 || u > 0.99)
            {
                continue;
            }
            if (!pass)
            {
                mine = t;
            }
            else if (l != want && t < mine
                  && (l->special || l->backsector == NULL
                   || MIN(l->frontsector->ceilingheight, l->backsector->ceilingheight)
                      <= MAX(l->frontsector->floorheight, l->backsector->floorheight)))
            {
                return false;       // something else is in front
            }
        }
        if (mine < 0)
        {
            return false;
        }
    }
    return true;
}

// Work a line in front: turn to it, and press use once.
// From point `from`, or as far off as the line is in reach.
static navresult_t WorkLine(navbot_t *b, const mobj_t *mo, const line_t *l,
                            int from, fixed_t *x, fixed_t *y)
{
    int i;
    double nx, ny;
    const double d = LineDistance(l, mo->x / 65536.0, mo->y / 65536.0, &nx, &ny);

    *x = (fixed_t) (nx * FRACUNIT);
    *y = (fixed_t) (ny * FRACUNIT);
    if (leveltime < b->use_after)
    {
        return NAV_WAIT;
    }
    if (UseMeets(mo, l))
    {
        b->use_after = leveltime + TICRATE;
        b->facing = 0;
        return NAV_USE;
    }
    // to where it is worked from first: there may be another line, or
    // another door, in between
    if (P_AproxDistance(NodeX(from) - mo->x, NodeY(from) - mo->y) > 14 * FRACUNIT
     && b->facing < TICRATE)
    {
        *x = NodeX(from);
        *y = NodeY(from);
        b->facing++;
        return NAV_MOVE;
    }
    if (d > 48)
    {
        return NAV_MOVE;
    }
    if (++b->facing > 2 * TICRATE)
    {
        // it cannot be worked from here after all
        for (i = 0; i < numactions; i++)
        {
            if (actions[i].line == l)
            {
                actions[i].bad_until = leveltime + 10 * TICRATE;
            }
        }
        b->facing = 0;
        b->valid = false;
        return NAV_NONE;
    }
    return NAV_FACE;
}

// The action in reach that opens the way from point a to b.
static const line_t *LineHere(const mobj_t *mo, const player_t *p, int a, int b)
{
    const double x = mo->x / 65536.0, y = mo->y / 65536.0;
    const line_t *best = NULL;
    double bestd = 64, d, nx, ny;
    int i, k;

    (void) a;
    for (k = 0; k < numactions; k++)
    {
        const action_t *act = &actions[k];
        const line_t *l = act->line;

        if (act->walk || !l->special || !HasKeyFor(p, l->special)
         || leveltime < act->bad_until || !OnFront(l, x, y))
        {
            continue;
        }
        for (i = 0; i < numtouch[b]; i++)
        {
            const sector_t *s = &sectors[touch[b][i]];

            if (act->manual ? s == l->backsector : s->tag == l->tag)
            {
                d = LineDistance(l, x, y, &nx, &ny);
                if (d < bestd)
                {
                    bestd = d;
                    best = l;
                }
                break;
            }
        }
    }
    return best;
}

static boolean Moving(int n)
{
    int i;

    for (i = 0; i < numtouch[n]; i++)
    {
        if (sectors[touch[n][i]].specialdata != NULL)
        {
            return true;
        }
    }
    return false;
}

// Bots on one side take a teleporter one at a time: PN waits while a
// teammate is nearer to the line or still stands where it leads.
static boolean TeleportBusy(int pn, const teleline_t *t)
{
    navbot_t *const b = &navbot[pn];
    const mobj_t *const mo = players[pn].mo;
    double nx, ny;
    const double mine = LineDistance(t->line, mo->x / 65536.0, mo->y / 65536.0,
                                     &nx, &ny);
    boolean busy = false;
    int i;

    if (mine > 88)
    {
        return false;       // not there yet
    }
    for (i = 0; i < MAXPLAYERS && !busy; i++)
    {
        const mobj_t *const o = players[i].mo;
        double d;

        if (i == pn || !playeringame[i] || o == NULL || o->health <= 0
         || !MP_Allies(pn, i))
        {
            continue;
        }
        if (t->dest >= 0 && P_AproxDistance(o->x - NodeX(t->dest),
                                            o->y - NodeY(t->dest)) < 48 * FRACUNIT)
        {
            busy = true;
        }
        else if (MP_IsBot(i) && abs(o->z - mo->z) < 64 * FRACUNIT
              && P_AproxDistance(o->x - mo->x, o->y - mo->y) < 160 * FRACUNIT)
        {
            d = LineDistance(t->line, o->x / 65536.0, o->y / 65536.0, &nx, &ny);
            busy = d < mine || (d == mine && i < pn);
        }
    }
    if (!busy)
    {
        b->tele_since = 0;
        return false;
    }
    if (!b->tele_since || leveltime - b->tele_since > 6 * TICRATE)
    {
        b->tele_since = leveltime;
    }
    // somebody may stay there: 2 seconds is enough manners
    return leveltime - b->tele_since < 2 * TICRATE;
}

navresult_t NAV_Follow(int pn, fixed_t *x, fixed_t *y)
{
    navbot_t *b = &navbot[pn];
    const player_t *p = &players[pn];
    const mobj_t *mo = p->mo;
    int i, end, target = -1, here;
    boolean shut = false, port = false, hurt;
    double d, bestd;

    if (!nav_ready || !b->valid || b->num == 0)
    {
        return NAV_NONE;
    }
    here = NodeAt(mo->x, mo->y);
    hurt = here >= 0 && (flags[here] & PF_HURT);

    // a teleport took it further along the route
    if (P_AproxDistance(NodeX(b->path[b->idx]) - mo->x,
                        NodeY(b->path[b->idx]) - mo->y) > 160 * FRACUNIT)
    {
        for (i = b->idx; i < b->num; i++)
        {
            if (P_AproxDistance(NodeX(b->path[i]) - mo->x,
                                NodeY(b->path[i]) - mo->y) < 48 * FRACUNIT)
            {
                b->idx = i;
                break;
            }
        }
    }

    // how far ahead the way is open
    for (end = b->idx; end + 1 < b->num && end < b->idx + 28; end++)
    {
        const int n = b->path[end], m = b->path[end + 1];

        if (abs(m % nav_w - n % nav_w) > 1 || abs(m / nav_w - n / nav_w) > 1)
        {
            port = true;            // through a teleport line
            break;
        }
        if (!StepOpen(n, m))
        {
            shut = true;
            break;
        }
        if (flags[m] & PF_HURT)
        {
            hurt = true;
        }
    }
    // the furthest of that it can walk to in a straight line
    for (i = end; i >= b->idx; i--)
    {
        if (Walkable(mo->x, mo->y, NodeX(b->path[i]), NodeY(b->path[i]), hurt))
        {
            target = i;
            break;
        }
    }
    // where it is on the route: the nearest point up to there
    bestd = 1e30;
    for (i = b->idx; i <= (target >= 0 ? target : MIN(end, b->idx + 4)); i++)
    {
        d = hypot((NodeX(b->path[i]) - (double) mo->x) / FRACUNIT,
                  (NodeY(b->path[i]) - (double) mo->y) / FRACUNIT);
        if (d <= bestd)
        {
            bestd = d;
            here = i;
        }
    }
    b->idx = here;
    if (target < 0)
    {
        // next to a wall or on an edge: the next point, slowly around it
        target = MIN(b->idx + 1, end);
        if (!b->off_since)
        {
            b->off_since = leveltime;
        }
        else if (leveltime - b->off_since > 2 * TICRATE)
        {
            b->valid = false;       // lost: ask again
            return NAV_NONE;
        }
    }
    else
    {
        b->off_since = 0;
    }

    *x = NodeX(b->path[target]);
    *y = NodeY(b->path[target]);

    if (port && target >= end - 1)
    {
        // on through the line
        const int n = b->path[end];
        int k, t = tele[n];

        for (k = -1; !t && k <= 1; k++)
        {
            t = tele[n + k] ? tele[n + k] : tele[n + k * nav_w];
        }
        if (t)
        {
            const line_t *l = teles[t - 1].line;
            double nx, ny;

            if (TeleportBusy(pn, &teles[t - 1]))
            {
                return NAV_WAIT;
            }
            const double len = hypot(l->dx / 65536.0, l->dy / 65536.0);

            LineDistance(l, mo->x / 65536.0, mo->y / 65536.0, &nx, &ny);
            *x = (fixed_t) ((nx - l->dy / 65536.0 / len * 32) * FRACUNIT);
            *y = (fixed_t) ((ny + l->dx / 65536.0 / len * 32) * FRACUNIT);
        }
        return NAV_MOVE;
    }

    d = hypot((*x - (double) mo->x) / FRACUNIT, (*y - (double) mo->y) / FRACUNIT);

    if (shut && target >= end - 2)
    {
        const line_t *l;

        if (Moving(b->path[end]) || Moving(b->path[end + 1]))
        {
            return d > 12 ? NAV_MOVE : NAV_WAIT;
        }
        l = LineHere(mo, p, b->path[end], b->path[end + 1]);
        if (l != NULL)
        {
            return WorkLine(b, mo, l, b->path[end], x, y);
        }
        if (d <= 12)
        {
            b->valid = false;       // the map changed: ask again
            return NAV_NONE;
        }
        return NAV_MOVE;
    }

    if (target == b->num - 1)
    {
        if (b->action >= 0)
        {
            action_t *a = &actions[b->action];
            const line_t *l = a->line;
            action_t now;

            if (b->action_until == 0)
            {
                b->action_until = leveltime + 4 * TICRATE;
            }
            if (!ActionOf(l->special, &now) || leveltime >= b->action_until)
            {
                if (leveltime >= b->action_until)
                {
                    a->bad_until = leveltime + 40 * TICRATE;
                }
                b->valid = false;
                return NAV_NONE;
            }
            for (i = 0; i < numsectors; i++)
            {
                if (sectors[i].tag == l->tag && sectors[i].specialdata != NULL
                 && !a->manual)
                {
                    b->valid = false;   // it works: on with the route
                    return NAV_NONE;
                }
            }
            if (!a->walk)
            {
                double nx, ny;

                if (LineDistance(l, mo->x / 65536.0, mo->y / 65536.0, &nx, &ny) < 56)
                {
                    return WorkLine(b, mo, l, b->path[b->num - 1], x, y);
                }
                return NAV_MOVE;
            }
            if (d < 20)
            {
                // over the line, to whichever side it is not on
                const double len = hypot(l->dx / 65536.0, l->dy / 65536.0);
                const double s = OnFront(l, mo->x / 65536.0, mo->y / 65536.0) ? 40 : -40;

                *x = l->v1->x + l->dx / 2
                   + (fixed_t) (-l->dy / 65536.0 / len * s * FRACUNIT);
                *y = l->v1->y + l->dy / 2
                   + (fixed_t) (l->dx / 65536.0 / len * s * FRACUNIT);
            }
            return NAV_MOVE;
        }
        if (d < 24)
        {
            // the thing itself is a step further
            *x = b->goal.x;
            *y = b->goal.y;
            if (P_AproxDistance(*x - mo->x, *y - mo->y) < 14 * FRACUNIT
             || b->goal.mo == NULL)
            {
                return NAV_ARRIVED;
            }
        }
    }
    return NAV_MOVE;
}
