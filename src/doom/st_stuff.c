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
//	Status bar code.
//	Does the face/direction indicator animatin.
//	Does palette indicators as well (red pain/berserk, bright pickup)
//



#include <stdio.h>
#include <ctype.h>

#include "i_swap.h" // [crispy] SHORT()
#include "i_system.h"
#include "i_video.h"
#include "p_mapformat.h"
#include "z_zone.h"
#include "m_argv.h" // [crispy] M_ParmExists()
#include "m_misc.h"
#include "m_random.h"
#include "w_wad.h"

#include "deh_main.h"
#include "deh_misc.h"
#include "doomdef.h"
#include "doomkeys.h"

#include "g_game.h"
#include "a11y.h" // [crispy] A11Y

#include "st_stuff.h"
#include "hu_stuff.h"
#include "mp_game.h"
#include "r_main.h"
#include "st_lib.h"
#include "r_local.h"

#include "p_local.h"
#include "p_inter.h"

#include "am_map.h"
#include "m_cheat.h"

#include "s_sound.h"

// Needs access to LFB.
#include "v_video.h"

// State.
#include "doomstat.h"

// Data.
#include "dstrings.h"
#include "sounds.h"

#include "v_trans.h" // [crispy] colored cheat messages
#include "psx_conv.h" // [Daniel DOOM]
#include "jag_conv.h" // [Daniel DOOM]

extern int screenblocks; // [crispy] for the Crispy HUD
extern boolean inhelpscreens; // [crispy] prevent palette changes

//
// STATUS BAR DATA
//


// Palette indices.
// For damage/bonus red-/gold-shifts
#define STARTREDPALS		1
#define STARTBONUSPALS		9
#define NUMREDPALS			8
#define NUMBONUSPALS		4
// Radiation suit, green shift.
#define RADIATIONPAL		13

// Location of status bar
#define ST_X				0
#define ST_X2				104

#define ST_FX  			143
#define ST_FY  			169

// Number of status faces.
#define ST_NUMPAINFACES		5
#define ST_NUMSTRAIGHTFACES	3
#define ST_NUMTURNFACES		2
#define ST_NUMSPECIALFACES		3

#define ST_FACESTRIDE \
          (ST_NUMSTRAIGHTFACES+ST_NUMTURNFACES+ST_NUMSPECIALFACES)

#define ST_NUMEXTRAFACES		2

#define ST_NUMFACES \
          (ST_FACESTRIDE*ST_NUMPAINFACES+ST_NUMEXTRAFACES)

#define ST_TURNOFFSET		(ST_NUMSTRAIGHTFACES)
#define ST_OUCHOFFSET		(ST_TURNOFFSET + ST_NUMTURNFACES)
#define ST_EVILGRINOFFSET		(ST_OUCHOFFSET + 1)
#define ST_RAMPAGEOFFSET		(ST_EVILGRINOFFSET + 1)
#define ST_GODFACE			(ST_NUMPAINFACES*ST_FACESTRIDE)
#define ST_DEADFACE			(ST_GODFACE+1)

#define ST_FACESX			143
#define ST_FACESY			168

#define ST_EVILGRINCOUNT		(2*TICRATE)
#define ST_STRAIGHTFACECOUNT	(TICRATE/2)
#define ST_TURNCOUNT		(1*TICRATE)
#define ST_OUCHCOUNT		(1*TICRATE)
#define ST_RAMPAGEDELAY		(2*TICRATE)

#define ST_MUCHPAIN			20


// Location and size of statistics,
//  justified according to widget type.
// Problem is, within which space? STbar? Screen?
// Note: this could be read in by a lump.
//       Problem is, is the stuff rendered
//       into a buffer,
//       or into the frame buffer?

// AMMO number pos.
#define ST_AMMOWIDTH		3	
#define ST_AMMOX			(44 - ST_WIDESCREENDELTA)
#define ST_AMMOY			171

// HEALTH number pos.
#define ST_HEALTHWIDTH		3	
#define ST_HEALTHX			(90 - ST_WIDESCREENDELTA)
#define ST_HEALTHY			171

// Weapon pos.
#define ST_ARMSX			(111 - ST_WIDESCREENDELTA)
#define ST_ARMSY			172
#define ST_ARMSBGX			(104 - ST_WIDESCREENDELTA)
#define ST_ARMSBGY			168
#define ST_ARMSXSPACE		12
#define ST_ARMSYSPACE		10

// Frags pos.
#define ST_FRAGSX			(138 - ST_WIDESCREENDELTA)
#define ST_FRAGSY			171	
#define ST_FRAGSWIDTH		2

// ARMOR number pos.
#define ST_ARMORWIDTH		3
#define ST_ARMORX			(221 + ST_WIDESCREENDELTA)
#define ST_ARMORY			171

// Key icon positions.
#define ST_KEY0WIDTH		8
#define ST_KEY0HEIGHT		5
#define ST_KEY0X			(239 + ST_WIDESCREENDELTA)
#define ST_KEY0Y			171
#define ST_KEY1WIDTH		ST_KEY0WIDTH
#define ST_KEY1X			(239 + ST_WIDESCREENDELTA)
#define ST_KEY1Y			181
#define ST_KEY2WIDTH		ST_KEY0WIDTH
#define ST_KEY2X			(239 + ST_WIDESCREENDELTA)
#define ST_KEY2Y			191

// Ammunition counter.
#define ST_AMMO0WIDTH		3
#define ST_AMMO0HEIGHT		6
#define ST_AMMO0X			(288 + ST_WIDESCREENDELTA)
#define ST_AMMO0Y			173
#define ST_AMMO1WIDTH		ST_AMMO0WIDTH
#define ST_AMMO1X			(288 + ST_WIDESCREENDELTA)
#define ST_AMMO1Y			179
#define ST_AMMO2WIDTH		ST_AMMO0WIDTH
#define ST_AMMO2X			(288 + ST_WIDESCREENDELTA)
#define ST_AMMO2Y			191
#define ST_AMMO3WIDTH		ST_AMMO0WIDTH
#define ST_AMMO3X			(288 + ST_WIDESCREENDELTA)
#define ST_AMMO3Y			185

// Indicate maximum ammunition.
// Only needed because backpack exists.
#define ST_MAXAMMO0WIDTH		3
#define ST_MAXAMMO0HEIGHT		5
#define ST_MAXAMMO0X		(314 + ST_WIDESCREENDELTA)
#define ST_MAXAMMO0Y		173
#define ST_MAXAMMO1WIDTH		ST_MAXAMMO0WIDTH
#define ST_MAXAMMO1X		(314 + ST_WIDESCREENDELTA)
#define ST_MAXAMMO1Y		179
#define ST_MAXAMMO2WIDTH		ST_MAXAMMO0WIDTH
#define ST_MAXAMMO2X		(314 + ST_WIDESCREENDELTA)
#define ST_MAXAMMO2Y		191
#define ST_MAXAMMO3WIDTH		ST_MAXAMMO0WIDTH
#define ST_MAXAMMO3X		(314 + ST_WIDESCREENDELTA)
#define ST_MAXAMMO3Y		185

// Dimensions given in characters.
#define ST_MSGWIDTH			52

// graphics are drawn to a backing screen and blitted to the real screen
pixel_t			*st_backing_screen;
	    
// main player in game
static player_t*	plyr; 

// ST_Start() has just been called
static boolean		st_firsttime;

// lump number for PLAYPAL
static int		lu_palette;

// used for making messages go away
static int		st_msgcounter=0;

// whether left-side main status bar is active
static boolean		st_statusbaron;

// [crispy] distinguish classic status bar with background and player face from Crispy HUD
static boolean		st_crispyhud;
static boolean		st_classicstatusbar;
static boolean		st_statusbarface;

// whether status bar chat is active
static boolean		st_chat;

// value of st_chat before message popped up
static boolean		st_oldchat;

// !deathmatch
static boolean		st_notdeathmatch; 

// !deathmatch && st_statusbaron
static boolean		st_armson;

// !deathmatch
static boolean		st_fragson; 

// main bar left
static patch_t*		sbar;

// main bar right, for doom 1.0
static patch_t*		sbarr;

// 0-9, tall numbers
static patch_t*		tallnum[10];

// tall % sign
static patch_t*		tallpercent;

// 0-9, short, yellow (,different!) numbers
static patch_t*		shortnum[10];

// 3 key-cards, 3 skulls
static patch_t*		keys[NUMCARDS+3]; // [crispy] support combined card and skull keys

// face status patches
static patch_t*		faces[ST_NUMFACES];

// face background
static patch_t*		faceback[VANILLAPLAYERS]; // [crispy] killough 3/7/98: make array

 // main bar right
static patch_t*		armsbg;

// weapon ownership patches
static patch_t*		arms[6][2]; 

// ready-weapon widget
static st_number_t	w_ready;

 // in deathmatch only, summary of frags stats
static st_number_t	w_frags;

// health widget
static st_percent_t	w_health;

// arms background
static st_binicon_t	w_armsbg; 


// weapon ownership widgets
static st_multicon_t	w_arms[6];
// [crispy] show SSG availability in the Shotgun slot of the arms widget
static int st_shotguns;

// face status widget
static st_multicon_t	w_faces; 

// keycard widgets
static st_multicon_t	w_keyboxes[3];

// armor widget
static st_percent_t	w_armor;

// ammo widgets
static st_number_t	w_ammo[4];

// max ammo widgets
static st_number_t	w_maxammo[4];

// Press release beta: item count next to the face and the alpha-era lives
// counter (always 3; the beta never changes it).  (widgets at 0x3d678)
static st_number_t	w_betaitems;
static st_number_t	w_betalives; 



 // number of frags so far in deathmatch
static int	st_fragscount;

// used to use appopriately pained face
static int	st_oldhealth = -1;

// used for evil grin
static boolean	oldweaponsowned[NUMWEAPONS]; 

 // count until face changes
static int	st_facecount = 0;

// current face index, used by w_faces
static int	st_faceindex = 0;

// holds key-type for each key box on bar
static int	keyboxes[3]; 
// [crispy] blinking key or skull in the status bar
int		st_keyorskull[3];

// a random number per tick
static int	st_randomnumber;  

cheatseq_t cheat_mus = CHEAT("idmus", 2);
cheatseq_t cheat_god = CHEAT("iddqd", 0);
cheatseq_t cheat_ammo = CHEAT("idkfa", 0);
cheatseq_t cheat_ammonokey = CHEAT("idfa", 0);
cheatseq_t cheat_noclip = CHEAT("idspispopd", 0);
cheatseq_t cheat_commercial_noclip = CHEAT("idclip", 0);

cheatseq_t	cheat_powerup[8] = // [crispy] idbehold0
{
    CHEAT("idbeholdv", 0),
    CHEAT("idbeholds", 0),
    CHEAT("idbeholdi", 0),
    CHEAT("idbeholdr", 0),
    CHEAT("idbeholda", 0),
    CHEAT("idbeholdl", 0),
    CHEAT("idbehold", 0),
    CHEAT("idbehold0", 0), // [crispy] idbehold0
};

cheatseq_t cheat_choppers = CHEAT("idchoppers", 0);
cheatseq_t cheat_clev = CHEAT("idclev", 2);
cheatseq_t cheat_mypos = CHEAT("idmypos", 0);

// [crispy] pseudo cheats to eat up the first digit typed after a cheat expecting two parameters
cheatseq_t cheat_mus1 = CHEAT("idmus", 1);
cheatseq_t cheat_clev1 = CHEAT("idclev", 1);

// [crispy] new cheats
cheatseq_t cheat_weapon = CHEAT("tntweap", 1);
cheatseq_t cheat_massacre = CHEAT("tntem", 0); // [crispy] PrBoom+
cheatseq_t cheat_massacre2 = CHEAT("killem", 0); // [crispy] MBF
cheatseq_t cheat_massacre3 = CHEAT("fhhall", 0); // [crispy] Doom95
cheatseq_t cheat_hom = CHEAT("tnthom", 0);
cheatseq_t cheat_notarget = CHEAT("notarget", 0); // [crispy] PrBoom+
cheatseq_t cheat_notarget2 = CHEAT("fhshh", 0); // [crispy] Doom95
cheatseq_t cheat_spechits = CHEAT("spechits", 0);
cheatseq_t cheat_nomomentum = CHEAT("nomomentum", 0);
cheatseq_t cheat_showfps = CHEAT("showfps", 0);
cheatseq_t cheat_showfps2 = CHEAT("idrate", 0); // [crispy] PrBoom+
cheatseq_t cheat_goobers = CHEAT("goobers", 0);
cheatseq_t cheat_version = CHEAT("version", 0); // [crispy] Russian Doom
cheatseq_t cheat_skill = CHEAT("skill", 0);
cheatseq_t cheat_snow = CHEAT("letitsnow", 0);
static char msg[ST_MSGWIDTH];

// [crispy] restrict cheat usage
static inline int cht_CheckCheatSP (cheatseq_t *cht, char key)
{
	if (!cht_CheckCheat(cht, key))
	{
		return false;
	}
	else
	if (!crispy->singleplayer)
	{
		plyr->message = "Cheater!";
		return false;
	}
	return true;
}

//
// STATUS BAR CODE
//
void ST_Stop(void);

