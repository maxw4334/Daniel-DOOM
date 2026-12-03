//
// Copyright (C) 2026 Daniel DOOM contributors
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
//   Daniel DOOM: find the 0.5 alpha's files.  Its WAD is called DOOM.WAD,
//   like the released game's, so it is looked for in a folder of its own
//   (doom0_5, as the idgames zip unpacks) and recognised by its contents
//   before the game changes to that folder.
//

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat.h"
#include <SDL.h>

extern int my_argc;
extern char** my_argv;

// The 0.5 alpha's DOOM.WAD: an IWAD in the alpha map format (FLATNAME
// lumps) with the attract demos (DEMO1).
static int IsAlpha05Wad(const char* dir)
{
	char path[1024];
	FILE* f;
	int header[3], i, flatname = 0, demo = 0;
	char entry[16];

	snprintf(path, sizeof(path), "%s%sDOOM.WAD", dir, *dir ? "/" : "");
	f = fopen(path, "rb");
	if (f == NULL)
	{
		snprintf(path, sizeof(path), "%s%sdoom.wad", dir, *dir ? "/" : "");
		f = fopen(path, "rb");
	}
	if (f == NULL)
		return 0;
	if (fread(header, 4, 3, f) != 3 || memcmp(header, "IWAD", 4) != 0
	 || header[1] <= 0 || header[1] > 100000 || fseek(f, header[2], SEEK_SET) != 0)
	{
		fclose(f);
		return 0;
	}
	for (i = 0; i < header[1] && fread(entry, 16, 1, f) == 1; i++)
	{
		if (!strncmp(entry + 8, "FLATNAME", 8))
			flatname = 1;
		else if (!strncmp(entry + 8, "DEMO1", 6))
			demo = 1;
	}
	fclose(f);
	return flatname && demo;
}

void D_FindAlphaData(void)
{
	static const char* subdirs[] = { "doom0_5", "DOOM0_5", "alpha05", "0.5", "" };
	char dir[1024];
	char* base = SDL_GetBasePath();
	int i, p;

	for (p = 1; p < my_argc - 1; p++)
	{
		if (!strcmp(my_argv[p], "-path") || !strcmp(my_argv[p], "path"))
		{
			if (!IsAlpha05Wad(my_argv[p + 1]) || chdir(my_argv[p + 1]) != 0)
			{
				fprintf(stderr, "No Doom 0.5 DOOM.WAD in %s\n", my_argv[p + 1]);
				exit(1);
			}
			return;
		}
	}

	// Folders under the current one, then under the program's own.
	for (p = 0; p < 2; p++)
	{
		for (i = 0; i < (int)(sizeof(subdirs) / sizeof(*subdirs)); i++)
		{
			if (p == 0)
				snprintf(dir, sizeof(dir), "%s", subdirs[i]);
			else if (base != NULL)
				snprintf(dir, sizeof(dir), "%s%s", base, subdirs[i]);
			else
				continue;
			if (IsAlpha05Wad(dir))
			{
				if (*dir && chdir(dir) != 0)
					continue;
				printf("Doom 0.5 data: %s\n", *dir ? dir : ".");
				SDL_free(base);
				return;
			}
		}
	}
	SDL_free(base);

	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Daniel DOOM - Doom 0.5 alpha",
		"Could not find the Doom 0.5 alpha.\n\n"
		"Put its files (DOOM.WAD, CONFIG.LMP) in a folder called doom0_5\n"
		"next to the game, as the doom0_5.zip download unpacks.", NULL);
	exit(1);
}
