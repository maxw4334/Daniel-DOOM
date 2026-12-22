//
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
// Network server code
//

#ifndef NET_SERVER_H
#define NET_SERVER_H

// initialize server and wait for connections

void NET_SV_Init(void);

// run server: check for new packets received etc.

void NET_SV_Run(void);

// [Daniel DOOM] Bots of the host's: N of them take the player numbers after
// the people when the game starts (as many as there is room for; the
// settings' teamflags tell everyone, in bits 4 to 6).  The host plays
// them, and gives the server their ticcmds, one after the other.

void NET_SV_SetBots(int n);
void NET_SV_BotTiccmd(int player, unsigned int seq, ticcmd_t *cmd);

// Shut down the server
// Blocks until all clients disconnect, or until a 5 second timeout

void NET_SV_Shutdown(void);

// Add a network module to the context used by the server

void NET_SV_AddModule(net_module_t *module);

// Register server with master server.

void NET_SV_RegisterWithMaster(void);

#endif /* #ifndef NET_SERVER_H */