// [Daniel DOOM] the colour behind the face
static void ST_drawFaceBack (int y)
{
    const int c = MP_ColorIndex(displayplayer);

    if (c < VANILLAPLAYERS)
    {
	V_DrawPatch(ST_FX, y, faceback[c]);
	return;
    }
    dp_translation = translationtables + 256 * (c - 1);
    V_DrawPatch(ST_FX, y, faceback[0]);
    dp_translation = NULL;
}


void ST_refreshBackground(boolean force)
{

    if (st_classicstatusbar || force)
    {
        V_UseBuffer(st_backing_screen);

	// [crispy] this is our own local copy of R_FillBackScreen() to
	// fill the entire background of st_backing_screen with the bezel pattern,
	// so it appears to the left and right of the status bar in widescreen mode
	if ((LORESX(SCREENWIDTH)) != ST_WIDTH)
	{
		byte *src;
		pixel_t *dest;
		const char *name = (gamemode == commercial) ? DEH_String("GRNROCK") : DEH_String("FLOOR7_2");

		src = (byte *) R_BorderFlat(name); // [Daniel DOOM]
		dest = st_backing_screen;

		// [crispy] use unified flat filling function
		V_FillFlat(SCREENHEIGHT-(HIRES(ST_HEIGHT)), SCREENHEIGHT, 0, SCREENWIDTH, src, dest);

		// [crispy] preserve bezel bottom edge
		if (scaledviewwidth == SCREENWIDTH)
		{
			int x;
			patch_t *const patch = W_CacheLumpName(DEH_String("brdr_b"), PU_CACHE);

			for (x = 0; x < WIDESCREENDELTA; x += 8)
			{
				V_DrawPatch(x - WIDESCREENDELTA, 0, patch);
				V_DrawPatch(ORIGWIDTH + WIDESCREENDELTA - x - 8, 0, patch);
			}
		}
	}

	// [crispy] center unity rerelease wide status bar
	if (SHORT(sbar->width) > ORIGWIDTH && SHORT(sbar->leftoffset) == 0)
	{
	    V_DrawPatch(ST_X + (ORIGWIDTH - SHORT(sbar->width)) / 2, 0, sbar);
	}
	else
	{
	    V_DrawPatch(ST_X, 0, sbar);
	}

	// draw right side of bar if needed (Doom 1.0)
	if (sbarr)
	    V_DrawPatch(ST_ARMSBGX, 0, sbarr);

	// [crispy] back up arms widget background
	if (!deathmatch && !gamebeta)
	    V_DrawPatch(ST_ARMSBGX, 0, armsbg);

	// [crispy] killough 3/7/98: make face background change with displayplayer
	if (netgame && !gamebeta)
	    ST_drawFaceBack(0);

        V_RestoreBuffer();

	// [crispy] copy entire SCREENWIDTH, to preserve the pattern
	// to the left and right of the status bar in widescreen mode
	if (!force)
	{
	    V_CopyRect(ST_X, 0, st_backing_screen, LORESX(SCREENWIDTH), ST_HEIGHT, ST_X, ST_Y);
	}
	else if (WIDESCREENDELTA > 0 && !st_firsttime)
	{
	    V_CopyRect(0, 0, st_backing_screen, WIDESCREENDELTA, ST_HEIGHT, 0, ST_Y);
	    V_CopyRect(ORIGWIDTH + WIDESCREENDELTA, 0, st_backing_screen, WIDESCREENDELTA, ST_HEIGHT, ORIGWIDTH + WIDESCREENDELTA, ST_Y);
	}
    }

}

// [crispy] adapted from boom202s/M_CHEAT.C:467-498
static int ST_cheat_massacre()
{
    int killcount = 0;
    thinker_t *th;
    extern int numbraintargets;
    extern void A_PainDie(mobj_t *);

    for (th = thinkercap.next; th != &thinkercap; th = th->next)
    {
	if (th->function.acp1 == (actionf_p1)P_MobjThinker)
	{
	    mobj_t *mo = (mobj_t *)th;

	    if (mo->flags & MF_COUNTKILL || mo->type == MT_SKULL)
	    {
		if (mo->health > 0)
		{
		    P_DamageMobj(mo, NULL, NULL, 10000);
		    killcount++;
		}
		if (mo->type == MT_PAIN)
		{
		    A_PainDie(mo);
		    P_SetMobjState(mo, S_PAIN_DIE6);
		}
	    }
	}
    }

    // [crispy] disable brain spitters
    numbraintargets = -1;

    return killcount;
}

// [crispy] trigger all special lines available on the map
static int ST_cheat_spechits()
{
    int i, speciallines = 0;
    boolean origcards[NUMCARDS];
    line_t dummy;

    // [crispy] temporarily give all keys
    for (i = 0; i < NUMCARDS; i++)
    {
	origcards[i] = plyr->cards[i];
	plyr->cards[i] = true;
    }

    for (i = 0; i < numlines; i++)
    {
	if (lines[i].special)
	{
	    // [crispy] do not trigger level exit switches/lines or teleporters
	    if (lines[i].special == 11 || lines[i].special == 51 ||
	        lines[i].special == 52 || lines[i].special == 124 ||
	        lines[i].special == 39 || lines[i].special == 97)
	    {
	        continue;
	    }

	    // [crispy] special without tag --> DR linedef type
	    // do not change door direction if it is already moving
	    if (lines[i].tag == 0 &&
	        lines[i].sidenum[1] != NO_INDEX &&
	        sides[lines[i].sidenum[1]].sector->specialdata)
	    {
	        continue;
	    }

	    P_CrossSpecialLine(i, 0, plyr->mo);
	    P_ShootSpecialLine(plyr->mo, &lines[i]);
	    P_UseSpecialLine(plyr->mo, &lines[i], 0);

	    speciallines++;
	}
    }

    for (i = 0; i < NUMCARDS; i++)
    {
	plyr->cards[i] = origcards[i];
    }

    // [crispy] trigger tag 666/667 events
    dummy.tag = 666;
    if (gamemode == commercial)
    {
	if (P_CheckMapTag666())
	{
	    // Mancubi
	    speciallines += EV_DoFloor(&dummy, lowerFloorToLowest);

	    // Arachnotrons
	    dummy.tag = 667;
	    speciallines += EV_DoFloor(&dummy, raiseToTexture);
	    dummy.tag = 666;
	}
    }
    else
    {
	if (gameepisode == 1)
	    // Barons of Hell
	    speciallines += EV_DoFloor(&dummy, lowerFloorToLowest);
	else
	if (gameepisode == 4)
	{
	     if (gamemap == 6)
		// Cyberdemons
		speciallines += EV_DoDoor(&dummy, vld_blazeOpen);
	    else
	    if (gamemap == 8)
		// Spider Masterminds
		speciallines += EV_DoFloor(&dummy, lowerFloorToLowest);
	}
    }
    // Keens (no matter which level they are on)
    // this call will be ignored if the tagged sector is already moving
    // so actions triggered in the condition above will have precedence
    speciallines += EV_DoDoor(&dummy, vld_open);

    return (speciallines);
}

// [crispy] only give available weapons
static boolean WeaponAvailable (int w)
{
	if (w < 0 || w >= NUMWEAPONS)
	    return false;

	if (w == wp_supershotgun && !crispy->havessg)
	    return false;

	if ((w == wp_bfg || w == wp_plasma) && gamemode == shareware)
	    return false;

	return true;
}

// [crispy] give or take backpack
static void GiveBackpack (boolean give)
{
	int i;

	if (give && !plyr->backpack)
	{
		for (i = 0; i < NUMAMMO; i++)
		{
			plyr->maxammo[i] *= 2;
		}
		plyr->backpack = true;
	}
	else
	if (!give && plyr->backpack)
	{
		for (i = 0; i < NUMAMMO; i++)
		{
			plyr->maxammo[i] /= 2;
		}
		plyr->backpack = false;
	}
}

