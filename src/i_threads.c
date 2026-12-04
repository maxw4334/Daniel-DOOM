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
//    [Daniel DOOM] A small pool of worker threads for splitting a frame's
//    work (drawing the view, converting the screen) across the cores.
//

#include <stdio.h>

#include "SDL.h"

#include "i_threads.h"

#define MAX_THREADS 16

static int num_threads = 1; // counting the main thread
static SDL_Thread *workers[MAX_THREADS];
static SDL_sem *work_sem, *done_sem;
static SDL_atomic_t next_item;
static volatile int quitting;

static void (*job_fn) (int i, void *ctx);
static void *job_ctx;
static int job_n;

static void RunItems(void)
{
    int i;

    while ((i = SDL_AtomicAdd(&next_item, 1)) < job_n)
    {
        job_fn(i, job_ctx);
    }
}

static int SDLCALL Worker(void *unused)
{
    for (;;)
    {
        SDL_SemWait(work_sem);
        if (quitting)
        {
            break;
        }
        RunItems();
        SDL_SemPost(done_sem);
    }
    return 0;
}

static void StopThreads(void)
{
    int i;

    quitting = 1;
    for (i = 1; i < num_threads; i++)
    {
        SDL_SemPost(work_sem);
    }
    for (i = 1; i < num_threads; i++)
    {
        SDL_WaitThread(workers[i], NULL);
    }
    num_threads = 1;
    quitting = 0;
}

int I_SetThreads(int n)
{
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    n = 1;
#else
    if (n <= 0)
    {
        n = SDL_GetCPUCount();
    }
    if (n < 1)
    {
        n = 1;
    }
    if (n > MAX_THREADS)
    {
        n = MAX_THREADS;
    }
#endif

    if (n == num_threads)
    {
        return num_threads;
    }

    if (num_threads > 1)
    {
        StopThreads();
    }

    if (work_sem == NULL)
    {
        work_sem = SDL_CreateSemaphore(0);
        done_sem = SDL_CreateSemaphore(0);
    }

    for (num_threads = 1; num_threads < n; num_threads++)
    {
        workers[num_threads] = SDL_CreateThread(Worker, "worker", NULL);
        if (workers[num_threads] == NULL)
        {
            break;
        }
    }

    printf("I_SetThreads: %d thread%s\n", num_threads,
           num_threads > 1 ? "s" : "");
    return num_threads;
}

int I_ThreadsAvailable(void)
{
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    return 0;
#else
    return 1;
#endif
}

int I_NumThreads(void)
{
    return num_threads;
}

void I_ParallelFor(int n, void (*fn) (int i, void *ctx), void *ctx)
{
    int i, helpers;

    if (num_threads < 2 || n < 2)
    {
        for (i = 0; i < n; i++)
        {
            fn(i, ctx);
        }
        return;
    }

    job_fn = fn;
    job_ctx = ctx;
    job_n = n;
    SDL_AtomicSet(&next_item, 0);

    helpers = n - 1 < num_threads - 1 ? n - 1 : num_threads - 1;
    for (i = 0; i < helpers; i++)
    {
        SDL_SemPost(work_sem);
    }
    RunItems();
    for (i = 0; i < helpers; i++)
    {
        SDL_SemWait(done_sem);
    }
}
