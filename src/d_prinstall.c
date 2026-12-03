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
//   The press release beta as id distributed it is not a WAD: DEMO.1 and
//   DEMO.2 are the two halves of a PKZIP 2.04 self-extracting archive
//   (INSTALL.BAT -> DEICE -> demo.EXE unpacked it under DOS).  This joins
//   the halves and unpacks DOOMPRES.WAD from them, byte for byte what the
//   DOS installer writes.  Contains a small RFC 1951 inflater.
//

// The inflater keeps the declarations-anywhere style it was written in.
#pragma GCC diagnostic ignored "-Wdeclaration-after-statement"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "d_prinstall.h"
#include "m_misc.h"

typedef unsigned char u8;
typedef unsigned int u32;

/* ---- inflate ---- */
typedef struct { const u8 *in; size_t inlen, pos; u32 bitbuf; int bitcnt;
                 u8 *out; size_t outlen, outpos; int err; } Inf;
typedef struct { short count[16]; short symbol[320]; } Huff;

static int bits(Inf *s, int need) {
    u32 v = s->bitbuf;
    while (s->bitcnt < need) {
        if (s->pos >= s->inlen) { s->err = 1; return 0; }
        v |= (u32)s->in[s->pos++] << s->bitcnt; s->bitcnt += 8;
    }
    s->bitbuf = v >> need; s->bitcnt -= need;
    return (int)(v & ((1u << need) - 1));
}
static int build(Huff *h, const short *len, int n) {
    short offs[16];
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int l = 1; l < 16; l++) { left <<= 1; left -= h->count[l]; if (left < 0) return -1; }
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h->count[l];
    for (int i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = (short)i;
    return left;
}
static int decode(Inf *s, const Huff *h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= bits(s, 1);
        if (s->err) return -1;
        int count = h->count[l];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
    }
    s->err = 2; return -1;
}
static const short LBASE[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const short LEXT[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const short DBASE[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const short DEXT[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

static int codes(Inf *s, const Huff *lc, const Huff *dc) {
    for (;;) {
        int sym = decode(s, lc);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (s->outpos >= s->outlen) return -1;
            s->out[s->outpos++] = (u8)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            sym -= 257;
            if (sym >= 29) return -1;
            int len = LBASE[sym] + bits(s, LEXT[sym]);
            int ds = decode(s, dc);
            if (ds < 0 || ds >= 30) return -1;
            size_t dist = (size_t)DBASE[ds] + bits(s, DEXT[ds]);
            if (s->err || dist > s->outpos || s->outpos + len > s->outlen) return -1;
            for (int i = 0; i < len; i++, s->outpos++) s->out[s->outpos] = s->out[s->outpos - dist];
        }
    }
}
static int inflate_raw(const u8 *in, size_t inlen, u8 *out, size_t outlen) {
    Inf s = {in, inlen, 0, 0, 0, out, outlen, 0, 0};
    static const u8 ORDER[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    int last;
    do {
        last = bits(&s, 1);
        int type = bits(&s, 2);
        if (s.err) return -1;
        if (type == 0) {
            s.bitbuf = 0; s.bitcnt = 0;
            if (s.pos + 4 > inlen) return -1;
            unsigned len = in[s.pos] | in[s.pos + 1] << 8, nlen = in[s.pos + 2] | in[s.pos + 3] << 8;
            s.pos += 4;
            if (len != (~nlen & 0xffff) || s.pos + len > inlen || s.outpos + len > outlen) return -1;
            memcpy(out + s.outpos, in + s.pos, len); s.pos += len; s.outpos += len;
        } else if (type == 1) {
            static Huff lc, dc; static int done;
            if (!done) {
                short l[288];
                for (int i = 0; i < 144; i++) l[i] = 8;
                for (int i = 144; i < 256; i++) l[i] = 9;
                for (int i = 256; i < 280; i++) l[i] = 7;
                for (int i = 280; i < 288; i++) l[i] = 8;
                build(&lc, l, 288);
                for (int i = 0; i < 30; i++) l[i] = 5;
                build(&dc, l, 30);
                done = 1;
            }
            if (codes(&s, &lc, &dc)) return -1;
        } else if (type == 2) {
            short l[320]; Huff lc, dc;
            int nlen = bits(&s, 5) + 257, ndist = bits(&s, 5) + 1, ncode = bits(&s, 4) + 4;
            if (s.err || nlen > 286 || ndist > 30) return -1;
            for (int i = 0; i < 19; i++) l[ORDER[i]] = i < ncode ? (short)bits(&s, 3) : 0;
            if (s.err || build(&lc, l, 19) != 0) return -1;
            for (int i = 0; i < nlen + ndist;) {
                int sym = decode(&s, &lc);
                if (sym < 0) return -1;
                if (sym < 16) { l[i++] = (short)sym; continue; }
                short v = 0; int rep;
                if (sym == 16) { if (!i) return -1; v = l[i - 1]; rep = 3 + bits(&s, 2); }
                else if (sym == 17) rep = 3 + bits(&s, 3);
                else rep = 11 + bits(&s, 7);
                if (s.err || i + rep > nlen + ndist) return -1;
                while (rep--) l[i++] = v;
            }
            if (l[256] == 0) return -1;
            int e = build(&lc, l, nlen);
            if (e < 0 || (e > 0 && nlen - lc.count[0] != 1)) return -1;
            e = build(&dc, l + nlen, ndist);
            if (e < 0 || (e > 0 && ndist - dc.count[0] != 1)) return -1;
            if (codes(&s, &lc, &dc)) return -1;
        } else return -1;
    } while (!last);
    return s.outpos == outlen ? 0 : -1;
}

static u32 crc32(const u8 *p, size_t n) {
    static u32 t[256]; static int init;
    if (!init) {
        for (u32 i = 0; i < 256; i++) { u32 c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1; t[i] = c; }
        init = 1;
    }
    u32 c = 0xffffffffu;
    while (n--) c = t[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
}

static unsigned rd16(const u8 *p) { return p[0] | p[1] << 8; }
static u32 rd32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }

static u8 *ReadAll(const char *path, size_t *n)
{
    FILE *fp = fopen(path, "rb");
    long len;
    u8 *b = NULL;

    *n = 0;
    if (fp == NULL)
    {
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    len = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (len > 0 && (b = malloc((size_t) len)) != NULL)
    {
        if (fread(b, 1, (size_t) len, fp) == (size_t) len)
        {
            *n = (size_t) len;
        }
        else
        {
            free(b);
            b = NULL;
        }
    }
    fclose(fp);
    return b;
}

static boolean WriteAll(const char *path, const u8 *data, size_t n)
{
    FILE *fp = fopen(path, "wb");
    boolean ok = fp != NULL && fwrite(data, 1, n, fp) == n;

    if (fp != NULL && fclose(fp) != 0)
    {
        ok = false;
    }
    if (!ok)
    {
        remove(path);
    }
    return ok;
}

char *D_UnpackPressBeta(const char *demo1, const char *outdir1,
                        const char *outdir2, const char **error)
{
    static char msg[300];
    char *dir = M_DirName(demo1);
    char *demo2 = M_StringDuplicate(demo1);
    char *result = NULL;
    u8 *a, *b = NULL, *z = NULL;
    size_t n1, n2 = 0, n, eocd = 0, p, delta;
    unsigned entries, e;
    u32 cdsize, cdoff;
    boolean found = false;

    *error = NULL;
    // DEMO.1 -> DEMO.2, keeping the file name's case.
    demo2[strlen(demo2) - 1] = '2';
    {
        char *probe = M_FileCaseExists(demo2);

        free(demo2);
        demo2 = probe;
    }

    a = ReadAll(demo1, &n1);
    if (demo2 != NULL)
    {
        b = ReadAll(demo2, &n2);
    }
    if (a == NULL || b == NULL)
    {
        *error = "found DEMO.1 but not DEMO.2, the second half of the "
                 "beta's installer";
        goto done;
    }

    n = n1 + n2;
    z = malloc(n);
    if (z == NULL)
    {
        *error = "out of memory";
        goto done;
    }
    memcpy(z, a, n1);
    memcpy(z + n1, b, n2);

    // End of central directory record.
    for (p = 22; p <= n && p < 22 + 65536; p++)
    {
        if (rd32(z + n - p) == 0x06054b50u)
        {
            eocd = n - p;
            found = true;
            break;
        }
    }
    if (!found)
    {
        *error = "DEMO.1 and DEMO.2 do not make up the beta's archive";
        goto done;
    }
    entries = rd16(z + eocd + 10);
    cdsize = rd32(z + eocd + 12);
    cdoff = rd32(z + eocd + 16);
    delta = eocd - cdsize - cdoff;     // self-extractor stub in front
    p = cdoff + delta;

    for (e = 0; e < entries; e++)
    {
        unsigned method, fnlen, xlen, clen;
        u32 crc, csize, usize;
        size_t loc, data;
        char name[64];
        u8 *out;
        int bad;

        if (p + 46 > n || rd32(z + p) != 0x02014b50u)
        {
            *error = "the archive in DEMO.1/DEMO.2 is damaged";
            goto done;
        }
        method = rd16(z + p + 10);
        crc = rd32(z + p + 16);
        csize = rd32(z + p + 20);
        usize = rd32(z + p + 24);
        fnlen = rd16(z + p + 28);
        xlen = rd16(z + p + 30);
        clen = rd16(z + p + 32);
        loc = rd32(z + p + 42) + delta;
        if (fnlen >= sizeof(name))
        {
            *error = "the archive in DEMO.1/DEMO.2 is damaged";
            goto done;
        }
        memcpy(name, z + p + 46, fnlen);
        name[fnlen] = '\0';
        p += 46 + fnlen + xlen + clen;

        if (strcasecmp(name, "DOOMPRES.WAD") != 0)
        {
            continue;
        }
        if (loc + 30 > n || rd32(z + loc) != 0x04034b50u)
        {
            *error = "the archive in DEMO.1/DEMO.2 is damaged";
            goto done;
        }
        data = loc + 30 + rd16(z + loc + 26) + rd16(z + loc + 28);
        if (data + csize > n)
        {
            *error = "DEMO.2 is incomplete (download it again?)";
            goto done;
        }
        out = malloc(usize ? usize : 1);
        if (out == NULL)
        {
            *error = "out of memory";
            goto done;
        }
        bad = method == 0 ? (csize != usize ? -1
                                            : (memcpy(out, z + data, usize), 0))
            : method == 8 ? inflate_raw(z + data, csize, out, usize) : -1;
        if (bad || crc32(out, usize) != crc)
        {
            free(out);
            *error = "DOOMPRES.WAD in DEMO.1/DEMO.2 is damaged "
                     "(download it again?)";
            goto done;
        }

        // Next to DEMO.1 if that folder can be written, else the other
        // folders given.
        {
            const char *dirs[3];
            int i;

            dirs[0] = dir;
            dirs[1] = outdir1;
            dirs[2] = outdir2;
            for (i = 0; i < 3 && result == NULL; ++i)
            {
                char *path;

                if (dirs[i] == NULL)
                {
                    continue;
                }
                path = M_StringJoin(dirs[i], DIR_SEPARATOR_S,
                                    "DOOMPRES.WAD", NULL);
                if (WriteAll(path, out, usize))
                {
                    result = path;
                }
                else
                {
                    free(path);
                }
            }
        }
        free(out);
        if (result == NULL)
        {
            M_snprintf(msg, sizeof(msg), "could not write DOOMPRES.WAD "
                       "into %s", dir);
            *error = msg;
        }
        goto done;
    }
    *error = "DEMO.1/DEMO.2 do not contain DOOMPRES.WAD";

done:
    free(a);
    free(b);
    free(z);
    free(demo2);
    free(dir);
    return result;
}