// Respond to keyboard input events,
//  intercept cheats.
boolean
ST_Responder (event_t* ev)
{
  int		i;
    
  // Filter automap on/off.
  if (ev->type == ev_keyup
      && ((ev->data1 & 0xffff0000) == AM_MSGHEADER))
  {
    switch(ev->data1)
    {
      case AM_MSGENTERED:
	st_firsttime = true;
	break;
	
      case AM_MSGEXITED:
	//	fprintf(stderr, "AM exited\n");
	break;
    }
  }

  // if a user keypress...
  else if (ev->type == ev_keydown)
  {
    if (!netgame && gameskill != sk_nightmare)
    {
      // 'dqd' cheat for toggleable god mode
      if (cht_CheckCheatSP(&cheat_god, ev->data2))
      {
	// [crispy] dead players are first respawned at the current position
	mapthing_t mt = {0};
	if (plyr->playerstate == PST_DEAD)
	{
	    signed int an;
	    extern void P_SpawnPlayer (mapthing_t* mthing);

	    mt.x = plyr->mo->x >> FRACBITS;
	    mt.y = plyr->mo->y >> FRACBITS;
	    mt.angle = (plyr->mo->angle + ANG45/2)*(uint64_t)45/ANG45;
	    mt.type = consoleplayer + 1;
	    P_SpawnPlayer(&mt);

	    // [crispy] spawn a teleport fog
	    an = plyr->mo->angle >> ANGLETOFINESHIFT;
	    P_SpawnMobj(plyr->mo->x+20*finecosine[an], plyr->mo->y+20*finesine[an], plyr->mo->z, MT_TFOG);
	    S_StartSound(plyr, sfx_slop);

	    // Fix reviving as "zombie" if god mode was already enabled
	    if (plyr->mo)
	        plyr->mo->health = deh_god_mode_health;
	    plyr->health = deh_god_mode_health;
	}

	plyr->cheats ^= CF_GODMODE;
	if (plyr->cheats & CF_GODMODE)
	{
	  if (plyr->mo)
	    plyr->mo->health = deh_god_mode_health;
	  
	  plyr->health = deh_god_mode_health;
	  plyr->message = DEH_String(STSTR_DQDON);
	}
	else 
	  plyr->message = DEH_String(STSTR_DQDOFF);

	// [crispy] eat key press when respawning
	if (mt.type)
	    return true;
      }
      // 'fa' cheat for killer fucking arsenal
      else if (cht_CheckCheatSP(&cheat_ammonokey, ev->data2))
      {
	plyr->armorpoints = deh_idfa_armor;
	plyr->armortype = deh_idfa_armor_class;
	
	// [crispy] give backpack
	GiveBackpack(true);

	for (i=0;i<NUMWEAPONS;i++)
	 if (WeaponAvailable(i)) // [crispy] only give available weapons
	  plyr->weaponowned[i] = true;
	
	for (i=0;i<NUMAMMO;i++)
	  plyr->ammo[i] = plyr->maxammo[i];
	
	// [crispy] trigger evil grin now
	plyr->bonuscount += 2;

	plyr->message = DEH_String(STSTR_FAADDED);
      }
      // 'kfa' cheat for key full ammo
      else if (cht_CheckCheatSP(&cheat_ammo, ev->data2))
      {
	plyr->armorpoints = deh_idkfa_armor;
	plyr->armortype = deh_idkfa_armor_class;
	
	// [crispy] give backpack
	GiveBackpack(true);

	for (i=0;i<NUMWEAPONS;i++)
	 if (WeaponAvailable(i)) // [crispy] only give available weapons
	  plyr->weaponowned[i] = true;
	
	for (i=0;i<NUMAMMO;i++)
	  plyr->ammo[i] = plyr->maxammo[i];
	
	for (i=0;i<NUMCARDS;i++)
	  plyr->cards[i] = true;
	
	// [crispy] trigger evil grin now
	plyr->bonuscount += 2;

	plyr->message = DEH_String(STSTR_KFAADDED);
      }
      // 'mus' cheat for changing music
      else if (cht_CheckCheat(&cheat_mus, ev->data2))
      {
	
	char	buf[3];
	int		musnum;
	
	plyr->message = DEH_String(STSTR_MUS);
	cht_GetParam(&cheat_mus, buf);

        // Note: The original v1.9 had a bug that tried to play back
        // the Doom II music regardless of gamemode.  This was fixed
        // in the Ultimate Doom executable so that it would work for
        // the Doom 1 music as well.

	// [crispy] restart current music if IDMUS00 is entered
	if (buf[0] == '0' && buf[1] == '0')
	{
	  S_ChangeMusic(0, 2);
	  // [crispy] eat key press, i.e. don't change weapon upon music change
	  return true;
	}
	else
	// [JN] Fixed: using a proper IDMUS selection for shareware
	// and registered game versions.
	if (gamemode == commercial /* || gameversion < exe_ultimate */ )
	{
	  musnum = mus_runnin + (buf[0]-'0')*10 + buf[1]-'0' - 1;
	  
	  /*
	  if (((buf[0]-'0')*10 + buf[1]-'0') > 35
       && gameversion >= exe_doom_1_8)
	  */
	  // [crispy] prevent crash with IDMUS00
	  if (musnum < mus_runnin || musnum >= mus_cdttl)
	    plyr->message = DEH_String(STSTR_NOMUS);
	  else
	  {
	    S_ChangeMusic(musnum, 1);
	    // [crispy] eat key press, i.e. don't change weapon upon music change
	    return true;
	  }
	}
	else
	{
	  musnum = mus_e1m1 + (buf[0]-'1')*9 + (buf[1]-'1');
	  
	  /*
	  if (((buf[0]-'1')*9 + buf[1]-'1') > 31)
	  */
	  // [crispy] prevent crash with IDMUS0x or IDMUSx0
	  if (musnum < mus_e1m1 || musnum >= mus_runnin ||
	      // [crispy] support dedicated music tracks for the 4th episode
	      S_music[musnum].lumpnum == -1)
	    plyr->message = DEH_String(STSTR_NOMUS);
	  else
	  {
	    S_ChangeMusic(musnum, 1);
	    // [crispy] eat key press, i.e. don't change weapon upon music change
	    return true;
	  }
	}
      }
      // [crispy] eat up the first digit typed after a cheat expecting two parameters
      else if (cht_CheckCheat(&cheat_mus1, ev->data2))
      {
	char buf[2];

	cht_GetParam(&cheat_mus1, buf);

	return isdigit(buf[0]);
      }
      // [crispy] allow both idspispopd and idclip cheats in all gamemissions
      else if ( ( /* logical_gamemission == doom
                 && */ cht_CheckCheatSP(&cheat_noclip, ev->data2))
             || ( /* logical_gamemission != doom
                 && */ cht_CheckCheatSP(&cheat_commercial_noclip,ev->data2)))
      {	
        // Noclip cheat.
        // For Doom 1, use the idspipsopd cheat; for all others, use
        // idclip

	plyr->cheats ^= CF_NOCLIP;
	
	if (plyr->cheats & CF_NOCLIP)
	  plyr->message = DEH_String(STSTR_NCON);
	else
	  plyr->message = DEH_String(STSTR_NCOFF);
      }
      // 'behold?' power-up cheats
      for (i=0;i<6;i++)
      {
	if (i < 4 ? cht_CheckCheatSP(&cheat_powerup[i], ev->data2) : cht_CheckCheat(&cheat_powerup[i], ev->data2))
	{
	  if (!plyr->powers[i])
	    P_GivePower( plyr, i);
	  else if (i!=pw_strength && i!=pw_allmap) // [crispy] disable full Automap
	    plyr->powers[i] = 1;
	  else
	    plyr->powers[i] = 0;
	  
	  plyr->message = DEH_String(STSTR_BEHOLDX);
	}
      }
      // [crispy] idbehold0
      if (cht_CheckCheatSP(&cheat_powerup[7], ev->data2))
      {
	memset(plyr->powers, 0, sizeof(plyr->powers));
	plyr->mo->flags &= ~MF_SHADOW; // [crispy] cancel invisibility
	plyr->message = DEH_String(STSTR_BEHOLDX);
      }
      
      // 'behold' power-up menu
      if (cht_CheckCheat(&cheat_powerup[6], ev->data2))
      {
	plyr->message = DEH_String(STSTR_BEHOLD);
      }
      // 'choppers' invulnerability & chainsaw
      else if (cht_CheckCheatSP(&cheat_choppers, ev->data2))
      {
	plyr->weaponowned[wp_chainsaw] = true;
	plyr->powers[pw_invulnerability] = true;
	plyr->message = DEH_String(STSTR_CHOPPERS);
      }
      // 'mypos' for player position
      else if (cht_CheckCheat(&cheat_mypos, ev->data2))
      {
/*
        static char buf[ST_MSGWIDTH];
        M_snprintf(buf, sizeof(buf), "ang=0x%x;x,y=(0x%x,0x%x)",
                   players[consoleplayer].mo->angle,
                   players[consoleplayer].mo->x,
                   players[consoleplayer].mo->y);
        plyr->message = buf;
*/
        // [crispy] extra high precision IDMYPOS variant, updates for 10 seconds
        plyr->powers[pw_mapcoords] = 10*TICRATE;
      }

// [crispy] now follow "critical" Crispy Doom specific cheats

      // [crispy] implement Boom's "tntem" cheat
      else if (cht_CheckCheatSP(&cheat_massacre, ev->data2) ||
               cht_CheckCheatSP(&cheat_massacre2, ev->data2) ||
               cht_CheckCheatSP(&cheat_massacre3, ev->data2))
      {
	int killcount = ST_cheat_massacre();
	const char *const monster = (gameversion == exe_chex) ? "Flemoid" : "Monster";
	const char *const killed = (gameversion == exe_chex) ? "returned" : "killed";

	M_snprintf(msg, sizeof(msg), "%s%d %s%s%s %s",
	           crstr[CR_GOLD],
	           killcount, crstr[CR_NONE], monster, (killcount == 1) ? "" : "s", killed);
	plyr->message = msg;
      }
      // [crispy] implement Crispy Doom's "spechits" cheat
      else if (cht_CheckCheatSP(&cheat_spechits, ev->data2))
      {
	int triggeredlines = ST_cheat_spechits();

	M_snprintf(msg, sizeof(msg), "%s%d %sSpecial Line%s Triggered",
	           crstr[CR_GOLD],
	           triggeredlines, crstr[CR_NONE], (triggeredlines == 1) ? "" : "s");
	plyr->message = msg;
      }
      // [crispy] implement PrBoom+'s "notarget" cheat
      else if (cht_CheckCheatSP(&cheat_notarget, ev->data2) ||
               cht_CheckCheatSP(&cheat_notarget2, ev->data2))
      {
	plyr->cheats ^= CF_NOTARGET;

	if (plyr->cheats & CF_NOTARGET)
	{
		int i;
		thinker_t *th;

		// [crispy] let mobjs forget their target and tracer
		for (th = thinkercap.next; th != &thinkercap; th = th->next)
		{
			if (th->function.acp1 == (actionf_p1)P_MobjThinker)
			{
				mobj_t *const mo = (mobj_t *)th;

				if (mo->target && mo->target->player)
				{
					mo->target = NULL;
				}

				if (mo->tracer && mo->tracer->player)
				{
					mo->tracer = NULL;
				}
			}
		}
		// [crispy] let sectors forget their soundtarget
		for (i = 0; i < numsectors; i++)
		{
			sector_t *const sector = &sectors[i];

			sector->soundtarget = NULL;
		}
	}

	M_snprintf(msg, sizeof(msg), "Notarget Mode %s%s",
	           crstr[CR_GREEN],
	           (plyr->cheats & CF_NOTARGET) ? "ON" : "OFF");
	plyr->message = msg;
      }
      // [crispy] implement "nomomentum" cheat, ne debug aid -- pretty useless, though
      else if (cht_CheckCheatSP(&cheat_nomomentum, ev->data2))
      {
	plyr->cheats ^= CF_NOMOMENTUM;

	M_snprintf(msg, sizeof(msg), "Nomomentum Mode %s%s",
	           crstr[CR_GREEN],
	           (plyr->cheats & CF_NOMOMENTUM) ? "ON" : "OFF");
	plyr->message = msg;
      }
      // [crispy] implement Crispy Doom's "goobers" cheat, ne easter egg
      else if (cht_CheckCheatSP(&cheat_goobers, ev->data2))
      {
	extern void EV_DoGoobers (void);

	EV_DoGoobers();

	R_SetGoobers(true);

	M_snprintf(msg, sizeof(msg), "Get Psyched!");
	plyr->message = msg;
      }
      // [crispy] implement Boom's "tntweap?" weapon cheats
      else if (cht_CheckCheatSP(&cheat_weapon, ev->data2))
      {
	char		buf[2];
	int		w;

	cht_GetParam(&cheat_weapon, buf);
	w = *buf - '1';

	// [crispy] TNTWEAP0 takes away all weapons and ammo except for the pistol and 50 bullets
	if (w == -1)
	{
	    GiveBackpack(false);
	    plyr->powers[pw_strength] = 0;

	    for (i = 0; i < NUMWEAPONS; i++)
	    {
		oldweaponsowned[i] = plyr->weaponowned[i] = false;
	    }
	    oldweaponsowned[wp_fist] = plyr->weaponowned[wp_fist] = true;
	    oldweaponsowned[wp_pistol] = plyr->weaponowned[wp_pistol] = true;

	    for (i = 0; i < NUMAMMO; i++)
	    {
		plyr->ammo[i] = 0;
	    }
	    plyr->ammo[am_clip] = deh_initial_bullets;

	    if (plyr->readyweapon > wp_pistol)
	    {
		plyr->pendingweapon = wp_pistol;
	    }

	    plyr->message = "All weapons removed!";

	    return true;
	}

	// [crispy] only give available weapons
	if (!WeaponAvailable(w))
	    return false;

	// make '1' apply beserker strength toggle
	if (w == wp_fist)
	{
	    if (!plyr->powers[pw_strength])
	    {
		P_GivePower(plyr, pw_strength);
		S_StartSound(NULL, sfx_getpow);
		plyr->message = DEH_String(GOTBERSERK);
	    }
	    else
	    {
		plyr->powers[pw_strength] = 0;
		plyr->message = DEH_String(STSTR_BEHOLDX);
	    }
	}
	else
	{
	    if (!plyr->weaponowned[w])
	    {
		extern boolean P_GiveWeapon (player_t* player, weapontype_t weapon, boolean dropped);
		extern const char *const WeaponPickupMessages[NUMWEAPONS];

		P_GiveWeapon(plyr, w, false);
		S_StartSound(NULL, sfx_wpnup);

		if (w > 1)
		{
		    plyr->message = DEH_String(WeaponPickupMessages[w]);
		}

		// [crispy] trigger evil grin now
		plyr->bonuscount += 2;
	    }
	    else
	    {
		// [crispy] no reason for evil grin
		oldweaponsowned[w] = plyr->weaponowned[w] = false;

		// [crispy] removed current weapon, select another one
		if (w == plyr->readyweapon)
		{
		    extern boolean P_CheckAmmo (player_t* player);

		    P_CheckAmmo(plyr);
		}
	    }
	}

	if (!plyr->message)
	{
	    M_snprintf(msg, sizeof(msg), "Weapon %s%d%s %s",
	               crstr[CR_GOLD], w + 1, crstr[CR_NONE],
	               plyr->weaponowned[w] ? "added" : "removed");
	    plyr->message = msg;
	}
      }
    }

// [crispy] now follow "harmless" Crispy Doom specific cheats

    // [crispy] implement Crispy Doom's "showfps" cheat, ne debug aid
    if (cht_CheckCheat(&cheat_showfps, ev->data2) ||
             cht_CheckCheat(&cheat_showfps2, ev->data2))
    {
	plyr->powers[pw_showfps] ^= 1;
    }
    // [crispy] implement Boom's "tnthom" cheat
    else if (cht_CheckCheat(&cheat_hom, ev->data2))
    {
	crispy->flashinghom = !crispy->flashinghom;

	M_snprintf(msg, sizeof(msg), "HOM Detection %s%s",
	           crstr[CR_GREEN],
	           (crispy->flashinghom) ? "ON" : "OFF");
	plyr->message = msg;
    }
    // [crispy] Show engine version, build date and SDL version
    else if (cht_CheckCheat(&cheat_version, ev->data2))
    {
#ifndef BUILD_DATE
#define BUILD_DATE __DATE__
#endif
      M_snprintf(msg, sizeof(msg), "%s (%s) x%ld SDL%s",
                 PACKAGE_STRING,
                 BUILD_DATE,
                 (long) sizeof(void *) * CHAR_BIT,
                 crispy->sdlversion);
#undef BUILD_DATE
      plyr->message = msg;
      fprintf(stderr, "%s\n", msg);
    }
    // [crispy] Show skill level
    else if (cht_CheckCheat(&cheat_skill, ev->data2))
    {
      extern const char *skilltable[];

      M_snprintf(msg, sizeof(msg), "Skill: %s",
                 skilltable[BETWEEN(0,5,(int) gameskill+1)]);
      plyr->message = msg;
    }
    // [crispy] snow
    else if (cht_CheckCheat(&cheat_snow, ev->data2))
    {
      crispy->snowflakes = !crispy->snowflakes;
    }
    
    // 'clev' change-level cheat
    if (!netgame && cht_CheckCheat(&cheat_clev, ev->data2) && !menuactive) // [crispy] prevent only half the screen being updated
    {
      char		buf[3];
      int		epsd;
      int		map;
      
      cht_GetParam(&cheat_clev, buf);
      
      if (gamemode == commercial)
      {
	if (gamemission == pack_master)
	    epsd = 3;
	else
	if (gamemission == pack_nerve)
	    epsd = 2;
	else
	epsd = 0;
	map = (buf[0] - '0')*10 + buf[1] - '0';
      }
      else
      {
	epsd = buf[0] - '0';
	map = buf[1] - '0';

        // Chex.exe always warps to episode 1.

        if (gameversion == exe_chex)
        {
            if (epsd > 1)
            {
                epsd = 1;
            }
            if (map > 5)
            {
                map = 5;
            }
        }
      }

  // [crispy] only fix episode/map if it doesn't exist
  if (P_GetNumForMap(epsd, map, false) < 0)
  {
      // Catch invalid maps.
      if (gamemode != commercial)
      {
          // [crispy] allow IDCLEV0x to work in Doom 1
          if (epsd == 0)
          {
              epsd = gameepisode;
          }
          if (epsd < 1)
          {
              return false;
          }
          if (epsd > 4)
          {
              // [crispy] Sigil
              if (!(crispy->haved1e5 && epsd == 5) &&
                  !(crispy->haved1e6 && epsd == 6))
              return false;
          }
          if (epsd == 4 && gameversion < exe_ultimate)
          {
              return false;
          }
          // [crispy] IDCLEV00 restarts current map
          if ((map == 0) && (buf[0] - '0' == 0))
          {
              map = gamemap;
          }
          // [crispy] support E1M10 "Sewers"
          if ((map == 0 || map > 9) && crispy->havee1m10 && epsd == 1)
          {
              map = 10;
          }
          if (map < 1)
          {
              return false;
          }
          if (map > 9)
          {
              // [crispy] support E1M10 "Sewers"
              if (!(crispy->havee1m10 && epsd == 1 && map == 10))
              return false;
          }
      }
      else
      {
          // [crispy] IDCLEV00 restarts current map
          if ((map == 0) && (buf[0] - '0' == 0))
          {
              map = gamemap;
          }
          if (map < 1)
          {
              return false;
          }
          if (map > (psxmode ? PSX_NUMMAPS : 40))
          {
              return false;
          }
          if (map > 9 && gamemission == pack_nerve)
          {
              return false;
          }
          if (map > 21 && gamemission == pack_master)
          {
              return false;
          }
      }
  }

      // [crispy] prevent idclev to nonexistent levels exiting the game
      if (P_GetNumForMap(epsd, map, false) >= 0)
      {
      // So be it.
      plyr->message = DEH_String(STSTR_CLEV);
      // [crisp] allow IDCLEV during demo playback and warp to the requested map
      if (demoplayback)
      {
          crispy->demowarp = map;
          nodrawers = true;
          singletics = true;

          if (map <= gamemap)
          {
              G_DoPlayDemo();
          }

           return true;
      }
      else
      G_DeferedInitNew(gameskill, epsd, map);
      // [crispy] eat key press, i.e. don't change weapon upon level change
      return true;
      }
    }
    // [crispy] eat up the first digit typed after a cheat expecting two parameters
    else if (!netgame && cht_CheckCheat(&cheat_clev1, ev->data2) && !menuactive)
    {
	char buf[2];

	cht_GetParam(&cheat_clev1, buf);

	return isdigit(buf[0]);
    }
  }
  return false;
}



