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

#ifndef __I_WINAUDIO__
#define __I_WINAUDIO__

// Log this program's Windows audio session (volume, mute, device).  With
// fix set, a muted or silent session of this program is set to 100%.
// Does nothing on other systems.
void I_WinAudioCheck(int fix);

#endif
