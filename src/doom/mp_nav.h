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
//	Finding the way for bots: a grid of the places a player fits,
//	routes over it, and the doors, lifts and switches on the way.
//

#ifndef __MP_NAV__
#define __MP_NAV__

#include "p_local.h"

typedef struct
{
    fixed_t x, y, z;
    mobj_t *mo;         // the item or player, or NULL for a place
    int want;           // how much it is worth; divided by the walk
    int maxwalk;        // not if the walk is longer than this (0: any)
} navgoal_t;

typedef enum
{
    NAV_NONE,           // no route (yet)
    NAV_MOVE,           // go to x, y
    NAV_WAIT,           // stand still: a door or a lift is moving
    NAV_FACE,           // turn to x, y to use a door or a switch
    NAV_USE,            // facing it: press use now
    NAV_ARRIVED         // at the goal
} navresult_t;

// The goals a bot has now (in mp_game.c).
int B_CollectGoals(int playernum, navgoal_t *goals, int max);

// A new level, or another one loaded.
void NAV_Reset(void);

// Search a little further for the bots that asked; once per tic.
void NAV_Ticker(void);

// Ask for a new route; the old one is followed until it is found.
void NAV_Request(int playernum);
boolean NAV_Pending(int playernum);
void NAV_Clear(int playernum);

// What the bot's route leads to; false when it has none.
boolean NAV_Goal(int playernum, navgoal_t *goal);

// The next thing to do on the route.
navresult_t NAV_Follow(int playernum, fixed_t *x, fixed_t *y);

// Can a player walk straight from the mobj to the point?
boolean NAV_CanWalk(const mobj_t *mo, fixed_t x, fixed_t y);

// The way here is blocked by something that is not on the map: go around.
void NAV_Blocked(fixed_t x, fixed_t y);

#endif