int ST_calcPainOffset(void)
{
    int		health;
    static int	lastcalc;
    static int	oldhealth = -1;
    
    health = plyr->health > 100 ? 100 : plyr->health;

    if (health != oldhealth)
    {
	lastcalc = ST_FACESTRIDE * (((100 - health) * ST_NUMPAINFACES) / 101);
	oldhealth = health;
    }
    return lastcalc;
}


//
// This is a not-very-pretty routine which handles
//  the face states and their timing.
// the precedence of expressions is:
//  dead > evil grin > turned head > straight ahead
//
// [crispy] fix status bar face hysteresis
static int faceindex;
void ST_updateFaceWidget(void)
{
    int		i;
    angle_t	badguyangle;
    angle_t	diffang;
    static int	lastattackdown = -1;
    static int	priority = 0;
    boolean	doevilgrin;

    // [crispy] fix status bar face hysteresis
    int		painoffset;
    // [crispy] no evil grin or rampage face in god mode
    const boolean invul = (plyr->cheats & CF_GODMODE) || plyr->powers[pw_invulnerability];

    painoffset = ST_calcPainOffset();

    if (priority < 10)
    {
	// dead
	if (!plyr->health)
	{
	    priority = 9;
	    painoffset = 0;
	    faceindex = ST_DEADFACE;
	    st_facecount = 1;
	}
    }

    if (priority < 9)
    {
	if (plyr->bonuscount)
	{
	    // picking up bonus
	    doevilgrin = false;

	    for (i=0;i<NUMWEAPONS;i++)
	    {
		if (oldweaponsowned[i] != plyr->weaponowned[i])
		{
		    doevilgrin = true;
		    oldweaponsowned[i] = plyr->weaponowned[i];
		}
	    }
	    // [crispy] no evil grin in god mode
	    if (doevilgrin && !invul)
	    {
		// evil grin if just picked up weapon
		priority = 8;
		st_facecount = ST_EVILGRINCOUNT;
		faceindex = ST_EVILGRINOFFSET;
	    }
	}

    }
  
    if (priority < 8)
    {
	if (plyr->damagecount
	    && plyr->attacker
	    && plyr->attacker != plyr->mo)
	{
	    // being attacked
	    priority = 7;
	    
	    // [crispy] show "Ouch Face" as intended
	    if (st_oldhealth - plyr->health > ST_MUCHPAIN)
	    {
		// [crispy] raise "Ouch Face" priority
		priority = 8;
		st_facecount = ST_TURNCOUNT;
		faceindex = ST_OUCHOFFSET;
	    }
	    else
	    {
		badguyangle = R_PointToAngle2(plyr->mo->x,
					      plyr->mo->y,
					      plyr->attacker->x,
					      plyr->attacker->y);
		
		if (badguyangle > plyr->mo->angle)
		{
		    // whether right or left
		    diffang = badguyangle - plyr->mo->angle;
		    i = diffang > ANG180; 
		}
		else
		{
		    // whether left or right
		    diffang = plyr->mo->angle - badguyangle;
		    i = diffang <= ANG180; 
		} // confusing, aint it?

		
		st_facecount = ST_TURNCOUNT;
		
		if (diffang < ANG45)
		{
		    // head-on    
		    faceindex = ST_RAMPAGEOFFSET;
		}
		else if (i)
		{
		    // turn face right
		    faceindex = ST_TURNOFFSET;
		}
		else
		{
		    // turn face left
		    faceindex = ST_TURNOFFSET+1;
		}
	    }
	}
    }
  
    if (priority < 7)
    {
	// getting hurt because of your own damn stupidity
	if (plyr->damagecount)
	{
	    // [crispy] show "Ouch Face" as intended
	    if (st_oldhealth - plyr->health > ST_MUCHPAIN)
	    {
		priority = 7;
		st_facecount = ST_TURNCOUNT;
		faceindex = ST_OUCHOFFSET;
	    }
	    else
	    {
		priority = 6;
		st_facecount = ST_TURNCOUNT;
		faceindex = ST_RAMPAGEOFFSET;
	    }

	}

    }
  
    if (priority < 6)
    {
	// rapid firing
	if (plyr->attackdown)
	{
	    if (lastattackdown==-1)
		lastattackdown = ST_RAMPAGEDELAY;
	    // [crispy] no rampage face in god mode
	    else if (!--lastattackdown && !invul)
	    {
		priority = 5;
		faceindex = ST_RAMPAGEOFFSET;
		st_facecount = 1;
		lastattackdown = 1;
	    }
	}
	else
	    lastattackdown = -1;

    }
  
    if (priority < 5)
    {
	// invulnerability
	if (invul)
	{
	    priority = 4;

	    painoffset = 0;
	    faceindex = ST_GODFACE;
	    st_facecount = 1;

	}

    }

    // look left or look right if the facecount has timed out
    if (!st_facecount)
    {
	faceindex = st_randomnumber % 3;
	st_facecount = ST_STRAIGHTFACECOUNT;
	priority = 0;
    }

    st_facecount--;

    // [crispy] fix status bar face hysteresis
    st_faceindex = painoffset + faceindex;
}

// [crispy] moved so ST_createWidgets can also access it
static int	largeammo = 1994; // means "n/a"

void ST_updateWidgets(void)
{
    int		i;

    // must redirect the pointer if the ready weapon has changed.
    //  if (w_ready.data != plyr->readyweapon)
    //  {
    if (weaponinfo[plyr->readyweapon].ammo == am_noammo)
	w_ready.num = &largeammo;
    else
	w_ready.num = &plyr->ammo[weaponinfo[plyr->readyweapon].ammo];
    //{
    // static int tic=0;
    // static int dir=-1;
    // if (!(tic&15))
    //   plyr->ammo[weaponinfo[plyr->readyweapon].ammo]+=dir;
    // if (plyr->ammo[weaponinfo[plyr->readyweapon].ammo] == -100)
    //   dir = 1;
    // tic++;
    // }
    w_ready.data = plyr->readyweapon;

    // if (*w_ready.on)
    //  STlib_updateNum(&w_ready, true);
    // refresh weapon change
    //  }

    // update keycard multiple widgets
    for (i=0;i<3;i++)
    {
	keyboxes[i] = plyr->cards[i] ? i : -1;

	if (plyr->cards[i+3] && !gamebeta)
	    keyboxes[i] = (keyboxes[i] == -1) ? i+3 : i+6; // [crispy] support combined card and skull keys

	// [crispy] blinking key or skull in the status bar
	if (plyr->tryopen[i])
	{
#if defined(CRISPY_KEYBLINK_WITH_SOUND)
		if (!(plyr->tryopen[i] & (2*KEYBLINKMASK-1)))
		{
			S_StartSound(NULL, sfx_itemup);
		}
#endif
#if defined(CRISPY_KEYBLINK_IN_CLASSIC_HUD)
		if (st_classicstatusbar && !(plyr->tryopen[i] & (KEYBLINKMASK-1)))
		{
			st_firsttime = true;
		}
#endif
		plyr->tryopen[i]--;
#if !defined(CRISPY_KEYBLINK_IN_CLASSIC_HUD)
		if (st_crispyhud)
#endif
		{
			keyboxes[i] = (plyr->tryopen[i] & KEYBLINKMASK) ? i + st_keyorskull[i] : -1;
		}

		if (!plyr->tryopen[i])
		{
			w_keyboxes[i].oldinum = -1;
		}
	}
    }

    // refresh everything if this is him coming back to life
    ST_updateFaceWidget();

    // used by the w_armsbg widget
    st_notdeathmatch = !deathmatch;
    
    // used by w_arms[] widgets
    st_armson = st_statusbaron && !deathmatch; 

    // used by w_frags widget
    st_fragson = deathmatch && st_statusbaron; 
    st_fragscount = 0;

    for (i=0 ; i<MAXPLAYERS ; i++)
    {
	if (i != displayplayer)
	    st_fragscount += plyr->frags[i];
	else
	    st_fragscount -= plyr->frags[i];
    }

    // get rid of chat window if up because of message
    if (!--st_msgcounter)
	st_chat = st_oldchat;

}

static int st_widescreendelta;
static void ST_doPaletteStuff(void);

void ST_Ticker (void)
{

    st_randomnumber = M_Random();
    ST_updateWidgets();
    st_oldhealth = plyr->health;

    // Do red-/gold-shifts from damage/items
    ST_doPaletteStuff();
}

static int st_palette = 0;

static void ST_doPaletteStuff(void)
{

    int		palette;
#ifndef CRISPY_TRUECOLOR
    byte*	pal;
#endif
    int		cnt;
    int		bzc;

    cnt = plyr->damagecount;

    if (plyr->powers[pw_strength])
    {
	// slowly fade the berzerk out
  	bzc = 12 - (plyr->powers[pw_strength]>>6);

	if (bzc > cnt)
	    cnt = bzc;
    }
	
    // [crispy] A11Y
    if (!a11y_palette_changes)
    {
	palette = 0;
    }
    else
    if (cnt)
    {
	palette = (cnt+7)>>3;
	
	if (palette >= NUMREDPALS)
	    palette = NUMREDPALS-1;

	// [crispy] tune down a bit so the menu remains legible
	if (menuactive || paused)
	    palette >>= 1;

	palette += STARTREDPALS;
    }

    else if (plyr->bonuscount && plyr->health > 0) // [crispy] never show the yellow bonus palette for a dead player
    {
	palette = (plyr->bonuscount+7)>>3;

	if (palette >= NUMBONUSPALS)
	    palette = NUMBONUSPALS-1;

	palette += STARTBONUSPALS;
    }

    else if ( plyr->powers[pw_ironfeet] > 4*32
	      || plyr->powers[pw_ironfeet]&8)
	palette = RADIATIONPAL;
    else
	palette = 0;

    // In Chex Quest, the player never sees red.  Instead, the
    // radiation suit palette is used to tint the screen green,
    // as though the player is being covered in goo by an
    // attacking flemoid.

    if (gameversion == exe_chex
     && palette >= STARTREDPALS && palette < STARTREDPALS + NUMREDPALS)
    {
        palette = RADIATIONPAL;
    }

    // [crispy] prevent palette changes when in help screen or Crispness menu
    if (inhelpscreens)
    {
	palette = 0;
    }

    if (palette != st_palette)
    {
	st_palette = palette;
#ifndef CRISPY_TRUECOLOR
	pal = (byte *) W_CacheLumpNum (lu_palette, PU_CACHE)+palette*768;
	I_SetPalette (pal);
#else
	I_SetPalette (palette);
#endif
    }

}

enum
{
    hudcolor_ammo,
    hudcolor_health,
    hudcolor_frags,
    hudcolor_armor
} hudcolor_t;

