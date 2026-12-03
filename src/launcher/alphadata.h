#ifndef DD_ALPHADATA_H
#define DD_ALPHADATA_H
#include <stddef.h>

enum { ALPHA_NONE = 0, ALPHA_03 = 3, ALPHA_04 = 4, ALPHA_05 = 5 };

/* Called for every file in a zip (folders inside the zip dropped from the name).
   Return 0 to go on, 1 to stop, -1 to stop with a write error. */
typedef int (*zip_cb)(void *ctx, const char *name, const unsigned char *data, size_t size);
/* NULL on success, else a message for the user. */
const char *zip_each(const unsigned char *zip, size_t size, zip_cb cb, void *ctx);

/* Which alpha a DOOM.WAD is from (ALPHA_NONE if it isn't one); fills in its map names. */
int alpha_detect(const unsigned char *wad, size_t size, char maps[][9], int maxmaps, int *nmaps);

#endif
