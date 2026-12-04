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
//    [Daniel DOOM] A small pool of worker threads.
//

#ifndef __I_THREADS__
#define __I_THREADS__

// Use n threads, counting the caller's (0: one per core). Returns how
// many there are. In a browser without threads, always 1.
int I_SetThreads(int n);
int I_NumThreads(void);

// False where threads cannot be made (a browser without them).
int I_ThreadsAvailable(void);

// Run fn(0..n-1, ctx), the items shared out among the threads; returns
// when all are done. The caller's thread takes items too.
void I_ParallelFor(int n, void (*fn) (int i, void *ctx), void *ctx);

#endif