// [crispy] return ammo/health/armor widget color
static byte* ST_WidgetColor(int i)
{
    if (!(crispy->coloredhud & COLOREDHUD_BAR))
        return NULL;

    switch (i)
    {
        case hudcolor_ammo:
        {
            if (weaponinfo[plyr->readyweapon].ammo == am_noammo)
            {
                return NULL;
            }
            else
            {
                int ammo =  plyr->ammo[weaponinfo[plyr->readyweapon].ammo];
                int fullammo = maxammo[weaponinfo[plyr->readyweapon].ammo];

                if (ammo < fullammo/4)
                    return cr[CR_RED];
                else if (ammo < fullammo/2)
                    return cr[CR_GOLD];
                else if (ammo <= fullammo)
                    return cr[CR_GREEN];
                else
                    return cr[CR_BLUE];
            }
            break;
        }
        case hudcolor_health:
        {
            int health = plyr->health;

            // [crispy] Invulnerability powerup and God Mode cheat turn Health values gray
            if (plyr->cheats & CF_GODMODE ||
                plyr->powers[pw_invulnerability])
                return cr[CR_GRAY];
            else if (health < 25)
                return cr[CR_RED];
            else if (health < 50)
                return cr[CR_GOLD];
            else if (health <= 100)
                return cr[CR_GREEN];
            else
                return cr[CR_BLUE];

            break;
        }
        case hudcolor_frags:
        {
            int frags = st_fragscount;

            if (frags < 0)
                return cr[CR_RED];
            else if (frags == 0)
                return cr[CR_GOLD];
            else
                return cr[CR_GREEN];

            break;
        }
        case hudcolor_armor:
        {
	    // [crispy] Invulnerability powerup and God Mode cheat turn Armor values gray
	    if (plyr->cheats & CF_GODMODE ||
                plyr->powers[pw_invulnerability])
                return cr[CR_GRAY];
	    // [crispy] color by armor type
	    else if (plyr->armortype >= 2)
                return cr[CR_BLUE];
	    else if (plyr->armortype == 1)
                return cr[CR_GREEN];
	    else if (plyr->armortype == 0)
                return cr[CR_RED];
/*
            // [crispy] alternatively, color by armor points
            int armor = plyr->armorpoints;

            if (armor < 25)
                return cr[CR_RED];
            else if (armor < 50)
                return cr[CR_GOLD];
            else if (armor <= 100)
                return cr[CR_GREEN];
            else
                return cr[CR_BLUE];
*/
            break;
        }
    }

    return NULL;
}

// [crispy] draw the gibbed death state frames in the Health widget
// in sync with the actual player sprite
static inline boolean ST_PlayerIsGibbed (void)
{
       const int state = plyr->mo->state - states;

       return (plyr->health <= 0 &&
               ((state >= S_PLAY_XDIE1 && state <= S_PLAY_XDIE9) ||
               state == S_GIBS));
}

static inline void ST_DrawGibbedPlayerSprites (void)
{
	state_t const *state = plyr->mo->state;
	spritedef_t *sprdef;
	spriteframe_t *sprframe;
	patch_t *patch;

	sprdef = &sprites[state->sprite];

	// [crispy] the TNT1 sprite is not supposed to be rendered anyway
	if (!sprdef->numframes && plyr->mo->sprite == SPR_TNT1)
	{
		return;
	}

	sprframe = &sprdef->spriteframes[state->frame & FF_FRAMEMASK];
	patch = W_CacheLumpNum(sprframe->lump[0] + firstspritelump, PU_CACHE);

	if (plyr->mo->flags & MF_TRANSLATION)
	{
		dp_translation = translationtables - 256 +
		                 ((plyr->mo->flags & MF_TRANSLATION) >> (MF_TRANSSHIFT - 8));
	}

	V_DrawPatch(ST_HEALTHX - 17, 186, patch);
	dp_translation = NULL;
}

void ST_drawWidgets(boolean refresh)
{
    int		i;
    boolean gibbed = false;

    // used by w_arms[] widgets
    st_armson = st_statusbaron && !deathmatch;

    // used by w_frags widget
    st_fragson = deathmatch && st_statusbaron; 

    dp_translation = ST_WidgetColor(hudcolor_ammo);
    STlib_updateNum(&w_ready, refresh);
    dp_translation = NULL;

    // [crispy] draw "special widgets" in the Crispy HUD
    if (st_crispyhud)
    {
	// [crispy] draw berserk pack instead of no ammo if appropriate
	if (plyr->readyweapon == wp_fist && plyr->powers[pw_strength])
	{
		static int lump = -1;
		patch_t *patch;

		if (lump == -1)
		{
			lump = W_CheckNumForName(DEH_String("PSTRA0"));

			if (lump == -1)
			{
				lump = W_CheckNumForName(DEH_String("MEDIA0"));
			}
		}

		patch = W_CacheLumpNum(lump, PU_CACHE);

		// [crispy] (23,179) is the center of the Ammo widget
		V_DrawPatch(ST_AMMOX - 21 - SHORT(patch->width)/2 + SHORT(patch->leftoffset),
		            179 - SHORT(patch->height)/2 + SHORT(patch->topoffset),
		            patch);

	}

	// [crispy] draw the gibbed death state frames in the Health widget
	// in sync with the actual player sprite
	if ((gibbed = ST_PlayerIsGibbed()))
	{
		ST_DrawGibbedPlayerSprites();
	}
   }

    for (i=0;i<4;i++)
    {
	STlib_updateNum(&w_ammo[i], refresh);
	STlib_updateNum(&w_maxammo[i], refresh);
    }

    if (!gibbed)
    {
    dp_translation = ST_WidgetColor(hudcolor_health);
    // [crispy] negative player health
    w_health.n.num = crispy->neghealth ? &plyr->neghealth : &plyr->health;
    STlib_updatePercent(&w_health, refresh);
    }
    dp_translation = ST_WidgetColor(hudcolor_armor);
    STlib_updatePercent(&w_armor, refresh);
    dp_translation = NULL;

    if (gamebeta)
    {
        STlib_updateNum(&w_betaitems, refresh);
        STlib_updateNum(&w_betalives, refresh);
    }
    else
    {
    STlib_updateBinIcon(&w_armsbg, refresh);

    // [crispy] show SSG availability in the Shotgun slot of the arms widget
    st_shotguns = plyr->weaponowned[wp_shotgun] | plyr->weaponowned[wp_supershotgun];

    for (i=0;i<6;i++)
	STlib_updateMultIcon(&w_arms[i], refresh);
    }

    // [crispy] draw the actual face widget background
    if (st_crispyhud && (screenblocks % 3 == 0))
    {
		if (netgame)
		ST_drawFaceBack(ST_Y + 1);
		else
		V_CopyRect(ST_FX + WIDESCREENDELTA, 1, st_backing_screen, SHORT(faceback[0]->width), ST_HEIGHT - 1, ST_FX + WIDESCREENDELTA, ST_Y + 1);
    }

    STlib_updateMultIcon(&w_faces, refresh);

    for (i=0;i<3;i++)
	STlib_updateMultIcon(&w_keyboxes[i], refresh);

    dp_translation = ST_WidgetColor(hudcolor_frags);
    STlib_updateNum(&w_frags, refresh);

    dp_translation = NULL;
}

void ST_doRefresh(void)
{

    st_firsttime = false;

    // draw status bar background to off-screen buff
    ST_refreshBackground(false);

    // and refresh all widgets
    ST_drawWidgets(true);

}

void ST_diffDraw(void)
{
    // update all widgets
    ST_drawWidgets(false);
}

// [Daniel DOOM] The PlayStation's status bar, put together as the
// PlayStation does from its STATUS sheet (PSTATUS) on a 256x40 strip,
// then scaled into the PC bar's place (both are a sixth of the screen).

#define PST_W 256
#define PST_H 40

static byte pst_strip[PST_W * PST_H];

typedef struct
{
    const char *name;
    short u, v, w, h, x, y;
} pstsprite_t;

// faces: where each sits on the sheet and on the bar
static const pstsprite_t pst_faces[] = {
    {"STFST01",0,41,19,29,118,202},  {"STFST02",20,41,19,29,118,202},
    {"STFST00",234,137,19,29,118,202}, {"STFTL00",40,41,21,31,118,202},
    {"STFTR00",62,41,21,31,118,202}, {"STFOUCH0",84,41,19,31,118,202},
    {"STFEVL0",104,41,19,31,118,202}, {"STFKILL0",124,41,19,31,118,202},
    {"STFST11",144,41,19,31,118,202}, {"STFST10",164,41,19,31,118,202},
    {"STFST12",184,41,19,31,118,202}, {"STFTL10",204,41,20,31,118,202},
    {"STFTR10",226,41,21,31,118,202}, {"STFOUCH1",0,73,19,31,118,202},
    {"STFEVL1",20,73,19,31,118,202}, {"STFKILL1",40,73,19,31,118,202},
    {"STFST21",60,73,19,31,118,202}, {"STFST20",80,73,19,31,118,202},
    {"STFST22",100,73,19,31,118,202}, {"STFTL20",120,73,22,31,118,202},
    {"STFTR20",142,73,22,31,118,202}, {"STFOUCH2",166,73,19,31,118,202},
    {"STFEVL2",186,73,19,31,118,202}, {"STFKILL2",206,73,19,31,118,202},
    {"STFST31",226,73,19,31,118,202}, {"STFST30",0,105,19,31,118,202},
    {"STFST32",20,105,19,31,118,202}, {"STFTL30",40,105,23,31,118,202},
    {"STFTR30",64,105,23,31,118,202}, {"STFOUCH3",88,105,19,31,118,202},
    {"STFEVL3",108,105,19,31,118,202}, {"STFKILL3",128,105,19,31,118,202},
    {"STFST41",148,105,19,31,118,202}, {"STFST40",168,105,19,31,118,202},
    {"STFST42",188,105,19,31,118,202}, {"STFTL40",208,105,24,31,118,202},
    {"STFTR40",232,105,23,31,118,202}, {"STFOUCH4",0,137,18,31,118,202},
    {"STFEVL4",20,137,19,31,118,202}, {"STFKILL4",40,137,19,31,118,202},
    {"STFGOD0",60,137,19,31,118,202}, {"STFDEAD0",80,137,19,31,118,202},
};

static boolean ST_PsxBarReady(void)
{
    static int checked = -1;

    if (checked < 0)
    {
        const int lump = W_CheckNumForName("PSTATUS");

        checked = lump >= 0 && W_LumpLength(lump) >= 256 * 256;
    }
    return checked;
}

// Copies a W x H piece of the sheet at U,V to X,Y on the strip (whose
// top is the PlayStation's line 200); colour 0 is see-through unless
// OPAQUE.
static void ST_PsxBlit(const byte *sheet, int u, int v, int w, int h,
                       int x, int y, boolean opaque)
{
    int i, j;

    y -= 200;
    for (j = 0; j < h; j++)
    {
        if (y + j < 0 || y + j >= PST_H || v + j >= 256)
        {
            continue;
        }
        for (i = 0; i < w; i++)
        {
            const byte c = sheet[(v + j) * 256 + u + i];

            if (x + i >= 0 && x + i < PST_W && u + i < 256 && (c || opaque))
            {
                pst_strip[(y + j) * PST_W + x + i] = c;
            }
        }
    }
}

// The big numbers: digits in 12-pixel cells from the sheet's left edge
// at line 195, the last one drawn at X, the others 11 apart to its left.
static void ST_PsxNumber(const byte *sheet, int x, int y, int num)
{
    boolean neg = num < 0;

    if (neg)
    {
        num = -num;
    }
    do
    {
        ST_PsxBlit(sheet, 12 * (num % 10), 195, 11, 16, x, y, false);
        x -= 11;
        num /= 10;
    } while (num > 0);
    if (neg)
    {
        ST_PsxBlit(sheet, 232, 195, 11, 16, x, y, false);
    }
}

static const char *ST_PcFaceName(int index, char *name)
{
    static const char *const kinds[8] = {
        "STFST%d0", "STFST%d1", "STFST%d2", "STFTR%d0", "STFTL%d0",
        "STFOUCH%d", "STFEVL%d", "STFKILL%d",
    };

    if (index == ST_GODFACE)
    {
        return "STFGOD0";
    }
    if (index == ST_DEADFACE)
    {
        return "STFDEAD0";
    }
    M_snprintf(name, 9, kinds[index % 8], index / 8);
    return name;
}

