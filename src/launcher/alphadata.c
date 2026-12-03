/* Daniel DOOM alpha launcher: the parts that don't need Windows.
   Reading id's alpha zips and WADs from memory. */
#include <stdlib.h>
#include <string.h>
#include "alphadata.h"
#include "inflate.h"

static unsigned rd16(const unsigned char *p) { return p[0] | p[1] << 8; }
static unsigned rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24; }

const char *zip_each(const unsigned char *z, size_t n, zip_cb cb, void *ctx)
{
    size_t eocd = 0;
    int found = 0;
    for (size_t k = 22; k <= n && k < 22 + 65536; k++)
        if (rd32(z + n - k) == 0x06054b50u) { eocd = n - k; found = 1; break; }
    if (!found) return "This file is not a zip archive.";
    unsigned entries = rd16(z + eocd + 10);
    size_t cdsize = rd32(z + eocd + 12), cdoff = rd32(z + eocd + 16);
    if (cdsize + cdoff > eocd) return "The zip archive is damaged.";
    size_t delta = eocd - cdsize - cdoff;
    size_t p = cdoff + delta;
    for (unsigned e = 0; e < entries; e++) {
        if (p + 46 > n || rd32(z + p) != 0x02014b50u) return "The zip archive's directory is damaged.";
        unsigned method = rd16(z + p + 10);
        unsigned crc = rd32(z + p + 16);
        size_t csize = rd32(z + p + 20), usize = rd32(z + p + 24);
        unsigned fnlen = rd16(z + p + 28), xlen = rd16(z + p + 30), clen = rd16(z + p + 32);
        size_t loc = rd32(z + p + 42) + delta;
        char name[260];
        if (fnlen >= sizeof name || p + 46 + fnlen > n) return "The zip archive's directory is damaged.";
        memcpy(name, z + p + 46, fnlen);
        name[fnlen] = 0;
        p += 46 + fnlen + xlen + clen;
        if (!fnlen || name[fnlen - 1] == '/') continue;                 /* folder */
        const char *base = name;                                       /* drop folders inside the zip */
        for (const char *s = name; *s; s++) if (*s == '/' || *s == '\\') base = s + 1;
        if (!*base || strstr(base, "..")) continue;
        if (loc + 30 > n || rd32(z + loc) != 0x04034b50u) return "The zip archive is damaged.";
        size_t data = loc + 30 + rd16(z + loc + 26) + rd16(z + loc + 28);
        if (data + csize > n) return "The zip archive is incomplete (truncated download?).";
        unsigned char *out = malloc(usize ? usize : 1);
        if (!out) return "Out of memory.";
        int bad = method == 0 ? (csize != usize ? -1 : (memcpy(out, z + data, usize), 0))
                : method == 8 ? inflate_raw(z + data, csize, out, usize) : -1;
        if (bad || crc32_buf(out, usize) != crc) { free(out); return "A file in the zip archive could not be unpacked (damaged download?)."; }
        int stop = cb(ctx, base, out, usize);
        free(out);
        if (stop) return stop < 0 ? "Could not write the unpacked files." : NULL;
    }
    return NULL;
}

int alpha_detect(const unsigned char *w, size_t n, char maps[][9], int maxmaps, int *nmaps)
{
    *nmaps = 0;
    if (n < 12 || (memcmp(w, "IWAD", 4) && memcmp(w, "PWAD", 4))) return ALPHA_NONE;
    size_t num = rd32(w + 4), dir = rd32(w + 8);
    if (dir > n || num > (n - dir) / 16) return ALPHA_NONE;
    int demo = 0, scrinfo = 0, flatname = 0, things = 0, vertexes = 0;
    for (size_t i = 0; i < num; i++) {
        const char *nm = (const char *)w + dir + 16 * i + 8;
        if (!strncmp(nm, "DEMO1", 8)) demo = 1;
        if (!strncmp(nm, "SCRINFO1", 8)) scrinfo = 1;
        if (!strncmp(nm, "VERTEXES", 8)) vertexes = 1;
        if (!strncmp(nm, "THINGS", 8)) things = 1;
        if (!strncmp(nm, "FLATNAME", 8)) {
            flatname = 1;
            if (i > 0 && *nmaps < maxmaps) {
                memcpy(maps[*nmaps], nm - 16, 8);
                maps[*nmaps][8] = 0;
                (*nmaps)++;
            }
        }
    }
    if (vertexes || !things || !flatname) return ALPHA_NONE;   /* a release-format WAD, or not Doom */
    if (scrinfo) return ALPHA_03;
    if (demo) return ALPHA_05;
    return ALPHA_04;
}
