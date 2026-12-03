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

#ifndef __D_PRINSTALL__
#define __D_PRINSTALL__

#include "doomtype.h"

// Unpack DOOMPRES.WAD from id's installer halves DEMO.1 (path given) and
// DEMO.2 (beside it).  Writes it next to DEMO.1, or into outdir1/outdir2
// (either may be NULL) if that folder cannot be written.  Returns the
// new file's path (malloc'ed), or NULL with *error set.
char *D_UnpackPressBeta(const char *demo1, const char *outdir1,
                        const char *outdir2, const char **error);

#endif