static void ST_PsxDrawer(void)
{
    // the slot of each weapon (1 to 8 on the bar: fist or chainsaw,
    // pistol, shotgun, super shotgun, chaingun, launcher, plasma, BFG)
    static const int slotx[8] = { 199, 212, 225, 238, 199, 212, 225, 238 };
    static const int sloty[8] = { 204, 204, 204, 204, 216, 216, 216, 216 };
    static const int weaponslot[NUMWEAPONS] = {
        0, 1, 2, 4, 5, 6, 7, 0, 3,      // ... chainsaw, super shotgun
    };
    // PC card order (blue, yellow, red) to the sheet's (red, blue, yellow)
    static const int cardslot[3] = { 1, 2, 0 };
    const byte *sheet = W_CacheLumpName("PSTATUS", PU_CACHE);
    const ammotype_t ammo = weaponinfo[plyr->readyweapon].ammo;
    char name[9];
    const char *face;
    int i, x, y, x0, w, h;

    memset(pst_strip, 0, sizeof(pst_strip));
    ST_PsxBlit(sheet, 0, 0, 256, 40, 0, 200, true);

    if (ammo != am_noammo)
    {
        ST_PsxNumber(sheet, 28, 204, plyr->ammo[ammo]);
    }
    ST_PsxNumber(sheet, 71, 204, MAX(plyr->health, 0));
    ST_PsxNumber(sheet, 168, 204, plyr->armorpoints);

    for (i = 0; i < NUMCARDS; i++)
    {
        if (plyr->cards[i])
        {
            const int s = cardslot[i % 3] + (i >= 3 ? 3 : 0);

            ST_PsxBlit(sheet, 114 + 11 * s, 184, 11, 8,
                       100, 204 + 8 * cardslot[i % 3], false);
        }
    }

    if (deathmatch)
    {
        ST_PsxBlit(sheet, 208, 243, 33, 8, 209, 221, false);
        ST_PsxNumber(sheet, 225, 204, st_fragscount);
    }
    else
    {
        ST_PsxBlit(sheet, 180, 184, 51, 23, 200, 205, false);
        for (i = 0; i < NUMWEAPONS; i++)
        {
            const int s = weaponslot[i];

            if (s >= 2 && plyr->weaponowned[i])
            {
                ST_PsxBlit(sheet, 232 + 4 * (s - 2), 184, 4, 6,
                           slotx[s] + 5, sloty[s] + 3, false);
            }
        }
        i = weaponslot[plyr->readyweapon];
        ST_PsxBlit(sheet, 164, 192, 12, 12, slotx[i], sloty[i], false);
    }

    face = ST_PcFaceName(st_faceindex, name);
    for (i = 0; i < (int) arrlen(pst_faces); i++)
    {
        if (!strcmp(pst_faces[i].name, face))
        {
            const pstsprite_t *f = &pst_faces[i];

            ST_PsxBlit(sheet, f->u, f->v, f->w, f->h, f->x, f->y, false);
            break;
        }
    }

    // into the PC bar's place: the 4:3 middle of the bottom rows
    h = HIRES(ST_HEIGHT);
    w = NONWIDEWIDTH;
    x0 = (SCREENWIDTH - w) / 2;
    y = SCREENHEIGHT - h;
    if (WIDESCREENDELTA > 0)
    {
        V_FillFlat(y, SCREENHEIGHT, 0, SCREENWIDTH,
                   (byte *) R_BorderFlat(DEH_String("GRNROCK")),
                   I_VideoBuffer + y * SCREENWIDTH);
    }
    for (i = 0; i < h; i++)
    {
        const byte *src = pst_strip + (i * PST_H / h) * PST_W;
        pixel_t *dst = I_VideoBuffer + (y + i) * SCREENWIDTH + x0;

        for (x = 0; x < w; x++)
        {
#ifndef CRISPY_TRUECOLOR
            dst[x] = src[x * PST_W / w];
#else
            dst[x] = pal_color[src[x * PST_W / w]];
#endif
        }
    }
}

// [Daniel DOOM] The Jaguar's status bar: 40 rows (eight more than the
// PC's, laid over the bottom of the view as on the Jaguar), its own
// numbers, a face box in the middle, keys beside it, a grid of the
// weapons held and the level number.

#define JST_HEIGHT 40
#define JST_Y (ORIGHEIGHT - JST_HEIGHT)

static boolean ST_JagBarReady(void)
{
    static int checked = -1;

    if (checked < 0)
    {
        checked = W_CheckNumForName("JSTBAR") >= 0
               && W_CheckNumForName("JFACE41") >= 0;
    }
    return checked;
}

static patch_t *ST_JagPatch(const char *name)
{
    return W_CacheLumpName(name, PU_CACHE);
}

// NUM right-aligned so its last digit ends at X; digits sit in cells
// 14 wide, each right-aligned in its cell.
static void ST_JagNumber(int x, int y, int num)
{
    char name[9];
    boolean neg = num < 0;

    if (neg)
    {
        num = -num;
    }
    do
    {
        patch_t *p;

        M_snprintf(name, sizeof(name), "JNUM%d", num % 10);
        p = ST_JagPatch(name);
        x -= 14;
        V_DrawPatch(x + 14 - SHORT(p->width), y, p);
        num /= 10;
    } while (num > 0);
    if (neg)
    {
        patch_t *p = ST_JagPatch("JMINUS");

        V_DrawPatch(x - SHORT(p->width), y, p);
    }
}

static void ST_JagDrawer(void)
{
    static const int boxx[6] = { 248, 260, 272, 248, 260, 272 };
    static const int boxy[6] = { 15, 15, 15, 25, 25, 25 };
    const ammotype_t ammo = weaponinfo[plyr->readyweapon].ammo;
    char name[9];
    int i;

    // the bezel either side in widescreen
    if (WIDESCREENDELTA > 0)
    {
        const char *flat = DEH_String("GRNROCK");

        const int y = SCREENHEIGHT - HIRES(JST_HEIGHT);

        // (V_FillFlat writes from DEST on, whatever the rows)
        V_FillFlat(y, SCREENHEIGHT, 0, SCREENWIDTH, (byte *) R_BorderFlat(flat),
                   I_VideoBuffer + y * SCREENWIDTH);
    }
    V_DrawPatch(0, JST_Y, ST_JagPatch("JSTBAR"));

    if (ammo != am_noammo)
    {
        ST_JagNumber(47, JST_Y + 15, plyr->ammo[ammo]);
    }
    ST_JagNumber(101, JST_Y + 15, MAX(plyr->health, 0));
    V_DrawPatch(101, JST_Y + 15, ST_JagPatch("JPRCNT"));
    ST_JagNumber(225, JST_Y + 15, plyr->armorpoints);
    V_DrawPatch(225, JST_Y + 15, ST_JagPatch("JPRCNT"));
    ST_JagNumber(314, JST_Y + 15, gamemap);

    // keys: a card or, failing that, a skull of each colour
    for (i = 0; i < 3; i++)
    {
        int k = -1;

        if (plyr->cards[i])
        {
            k = i;
        }
        else if (plyr->cards[i + 3])
        {
            k = i + 3;
        }
        if (k >= 0)
        {
            patch_t *p;

            M_snprintf(name, sizeof(name), "JKEY%d", k);
            p = ST_JagPatch(name);
            V_DrawPatch(131 - SHORT(p->width) / 2, JST_Y + 3 + i * 12, p);
        }
    }

    // weapons 2 to 7
    for (i = 0; i < 6; i++)
    {
        if (plyr->weaponowned[wp_pistol + i]
         || (i == 1 && plyr->weaponowned[wp_supershotgun]))
        {
            M_snprintf(name, sizeof(name), "JMICRO%d", i + 2);
            V_DrawPatch(boxx[i], JST_Y + boxy[i], ST_JagPatch(name));
        }
    }

    M_snprintf(name, sizeof(name), "JFACE%02d",
               st_faceindex >= 0 && st_faceindex < 42 ? st_faceindex : 0);
    V_DrawPatch(142, JST_Y + 4, ST_JagPatch(name));
}

// [Daniel DOOM] split screen: each view gets health, armor and the ready
// weapon's ammo in the status bar's big numbers, along its bottom edge.
static void SplitNumber(int right, int y, int value, boolean percent)
{
    int x = right;

    if (percent && tallpercent != NULL)
    {
        x -= SHORT(tallpercent->width);
        V_DrawPatch(x, y, tallpercent);
    }
    if (value < 0)
    {
        value = 0;
    }
    do
    {
        patch_t *const d = tallnum[value % 10];

        x -= SHORT(d->width);
        V_DrawPatch(x, y, d);
        value /= 10;
    } while (value > 0);
}

// The other players' messages (the first player's go through the usual
// message line at the top of the screen, which is the top of their view).
static const char *split_message[MAXPLAYERS];
static int split_message_until[MAXPLAYERS];

static void SplitText(int x, int y, const char *text)
{
    for (; *text; text++)
    {
        const int c = toupper((unsigned char) *text) - HU_FONTSTART;

        if (c < 0 || c >= HU_FONTSIZE)
        {
            x += 4;
            continue;
        }
        V_DrawPatch(x, y, hu_font[c]);
        x += SHORT(hu_font[c]->width);
    }
}

void ST_DrawScoreLine(int playernum, int view_y);
void ST_DrawScoreboard(int view_y, int view_h);

void ST_DrawSplitHUD(int playernum, int view_y, int view_h)
{
    player_t *const p = &players[playernum];
    const int y = LORES(view_y + view_h) - SHORT(tallnum[0]->height) - 3;
    // the view's edges, in the status bar's coordinates
    const int left = -WIDESCREENDELTA + LORESX(viewwindowx);
    const int right = left + LORESX(scaledviewwidth);
    const ammotype_t ammo = weaponinfo[p->readyweapon].ammo;
    int k, kx;

    if (playernum != consoleplayer)
    {
        if (p->message != NULL)
        {
            split_message[playernum] = p->message;
            split_message_until[playernum] = gametic + 4 * TICRATE;
            p->message = NULL;
        }
        if (split_message[playernum] != NULL
         && gametic < split_message_until[playernum])
        {
            SplitText(left + 2, LORES(view_y) + 1, split_message[playernum]);
        }
    }

    // lines between the views
    if (view_y > 0)
    {
        V_DrawFilledBox(viewwindowx, view_y, scaledviewwidth, MAX(1, HIRES(1)), 0);
    }
    if (viewwindowx > 0)
    {
        V_DrawFilledBox(viewwindowx, view_y, MAX(1, HIRES(1)), view_h, 0);
    }

    HU_DrawSplitCrosshair(playernum);

    if (MP_Active())
    {
        ST_DrawScoreLine(playernum, view_y);
        if (p->playerstate == PST_DEAD)
        {
            // the table needs the room of the numbers below
            ST_DrawScoreboard(view_y, view_h);
            return;
        }
    }

    SplitNumber(left + 62, y, p->health, true);
    SplitNumber(left + 132, y, p->armorpoints, true);

    // the keys, in a row above the armour
    for (k = 0, kx = left + 70; k < NUMCARDS && !deathmatch; k++)
    {
        if (p->cards[k] && keys[k] != NULL)
        {
            V_DrawPatch(kx, y - SHORT(keys[k]->height) - 2, keys[k]);
            kx += SHORT(keys[k]->width) + 2;
        }
    }
    if (ammo != am_noammo)
    {
        SplitNumber(right - 6, y, p->ammo[ammo], false);
    }
}

// [Daniel DOOM] Local multiplayer: the score.  A line at a view's top
// right (frags and place in deathmatch, monsters killed in co-op), and a
// table of everyone while the automap is open or the player is dead.
static int SplitTextWidth(const char *text)
{
    int w = 0;

    for (; *text; text++)
    {
        const int c = toupper((unsigned char) *text) - HU_FONTSTART;

        w += c < 0 || c >= HU_FONTSIZE ? 4 : SHORT(hu_font[c]->width);
    }
    return w;
}

static const char *Ordinal(int n)
{
    static const char *const names[] = {"1st", "2nd", "3rd", "4th",
                                        "5th", "6th", "7th", "8th"};

    return names[(n - 1) & 7];
}

void ST_DrawScoreLine(int playernum, int view_y)
{
    char text[40];
    const int right = -WIDESCREENDELTA + LORESX(viewwindowx + scaledviewwidth) - 4;

    if (MP_Teams())
    {
        // one's own team first
        const int t = MP_Team(playernum);

        M_snprintf(text, sizeof(text), "%s %d  %s %d", MP_TeamName(t),
                   MP_TeamFrags(t), MP_TeamName(!t), MP_TeamFrags(!t));
    }
    else if (deathmatch)
    {
        M_snprintf(text, sizeof(text), "Frags %d  %s", MP_Frags(playernum),
                   Ordinal(MP_Rank(playernum)));
    }
    else
    {
        M_snprintf(text, sizeof(text), "Kills %d  %s",
                   players[playernum].killcount, Ordinal(MP_Rank(playernum)));
    }
    SplitText(right - SplitTextWidth(text), LORES(view_y) + 1, text);
}

// before: whether player a goes above player b in the table
static boolean ScoreBefore(int a, int b)
{
    if (MP_Teams() && MP_Team(a) != MP_Team(b))
    {
        const int fa = MP_TeamFrags(MP_Team(a)), fb = MP_TeamFrags(MP_Team(b));

        return fa != fb ? fa > fb : MP_Team(a) < MP_Team(b);
    }
    return MP_Rank(a) < MP_Rank(b);
}

static void ScoreNumber(int x, int y, int value)
{
    char text[16];

    M_snprintf(text, sizeof(text), "%d", value);
    SplitText(x, y, text);
}

