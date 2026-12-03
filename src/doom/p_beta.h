//
// Daniel DOOM: rules of the press release pre-beta (see p_beta.c).
//

#ifndef __P_BETA__
#define __P_BETA__

void P_BetaInitSwitchList(int *list, int *count);
void P_BetaInitPicAnims(void);
void P_BetaSpawnTextureAnims(void);
void P_BetaUpdateAnims(void);

#define BETAMSG_DAGGER     "You pick up a demonic dagger."
#define BETAMSG_SKULLCHEST "You pick up a skullchest."
#define BETAMSG_SCEPTRE    "You pick up an evil sceptre."
#define BETAMSG_BIBLE      "You pick up an unholy bible."

struct player_s;
void P_BetaGiveBonusItem(struct player_s *player, const char *message);
void P_BetaAddScore(struct player_s *player, int points);

// Levels: DOOMPRES.WAD has one map per episode (E1M2, E2M5, E3M2).
int P_BetaEpisodeMap(int episode);
int P_BetaStartMap(int episode, int map);

// Fill missing upper/lower textures (hall-of-mirrors fix).
void P_BetaFillMissingTextures(void);

#endif
