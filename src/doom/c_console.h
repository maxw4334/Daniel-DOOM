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
//    [Daniel DOOM] The drop-down console.
//

#ifndef __C_CONSOLE__
#define __C_CONSOLE__

#include "d_event.h"
#include "doomtype.h"

extern boolean consoleactive;

boolean C_Responder(event_t *ev);
void C_Drawer(void);
void C_Open(void);
void C_Execute(const char *line);
void C_StartupCommands(void);
void C_Printf(const char *fmt, ...) PRINTF_ATTR(1, 2);

#endif