void ST_DrawScoreboard(int view_y, int view_h)
{
    const boolean split = r_split_views > 1 && view_h < SCREENHEIGHT;
    const int width = split ? LORESX(scaledviewwidth) : ORIGWIDTH;
    // a quarter of the screen: names, frags and deaths only
    const boolean narrow = width < 280;
    // the numbers' columns
    static const int cols_dm[] = {100, 150, 206}, cols_coop[] = {92, 140, 186, 246},
                     cols_narrow[] = {92, 134};
    const int *const col = narrow ? cols_narrow : deathmatch ? cols_dm : cols_coop;
    const int x = split
                  ? -WIDESCREENDELTA + LORESX(viewwindowx) + width / 2 - (narrow ? 82 : 136)
                  : ORIGWIDTH / 2 - 136;
    int order[MAXPLAYERS], n = 0, rows, step, i, j, y, place = 0;
    char text[64];

    if (menuactive)
    {
        return;     // it would show through the menu
    }
    for (i = 0; i < MAXPLAYERS; i++)
    {
        if (playeringame[i])
        {
            order[n++] = i;
        }
    }
    for (i = 1; i < n; i++)
    {
        for (j = i; j > 0 && ScoreBefore(order[j], order[j - 1]); j--)
        {
            const int t = order[j];

            order[j] = order[j - 1];
            order[j - 1] = t;
        }
    }

    rows = n + 1 + (MP_Teams() ? 2 : 0);
    step = LORES(view_h) < rows * 10 + 24 ? 8 : 10;
    y = LORES(view_y + view_h / 2) - rows * step / 2;
    if (y < LORES(view_y) + 10)
    {
        y = LORES(view_y) + 10;
    }
    if (deathmatch)
    {
        if (MP_FragLimit() > 0)
        {
            M_snprintf(text, sizeof(text), "First to %d", MP_FragLimit());
            SplitText(x, y, text);
        }
        SplitText(x + col[0], y, "Frags");
        SplitText(x + col[1], y, narrow ? "Died" : "Deaths");
        if (!narrow)
        {
            SplitText(x + col[2], y, "Suicides");
        }
    }
    else
    {
        SplitText(x + col[0], y, "Kills");
        if (narrow)
        {
            SplitText(x + col[1], y, "Died");
        }
        else
        {
            SplitText(x + col[1], y, "Items");
            SplitText(x + col[2], y, "Secrets");
            SplitText(x + col[3], y, "Deaths");
        }
    }
    for (i = 0; i < n; i++)
    {
        const int p = order[i];

        y += step;
        if (MP_Teams() && (i == 0 || MP_Team(p) != MP_Team(order[i - 1])))
        {
            M_snprintf(text, sizeof(text), "%s team", MP_TeamName(MP_Team(p)));
            dp_translation = cr[MP_Team(p) ? CR_RED2BLUE : CR_NONE];
            SplitText(x, y, text);
            ScoreNumber(x + col[0] + 8, y, MP_TeamFrags(MP_Team(p)));
            dp_translation = NULL;
            y += step;
            place = 0;
        }
        place++;
        M_snprintf(text, sizeof(text), "%s %s", Ordinal(place), MP_PlayerName(p));
        SplitText(x + (MP_Teams() ? 6 : 0), y, text);
        ScoreNumber(x + col[0] + 8, y, deathmatch ? MP_Frags(p) : players[p].killcount);
        if (narrow || deathmatch)
        {
            ScoreNumber(x + col[1] + 10, y, MP_Deaths(p));
            if (!narrow)
            {
                ScoreNumber(x + col[2] + 14, y, MP_Suicides(p));
            }
        }
        else
        {
            ScoreNumber(x + col[1] + 12, y, players[p].itemcount);
            ScoreNumber(x + col[2] + 18, y, players[p].secretcount);
            ScoreNumber(x + col[3] + 12, y, MP_Deaths(p));
        }
    }
}

static void ScorePercent(int x, int y, int value)
{
    char text[16];

    M_snprintf(text, sizeof(text), "%d%%", value);
    SplitText(x, y, value < 0 ? "-" : text);
}

// How everyone shot and fared on the level, on the results screen.
void ST_DrawStats(void)
{
    static const int cols[] = {80, 118, 164, 210}, cols_team[] = {80, 118, 164, 248, 210};
    const int step = 11;
    // harm to one's own side, where that can be
    const boolean friendly = MP_FriendlyFire() && (!deathmatch || MP_Teams());
    const int *const col = friendly ? cols_team : cols;
    const int x = ORIGWIDTH / 2 - (friendly ? 148 : 130);
    static const char *const title = "This level";
    int i, y = 34;

    SplitText(ORIGWIDTH / 2 - SplitTextWidth(title) / 2, y, title);
    y += 2 * step;
    SplitText(x + col[0], y, "Hits");
    SplitText(x + col[1], y, "Dealt");
    SplitText(x + col[2], y, "Taken");
    SplitText(x + col[3], y, "Streak");
    if (friendly)
    {
        SplitText(x + col[4], y, "Team");
    }
    for (i = 0; i < MAXPLAYERS; i++)
    {
        const mp_stats_t *const s = &mp_stats[i];

        if (!playeringame[i])
        {
            continue;
        }
        y += step;
        SplitText(x, y, MP_PlayerName(i));
        ScorePercent(x + col[0], y, MP_HitRate(s));
        ScoreNumber(x + col[1] + 4, y, s->dealt);
        ScoreNumber(x + col[2] + 4, y, s->taken);
        ScoreNumber(x + col[3] + 14, y, s->best);
        if (friendly)
        {
            ScoreNumber(x + col[4] + 4, y, s->friendly);
        }
    }
    y += step + step / 2;
    {
        static const char *const note = "Streak: kills without dying";
        static const char *const team = "Team: harm to your own side";

        SplitText(ORIGWIDTH / 2 - SplitTextWidth(note) / 2, y, note);
        if (friendly)
        {
            SplitText(ORIGWIDTH / 2 - SplitTextWidth(team) / 2, y + step, team);
        }
    }
}

// The campaign so far, on the results screen: everyone's totals over the
// levels finished in this game, and in co-op the share of what was there.
void ST_DrawCampaign(void)
{
    static const int cols_coop[] = {92, 140, 186, 246},
                     cols_dm[] = {80, 126, 164, 202, 248};
    const int *const col = deathmatch ? cols_dm : cols_coop;
    const int x = ORIGWIDTH / 2 - (deathmatch ? 148 : 136), step = 11;
    const int seconds = totalleveltimes / TICRATE;
    mp_totals_t all;
    mp_stats_t shooting;
    char text[96];
    int i, y = 34;

    memset(&all, 0, sizeof(all));
    memset(&shooting, 0, sizeof(shooting));
    M_snprintf(text, sizeof(text), "%s so far: %d levels, %d:%02d:%02d",
               deathmatch ? "Match" : "Campaign", mp_totals_levels,
               seconds / 3600, seconds / 60 % 60, seconds % 60);
    SplitText(ORIGWIDTH / 2 - SplitTextWidth(text) / 2, y, text);
    y += 2 * step;
    SplitText(x + col[0], y, deathmatch ? "Frags" : "Kills");
    SplitText(x + col[1], y, deathmatch ? "Died" : "Items");
    if (!deathmatch)
    {
        SplitText(x + col[2], y, "Secrets");
        SplitText(x + col[3], y, "Deaths");
    }
    else
    {
        SplitText(x + col[2], y, "Hits");
        SplitText(x + col[3], y, "Dealt");
        SplitText(x + col[4], y, "Streak");
    }
    for (i = 0; i < MAXPLAYERS; i++)
    {
        const mp_totals_t *const t = &mp_totals[i];
        const mp_stats_t *const s = &mp_stats_before[i];

        if (!playeringame[i])
        {
            continue;
        }
        y += step;
        SplitText(x, y, MP_PlayerName(i));
        ScoreNumber(x + col[0] + 8, y, deathmatch ? t->frags : t->kills);
        ScoreNumber(x + col[1] + 12, y, deathmatch ? t->deaths : t->items);
        if (!deathmatch)
        {
            ScoreNumber(x + col[2] + 18, y, t->secrets);
            ScoreNumber(x + col[3] + 12, y, t->deaths);
        }
        else
        {
            ScorePercent(x + col[2], y, MP_HitRate(s));
            ScoreNumber(x + col[3] + 4, y, s->dealt);
            ScoreNumber(x + col[4] + 14, y, s->best);
        }
        MP_AddStats(&shooting, s);
        all.kills += t->kills;
        all.items += t->items;
        all.secrets += t->secrets;
        all.deaths += t->deaths;
    }
    if (!deathmatch)
    {
        const int got[] = {all.kills, all.items, all.secrets};
        const int max[] = {mp_totals_max.kills, mp_totals_max.items,
                           mp_totals_max.secrets};
        static const int shift[] = {4, 8, 14};

        y += step + step / 2;
        SplitText(x, y, "Together");
        for (i = 0; i < 3; i++)
        {
            M_snprintf(text, sizeof(text), "%d%%",
                       max[i] > 0 ? got[i] * 100 / max[i] : 100);
            SplitText(x + col[i] + shift[i], y, text);
        }
        ScoreNumber(x + col[3] + 12, y, all.deaths);
        y += step + step / 2;
        M_snprintf(text, sizeof(text), "Hits %d%%  Dealt %d  Taken %d",
                   MAX(0, MP_HitRate(&shooting)), shooting.dealt, shooting.taken);
        SplitText(ORIGWIDTH / 2 - SplitTextWidth(text) / 2, y, text);
        y += step;
        M_snprintf(text, sizeof(text), "Best streak %d", shooting.best);
        SplitText(ORIGWIDTH / 2 - SplitTextWidth(text) / 2, y, text);
    }
}

void ST_Drawer (boolean fullscreen, boolean refresh)
{
  
    st_statusbaron = (!fullscreen) || (automapactive && !crispy->automapoverlay);
    // [crispy] immediately redraw status bar after help screens have been shown
    st_firsttime = st_firsttime || refresh || inhelpscreens;

    // [crispy] distinguish classic status bar with background and player face from Crispy HUD
    st_crispyhud = screenblocks >= CRISPY_HUD && (!automapactive || crispy->automapoverlay);
    st_classicstatusbar = st_statusbaron && !st_crispyhud;
    st_statusbarface = st_classicstatusbar || (st_crispyhud && (screenblocks % 3 == 0));

    // [crispy] re-calculate widget coordinates on demand
    if (st_widescreendelta != ST_WIDESCREENDELTA)
    {
        void ST_createWidgets (void);
        ST_createWidgets();
    }

    if (crispy->screenshot == 2)
        return;

    // [Daniel DOOM] the PlayStation's own bar
    if (psxmode && st_classicstatusbar && ST_PsxBarReady())
    {
        ST_PsxDrawer();
        return;
    }

    // [Daniel DOOM] the Jaguar's own bar
    if (JAG_OWNBAR && st_classicstatusbar && ST_JagBarReady())
    {
        ST_JagDrawer();
        return;
    }

    // [crispy] translucent HUD
    if (st_crispyhud && (screenblocks % 3 == 2))
	dp_translucent = true;

    // If just after ST_Start(), refresh all
    if (st_firsttime) ST_doRefresh();
    // Otherwise, update as little as possible
    else ST_diffDraw();

    dp_translucent = false;
}

typedef void (*load_callback_t)(const char *lumpname, patch_t **variable);

// Iterates through all graphics to be loaded or unloaded, along with
// the variable they use, invoking the specified callback function.

static void ST_loadUnloadGraphics(load_callback_t callback)
{

    int		i;
    int		j;
    int		facenum;
    
    char	namebuf[9];

    // Load the numbers, tall and short
    for (i=0;i<10;i++)
    {
	DEH_snprintf(namebuf, 9, "STTNUM%d", i);
        callback(namebuf, &tallnum[i]);

	DEH_snprintf(namebuf, 9, "STYSNUM%d", i);
        callback(namebuf, &shortnum[i]);
    }

    // Load percent key.
    //Note: why not load STMINUS here, too?

    callback(DEH_String("STTPRCNT"), &tallpercent);

    // key cards
    for (i=0;i<NUMCARDS;i++)
    {
	DEH_snprintf(namebuf, 9, "STKEYS%d", i);
        callback(namebuf, &keys[i]);
    }

    // The press release beta has no arms panel and no face backgrounds.
    if (!gamebeta)
    {
    // arms background
    callback(DEH_String("STARMS"), &armsbg);

    // arms ownership widgets
    for (i=0; i<6; i++)
    {
	DEH_snprintf(namebuf, 9, "STGNUM%d", i+2);

	// gray #
        callback(namebuf, &arms[i][0]);

	// yellow #
	arms[i][1] = shortnum[i+2]; 
    }

    // face backgrounds for different color players
    // [crispy] killough 3/7/98: add better support for spy mode by loading
    // all player face backgrounds and using displayplayer to choose them:
    // [Daniel DOOM] four: the others are the first one recoloured
    for (i=0; i<VANILLAPLAYERS; i++)
    {
    DEH_snprintf(namebuf, 9, "STFB%d", i);
    callback(namebuf, &faceback[i]);
    }
    }

    // status bar background bits
    if (W_CheckNumForName("STBAR") >= 0)
    {
        callback(DEH_String("STBAR"), &sbar);
        sbarr = NULL;
    }
    else
    {
        callback(DEH_String("STMBARL"), &sbar);
        callback(DEH_String("STMBARR"), &sbarr);
    }

    // face states
    facenum = 0;
    for (i=0; i<ST_NUMPAINFACES; i++)
    {
	for (j=0; j<ST_NUMSTRAIGHTFACES; j++)
	{
	    DEH_snprintf(namebuf, 9, "STFST%d%d", i, j);
            callback(namebuf, &faces[facenum]);
            ++facenum;
	}
	DEH_snprintf(namebuf, 9, "STFTR%d0", i);	// turn right
        callback(namebuf, &faces[facenum]);
        ++facenum;
	DEH_snprintf(namebuf, 9, "STFTL%d0", i);	// turn left
        callback(namebuf, &faces[facenum]);
        ++facenum;
	DEH_snprintf(namebuf, 9, "STFOUCH%d", i);	// ouch!
        callback(namebuf, &faces[facenum]);
        ++facenum;
	DEH_snprintf(namebuf, 9, "STFEVL%d", i);	// evil grin ;)
        callback(namebuf, &faces[facenum]);
        ++facenum;
	DEH_snprintf(namebuf, 9, "STFKILL%d", i);	// pissed off
        callback(namebuf, &faces[facenum]);
        ++facenum;
    }

    callback(DEH_String("STFGOD0"), &faces[facenum]);
    ++facenum;
    callback(DEH_String("STFDEAD0"), &faces[facenum]);
    ++facenum;
}

