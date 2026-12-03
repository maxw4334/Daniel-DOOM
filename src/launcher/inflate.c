/* Raw DEFLATE (RFC 1951) decoder, from the Daniel DOOM press beta installer. */
#include <stddef.h>
#include <string.h>
#include "inflate.h"

typedef unsigned char u8;
typedef unsigned int u32;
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
int inflate_raw(const u8 *in, size_t inlen, u8 *out, size_t outlen) {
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

unsigned int crc32_buf(const unsigned char *p, size_t n) {
    u32 c = 0xffffffffu;
    while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1))); }
    return ~c;
}
