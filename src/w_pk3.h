//
// Daniel DOOM: loading ZDoom-style .pk3 (zip) mods as cached PWADs.
//

#ifndef W_PK3_H
#define W_PK3_H

#include "doomtype.h"

// .pk3, .ipk3 or .zip?
boolean W_IsPk3(const char *path);

// Converts the archive into a PWAD in configdir/pk3cache (once) and
// returns its path (malloc'd).  PLAYPAL must already be loaded.
char *W_Pk3ToWad(const char *pk3);

#endif