static void ST_loadCallback(const char *lumpname, patch_t **variable)
{
    *variable = W_CacheLumpName(lumpname, PU_STATIC);
}

void ST_loadGraphics(void)
{
    ST_loadUnloadGraphics(ST_loadCallback);
}

void ST_loadData(void)
{
    int i;

    lu_palette = W_GetNumForName (DEH_String("PLAYPAL"));
    ST_loadGraphics();

    // [crispy] support combined card and skull keys (if provided by PWAD)
    // i.e. only for display in the status bar
    for (i = NUMCARDS; i < NUMCARDS+3; i++)
    {
	char lumpname[9];
	int lumpnum;

	DEH_snprintf(lumpname, 9, "STKEYS%d", i);
	lumpnum = W_CheckNumForName(lumpname);

	keys[i] = (lumpnum != -1) ? W_CacheLumpNum(lumpnum, PU_STATIC) : keys[i-3];
    }
}

static void ST_unloadCallback(const char *lumpname, patch_t **variable)
{
    W_ReleaseLumpName(lumpname);
    *variable = NULL;
}

void ST_unloadGraphics(void)
{
    ST_loadUnloadGraphics(ST_unloadCallback);
}

void ST_unloadData(void)
{
    ST_unloadGraphics();
}

void ST_initData(void)
{

    int		i;

    st_firsttime = true;
    plyr = &players[displayplayer];

    st_statusbaron = true;
    st_oldchat = st_chat = false;

    faceindex = 0; // [crispy] fix status bar face hysteresis across level changes
    st_faceindex = 0;
    st_palette = -1;

    st_oldhealth = -1;

    for (i=0;i<NUMWEAPONS;i++)
	oldweaponsowned[i] = plyr->weaponowned[i];

    for (i=0;i<3;i++)
	keyboxes[i] = -1;

    STlib_init();

}



void ST_createWidgets(void)
{

    int i;

    // [crispy] re-calculate WIDESCREENDELTA
    I_GetScreenDimensions();
    st_widescreendelta = ST_WIDESCREENDELTA;

    // ready weapon ammo
    STlib_initNum(&w_ready,
		  ST_AMMOX,
		  ST_AMMOY,
		  tallnum,
		  &plyr->ammo[weaponinfo[plyr->readyweapon].ammo],
		  &st_statusbaron,
		  ST_AMMOWIDTH );

    // [crispy] avoid out-of-bounds read when resizing status bar 
    if (weaponinfo[plyr->readyweapon].ammo == am_noammo)
	w_ready.num = &largeammo;
    else
	w_ready.num = &plyr->ammo[weaponinfo[plyr->readyweapon].ammo];

    // the last weapon type
    w_ready.data = plyr->readyweapon; 

    // health percentage
    STlib_initPercent(&w_health,
		      ST_HEALTHX,
		      ST_HEALTHY,
		      tallnum,
		      &plyr->health,
		      &st_statusbaron,
		      tallpercent);

    // arms background
    STlib_initBinIcon(&w_armsbg,
		      ST_ARMSBGX,
		      ST_ARMSBGY,
		      armsbg,
		      &st_notdeathmatch,
		      &st_classicstatusbar);

    // weapons owned
    for(i=0;i<6;i++)
    {
        STlib_initMultIcon(&w_arms[i],
                           ST_ARMSX+(i%3)*ST_ARMSXSPACE,
                           ST_ARMSY+(i/3)*ST_ARMSYSPACE,
                           arms[i],
                           &plyr->weaponowned[i+1],
                           &st_armson);
    }
    // [crispy] show SSG availability in the Shotgun slot of the arms widget
    w_arms[1].inum = &st_shotguns;

    // frags sum
    STlib_initNum(&w_frags,
		  ST_FRAGSX,
		  ST_FRAGSY,
		  tallnum,
		  &st_fragscount,
		  &st_fragson,
		  ST_FRAGSWIDTH);

    // faces
    STlib_initMultIcon(&w_faces,
		       ST_FACESX,
		       ST_FACESY,
		       faces,
		       &st_faceindex,
		       &st_statusbarface);

    // armor percentage - should be colored later
    STlib_initPercent(&w_armor,
		      ST_ARMORX,
		      ST_ARMORY,
		      tallnum,
		      &plyr->armorpoints,
		      &st_statusbaron, tallpercent);

    // keyboxes 0-2
    STlib_initMultIcon(&w_keyboxes[0],
		       ST_KEY0X,
		       ST_KEY0Y,
		       keys,
		       &keyboxes[0],
		       &st_statusbaron);
    
    STlib_initMultIcon(&w_keyboxes[1],
		       ST_KEY1X,
		       ST_KEY1Y,
		       keys,
		       &keyboxes[1],
		       &st_statusbaron);

    STlib_initMultIcon(&w_keyboxes[2],
		       ST_KEY2X,
		       ST_KEY2Y,
		       keys,
		       &keyboxes[2],
		       &st_statusbaron);

    if (gamebeta)
    {
        // Layout of the press release beta (0x3d678).
        w_ready.x = 46;
        w_faces.x = 142;
        w_armor.n.x = 220;
        for (i = 0; i < 3; i++)
        {
            w_keyboxes[i].x = 238;
            w_keyboxes[i].y = 172 + i * 10;
        }
        STlib_initNum(&w_betaitems, 141, 171, tallnum, &plyr->betaitems,
                      &st_statusbaron, 2);
        STlib_initNum(&w_betalives, 177, 192, shortnum, &plyr->betalives,
                      &st_statusbaron, 2);
    }

    // ammo count (all four kinds)
    STlib_initNum(&w_ammo[0],
		  ST_AMMO0X,
		  ST_AMMO0Y,
		  shortnum,
		  &plyr->ammo[0],
		  &st_statusbaron,
		  ST_AMMO0WIDTH);

    STlib_initNum(&w_ammo[1],
		  ST_AMMO1X,
		  ST_AMMO1Y,
		  shortnum,
		  &plyr->ammo[1],
		  &st_statusbaron,
		  ST_AMMO1WIDTH);

    STlib_initNum(&w_ammo[2],
		  ST_AMMO2X,
		  ST_AMMO2Y,
		  shortnum,
		  &plyr->ammo[2],
		  &st_statusbaron,
		  ST_AMMO2WIDTH);
    
    STlib_initNum(&w_ammo[3],
		  ST_AMMO3X,
		  ST_AMMO3Y,
		  shortnum,
		  &plyr->ammo[3],
		  &st_statusbaron,
		  ST_AMMO3WIDTH);

    // max ammo count (all four kinds)
    STlib_initNum(&w_maxammo[0],
		  ST_MAXAMMO0X,
		  ST_MAXAMMO0Y,
		  shortnum,
		  &plyr->maxammo[0],
		  &st_statusbaron,
		  ST_MAXAMMO0WIDTH);

    STlib_initNum(&w_maxammo[1],
		  ST_MAXAMMO1X,
		  ST_MAXAMMO1Y,
		  shortnum,
		  &plyr->maxammo[1],
		  &st_statusbaron,
		  ST_MAXAMMO1WIDTH);

    STlib_initNum(&w_maxammo[2],
		  ST_MAXAMMO2X,
		  ST_MAXAMMO2Y,
		  shortnum,
		  &plyr->maxammo[2],
		  &st_statusbaron,
		  ST_MAXAMMO2WIDTH);
    
    STlib_initNum(&w_maxammo[3],
		  ST_MAXAMMO3X,
		  ST_MAXAMMO3Y,
		  shortnum,
		  &plyr->maxammo[3],
		  &st_statusbaron,
		  ST_MAXAMMO3WIDTH);

}

static boolean	st_stopped = true;


void ST_Start (void)
{

    if (!st_stopped)
	ST_Stop();

    ST_initData();
    ST_createWidgets();
    st_stopped = false;

}

void ST_Stop (void)
{
    if (st_stopped)
	return;

#ifndef CRISPY_TRUECOLOR
    I_SetPalette (W_CacheLumpNum (lu_palette, PU_CACHE));
#else
    I_SetPalette (0);
#endif

    st_stopped = true;
}

void ST_Init (void)
{
    // [crispy] colorize the confusing 'behold' power-up menu
    if (!DEH_HasStringReplacement(STSTR_BEHOLD) &&
        !M_ParmExists("-nodeh"))
    {
	char str_behold[80];
	M_snprintf(str_behold, sizeof(str_behold),
	           "in%sV%suln, %sS%str, %sI%snviso, %sR%sad, %sA%sllmap, or %sL%site-amp",
	           crstr[CR_GOLD], crstr[CR_NONE],
	           crstr[CR_GOLD], crstr[CR_NONE],
	           crstr[CR_GOLD], crstr[CR_NONE],
	           crstr[CR_GOLD], crstr[CR_NONE],
	           crstr[CR_GOLD], crstr[CR_NONE],
	           crstr[CR_GOLD], crstr[CR_NONE]);
	DEH_AddStringReplacement(STSTR_BEHOLD, str_behold);
    }

    ST_loadData();
    st_backing_screen = (pixel_t *) Z_Malloc(MAXWIDTH * (ST_HEIGHT * MAXHEIGHT / ORIGHEIGHT) * sizeof(*st_backing_screen), PU_STATIC, 0);
}

// [crispy] Demo Timer widget
void ST_DrawDemoTimer (const int time)
{
	char buffer[16];
	const int mins = time / (60 * TICRATE);
	const float secs = (float)(time % (60 * TICRATE)) / TICRATE;
	const int w = shortnum[0]->width;
	int n, x;

	n = M_snprintf(buffer, sizeof(buffer), "%02i %05.02f", mins, secs);

	x = (LORESX(viewwindowx)) + (LORESX(scaledviewwidth)) - WIDESCREENDELTA;

	// [crispy] draw the Demo Timer widget with gray numbers
	dp_translation = cr[CR_GRAY];
	dp_translucent = (gamestate == GS_LEVEL);

	while (n-- > 0)
	{
		const int c = buffer[n] - '0';

		x -= w;

		if (c >= 0 && c <= 9)
		{
			V_DrawPatch(x, LORES(viewwindowy), shortnum[c]);
		}
	}

	dp_translation = NULL;
	dp_translucent = false;
}


//
// [Daniel DOOM] The console's cheats (c_console.c), sharing the code of
// the typed ones.  They work on any skill.
//

void ST_ConsoleGive(int health, int armor, int weapons, int ammo, int keys,
                    int backpack)
{
    int i;

    plyr = &players[consoleplayer];
    if (plyr->playerstate != PST_LIVE || plyr->mo == NULL)
    {
        return;
    }
    if (health)
    {
        if (plyr->health < deh_max_health)
        {
            plyr->health = deh_max_health;
        }
        plyr->mo->health = plyr->health;
    }
    if (armor)
    {
        plyr->armorpoints = deh_idkfa_armor;
        plyr->armortype = deh_idkfa_armor_class;
    }
    if (backpack)
    {
        GiveBackpack(true);
    }
    if (weapons)
    {
        for (i = 0; i < NUMWEAPONS; i++)
        {
            if (WeaponAvailable(i))
            {
                plyr->weaponowned[i] = true;
            }
        }
    }
    if (ammo)
    {
        for (i = 0; i < NUMAMMO; i++)
        {
            plyr->ammo[i] = plyr->maxammo[i];
        }
    }
    if (keys)
    {
        for (i = 0; i < NUMCARDS; i++)
        {
            plyr->cards[i] = true;
        }
    }
    plyr->bonuscount += 2;
}

int ST_ConsoleMassacre(void)
{
    plyr = &players[consoleplayer];
    return ST_cheat_massacre();
}

void P_SpawnPlayer (mapthing_t* mthing);

// Bring a dead player back where they fell, with starting health.
boolean ST_ConsoleResurrect(void)
{
    mapthing_t mt = {0};
    mobj_t *corpse;
    signed int an;

    plyr = &players[consoleplayer];
    if (plyr->playerstate != PST_DEAD || plyr->mo == NULL)
    {
        return false;
    }

    corpse = plyr->mo;
    mt.x = corpse->x >> FRACBITS;
    mt.y = corpse->y >> FRACBITS;
    mt.angle = (corpse->angle + ANG45/2)*(uint64_t)45/ANG45;
    mt.type = consoleplayer + 1;

    plyr->health = deh_initial_health;
    corpse->player = NULL;
    P_SpawnPlayer(&mt);
    plyr->mo->angle = corpse->angle;
    plyr->lookdir = 0;

    an = plyr->mo->angle >> ANGLETOFINESHIFT;
    P_SpawnMobj(plyr->mo->x+20*finecosine[an], plyr->mo->y+20*finesine[an],
                plyr->mo->z, MT_TFOG);
    S_StartSound(plyr->mo, sfx_slop);
    return true;
}
