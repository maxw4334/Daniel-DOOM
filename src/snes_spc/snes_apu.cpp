// Daniel DOOM: runs the SNES Doom cartridge's own sound driver on an
// emulated SPC700/S-DSP (blargg's snes_spc, LGPL 2.1+).
//
// This file is the 65816 side of the conversation. It unpacks the
// driver and its modules from the cartridge and talks to the driver
// through the four APU ports the way the cartridge does. The formats
// and the handshakes were read from the DOOM-FX sources (comp.a,
// musicdrv.a, rlsound.a); the command numbers, the song table and the
// turbo buffer addresses were read from the cartridge.
//
// Copyright (C) 2026 Daniel DOOM contributors. GPLv2 or later.

#include "snes_apu.h"
#include "Snes_Spc.h"
#include "Spc_Filter.h"

#include <stdlib.h>
#include <string.h>
#include <new>

// Locations in the USA cartridge (2 MB, banks $40-$5F linear).
enum
{
	OFS_DRIVER      = 0x0ED5CD,     // MUSIC_DRIVER section
	OFS_CHUNKINDEX  = 0x0EEB96,
	NUM_MODULES     = 48,
	OFS_CHUNKLISTS  = 0x0EEBF6,
	OFS_CHUNKTABLE  = 0x0EF572,
	NUM_CHUNKS      = 371,
	OFS_TURBOTABLE  = 0x0EFCB1,
	BLAST_BASE      = 0xB807,       // BlastBufferAddress
	BLAST_SLOT      = 0x0CF9,       // per turbo sound
	BLAST_END       = 0xEBFB,       // Address+Size-3
	MAX_TURBO       = 128,
};

// Driver commands (DCOM_*), recovered from the cartridge's calls.
enum
{
	DCOM_RUN = 0x02, DCOM_START_EFFECT = 0x04, DCOM_START_SONG = 0x06,
	DCOM_RELOAD = 0x0E, DCOM_FADEIN = 0x12, DCOM_STOP_SONG = 0x1A,
	DCOM_STOP_SOUND = 0x1C, DCOM_BLAST_ADDR = 0x1E, DCOM_SLOW_BLAST = 0x22,
	DCOM_FADE_AND_STOP = 0x24, DCOM_SET_NEXT_EFFECT_VOL = 0x34,
	DCOM_ALLOCATION_MODE = 0x4A, DCOM_SETWAVEASBLAST = 0x4C,
};

#ifdef SAPU_DEBUG
#include <stdio.h>
#define DBG(...) fprintf(stderr, __VA_ARGS__)
#else
#define DBG(...)
#endif

static unsigned U16(const uint8_t *p) { return p[0] | (p[1] << 8); }

static size_t Linear(unsigned bank, unsigned addr)
{
	return ((size_t) (bank - 0x40) << 16) | addr;
}

// ---------------------------------------------------------------------
// Decompressors (comp.a). All three formats unpack from the end of the
// output back to its start.

// UnPackRL bit reader: 16-bit words read backwards, LSB first, with a
// sentinel bit marking the end of each word.
struct BitReader
{
	const uint8_t *base;
	long pos;
	unsigned acc;

	int Bit()
	{
		int b = acc & 1;
		acc >>= 1;
		if (acc == 0)
		{
			pos -= 2;
			if (pos < 0)
				return 0;
			unsigned w = U16(base + pos);
			b = w & 1;
			acc = (w >> 1) | 0x8000;
		}
		return b;
	}
	unsigned Read(int n)
	{
		unsigned v = 0;
		while (n--)
			v = (v << 1) | Bit();
		return v;
	}
};

// comp: compressed bitstream, clen bytes; out: n bytes.
static bool UnPackRL(const uint8_t *comp, long clen, uint8_t *out, long n)
{
	if (clen < 2)
		return false;
	BitReader br = { comp, clen - 2, U16(comp + clen - 2) };
	long d = n;
	while (d > 0)
	{
		long cnt, off;
		bool lit;
		if (br.Bit())
		{
			unsigned t = br.Read(2);
			if (t < 2)      { lit = false; cnt = 3 + t; off = br.Read(9 + t); }
			else if (t == 2){ lit = false; cnt = br.Read(8) + 5; off = br.Read(12); }
			else            { lit = true; cnt = br.Read(8) + 9; off = 0; }
		}
		else if (br.Bit())  { lit = false; cnt = 2; off = br.Read(8); }
		else                { lit = true; cnt = br.Read(3) + 1; off = 0; }
		if (cnt > d)
			return false;
		if (lit)
		{
			while (cnt--)
				out[--d] = (uint8_t) br.Read(8);
		}
		else
		{
			long s = d + off;
			if (s > n)
				return false;
			while (cnt--)
				out[--d] = out[--s];
		}
	}
	return true;
}

// Eclipse, stagger 1. p: after the unpacked length word.
static bool UnEclipse(const uint8_t *p, const uint8_t *end, uint8_t *out, long n)
{
	if (p >= end || p[0] != 1)
		return false;
	p++;
	long y = n;
	while (p < end)
	{
		unsigned b = *p;
		if (b & 0x80)
		{
			long len = ((b >> 3) & 15) + 3;
			long off = ((b & 7) << 8) | p[1];
			p += 2;
			y -= len;
			long s = y + off + 1;
			if (y < 0 || s + len > n)
				return false;
			for (long k = len - 1; k >= 0; k--)
				out[y + k] = out[s + k];
		}
		else if (b & 0x40)
		{
			long len = (b & 0x3f) + 1;
			y -= len;
			if (y < 0)
				return false;
			memcpy(out + y, p + 1, len);
			p += len + 1;
		}
		else if (b & 0x20)
		{
			long s = y + (b & 0x1f);
			y--;
			if (y < 0 || s >= n)
				return false;
			out[y] = out[s];
			p++;
		}
		else
		{
			long len = b & 0x1f;
			if (len == 0)
				return y == 0;
			len += 2;
			y -= len;
			if (y < 0)
				return false;
			memset(out + y, p[1], len);
			p += 2;
		}
	}
	return false;
}

// DeCompress: type word, then the format's own header.
static uint8_t *DeCompress(const uint8_t *rom, size_t romsize, size_t ofs,
                           long *outlen)
{
	if (ofs + 8 > romsize)
		return NULL;
	const uint8_t *p = rom + ofs;
	unsigned type = U16(p);
	long n = U16(p + 2);
	uint8_t *out = (uint8_t *) malloc(n ? n : 1);
	bool ok = false;
	if (type == 0)
	{
		ok = ofs + 4 + n <= romsize;
		if (ok)
			memcpy(out, p + 4, n);
	}
	else if (type == 4)
	{
		long clen = U16(p + 4) + 2;
		ok = ofs + 2 + clen <= romsize && UnPackRL(p + 2, clen, out, n);
	}
	else if (type == 8)
	{
		ok = UnEclipse(p + 4, rom + romsize, out, n);
	}
	if (!ok)
	{
		free(out);
		return NULL;
	}
	*outlen = n;
	return out;
}

// ---------------------------------------------------------------------
// Our own loader for $FFC0, written for Daniel DOOM. The driver jumps
// there to receive a new module. It speaks the usual upload protocol:
// ready = $BBAA in ports 0/1; a block starts with the address in ports
// 2/3, a command in port 1 (0 = jump there) and a kick in port 0, which
// is echoed; data bytes come in port 1 with a running serial in port 0.

static const uint8_t loader[64] =
{
	0x8F, 0xAA, 0xF4,       // FFC0 mov $F4,#$AA
	0x8F, 0xBB, 0xF5,       // FFC3 mov $F5,#$BB
	0xE4, 0xF4,             // FFC6 mov a,$F4
	0x68, 0xCC,             // FFC8 cmp a,#$CC
	0xD0, 0xFA,             // FFCA bne FFC6
	0xBA, 0xF6,             // FFCC movw ya,$F6     block start
	0xDA, 0x00,             // FFCE movw $00,ya
	0xF8, 0xF5,             // FFD0 mov x,$F5
	0xE4, 0xF4,             // FFD2 mov a,$F4
	0xC4, 0xF4,             // FFD4 mov $F4,a       echo the kick
	0xC8, 0x00,             // FFD6 cmp x,#0
	0xD0, 0x03,             // FFD8 bne FFDD
	0x1F, 0x00, 0x00,       // FFDA jmp [!$0000+x]
	0x8D, 0x00,             // FFDD mov y,#0
	0xE4, 0xF4,             // FFDF mov a,$F4       wait for serial 0
	0xD0, 0xFC,             // FFE1 bne FFDF
	0xE4, 0xF5,             // FFE3 mov a,$F5       data byte
	0xCB, 0xF4,             // FFE5 mov $F4,y
	0xD7, 0x00,             // FFE7 mov [$00]+y,a
	0xFC,                   // FFE9 inc y
	0xD0, 0x02,             // FFEA bne FFEE
	0xAB, 0x01,             // FFEC inc $01
	0xE4, 0xF4,             // FFEE mov a,$F4       read the port once
	0xC4, 0x02,             // FFF0 mov $02,a
	0x7E, 0x02,             // FFF2 cmp y,$02
	0xF0, 0xED,             // FFF4 beq FFE3        next serial: data
	0xAB, 0x02,             // FFF6 inc $02
	0x7E, 0x02,             // FFF8 cmp y,$02
	0xF0, 0xF2,             // FFFA beq FFEE        still the last echo
	0x2F, 0xCE,             // FFFC bra FFCC        anything else: new block
	0xC0, 0xFF,             // reset vector
};

struct snes_apu_s
{
	Snes_Spc spc;
	SPC_Filter filter;      // the console's analog output stage
	const uint8_t *rom;
	size_t romsize;
	uint8_t serial;         // _MDSerialNum
	int module;             // _MDModule
	struct { uint8_t bwave; uint32_t addr; uint16_t bytes; } turbo[MAX_TURBO];

	// Output of time spent waiting on the driver.
	int16_t *sink;
	long sinklen, sinkcap;
	bool record;
	bool failed;
	int timeout;

	void Advance(int pairs)
	{
		Snes_Spc::sample_t buf[512];
		while (pairs > 0)
		{
			int n = pairs > 256 ? 256 : pairs;
			spc.play(n * 2, buf);
			if (record)
			{
				filter.run(buf, n * 2);
				Keep(buf, n);
			}
			pairs -= n;
		}
	}
	void Keep(const int16_t *buf, int pairs)
	{
		if (sinklen + pairs * 2 > sinkcap)
		{
			long cap = sinkcap ? sinkcap * 2 : 65536;
			while (cap < sinklen + pairs * 2)
				cap *= 2;
			int16_t *s = (int16_t *) realloc(sink, cap * sizeof(int16_t));
			if (!s)
				return;
			sink = s;
			sinkcap = cap;
		}
		memcpy(sink + sinklen, buf, pairs * 2 * sizeof(int16_t));
		sinklen += pairs * 2;
	}
	int Port(int p) { return spc.read_port(0, p); }
	void Out(int p, int v) { spc.write_port(0, p, v & 0xff); }
	// Waits up to about a second of APU time.
	bool Wait(int p, int v)
	{
		for (int i = 0; i < 32000; i++)
		{
			if (Port(p) == (v & 0xff))
				return true;
			Advance(1);
		}
		failed = true;
		return false;
	}

	// IPL-style upload (_APUUploadInit/_APUUpload/_APUUploadRun).
	uint8_t up;
	bool UploadInit(unsigned dest)
	{
		if (!Wait(0, 0xAA) || !Wait(1, 0xBB))
			return false;
		Out(2, dest); Out(3, dest >> 8);
		Out(1, 0xCC); Out(0, 0xCC);
		up = 0;
		return Wait(0, 0xCC);
	}
	bool UploadInit2(unsigned dest)
	{
		up++;
		if (up == 0)
			up++;
		Out(2, dest); Out(3, dest >> 8);
		Out(1, up); Out(0, up);
		if (!Wait(0, up))
			return false;
		up = 0;
		return true;
	}
	bool Upload(const uint8_t *data, long n)
	{
		for (long i = 0; i < n; i++)
		{
			Out(1, data[i]);
			Out(0, up);
			if (!Wait(0, up))
			{
				DBG("upload byte %ld of %ld: port0 %02x\n", i, n, Port(0));
				return false;
			}
			up++;
		}
		return true;
	}
	bool UploadRun()
	{
		Out(2, 0x00); Out(3, 0x07);
		Out(1, 0);
		up++;
		if (up == 0)
			up++;
		Out(0, up);
		if (!Wait(0, up))
			return false;
		Out(0, 0); Out(1, 0); Out(2, 0); Out(3, 0);
		serial = 1;
		Advance(64);
		return true;
	}

	// __SendDriverCommand, then wait for the acknowledgement as
	// _SendDriverCommandL does.
	bool Command(int cmd, unsigned param)
	{
		if (!Wait(2, serial))
			return false;
		serial++;
		if (serial == 0)
			serial++;
		Out(0, param); Out(1, param >> 8);
		Out(2, serial); Out(3, cmd);
		return Wait(2, serial);
	}

	bool LoadModule(int m)
	{
		if (m < 0 || m >= NUM_MODULES)
			return false;
		const uint8_t *idx = rom + OFS_CHUNKINDEX;
		size_t list = OFS_CHUNKLISTS + U16(idx + m * 2);
		// DCOM_RELOAD: the driver drops back into its loader.
		if (!Wait(2, serial))
			return false;
		serial++;
		if (serial == 0)
			serial++;
		Out(2, serial); Out(3, DCOM_RELOAD);
		bool first = true;
		for (;;)
		{
			if (list + 2 > romsize)
				return false;
			unsigned dest = U16(rom + list);
			list += 2;
			if (dest == 0)
				break;
			if (!(first ? UploadInit(dest) : UploadInit2(dest)))
			{
				DBG("block %04x failed\n", dest);
				return false;
			}
			first = false;
			for (;;)
			{
				unsigned c = U16(rom + list);
				list += 2;
				if (c & 0x8000)
					break;
				if (c >= NUM_CHUNKS)
					return false;
				const uint8_t *t = rom + OFS_CHUNKTABLE + c * 5;
				size_t src = Linear(t[2], U16(t));
				unsigned size = U16(t + 3);
				if (size & 0x8000)
				{
					long clen = size & 0x7fff;
					if (src + 2 + clen > romsize)
						return false;
					long n = U16(rom + src);
					uint8_t *buf = (uint8_t *) malloc(n ? n : 1);
					bool ok = UnPackRL(rom + src + 2, clen, buf, n);
					DBG("chunk %u src %zx n %ld unpack %d\n", c, src, n, ok);
					ok = ok && Upload(buf, n);
					free(buf);
					if (!ok)
						return false;
				}
				else
				{
					if (src + size > romsize || !Upload(rom + src, size))
						return false;
				}
			}
		}
		if (!UploadRun())
			return false;
		module = m;
		// DCOM_RUN waits without a timeout on the real hardware.
		return Command(DCOM_RUN, 0);
	}

	bool Boot()
	{
		long blen, dlen, tlen;
		size_t end;
		uint8_t *boot = DeCompress(rom, romsize, OFS_DRIVER, &blen);
		if (!boot)
			return false;
		// The driver follows the boot code; find where the boot
		// stream ended by unpacking it again is overkill, so walk it.
		end = OFS_DRIVER + 2 + 2;
		{
			const uint8_t *p = rom + end + 1;
			for (;;)
			{
				unsigned b = *p;
				if (b & 0x80) p += 2;
				else if (b & 0x40) p += (b & 0x3f) + 2;
				else if (b & 0x20) p += 1;
				else if (b & 0x1f) p += 2;
				else { p++; break; }
			}
			end = p - rom;
		}
		uint8_t *drv = DeCompress(rom, romsize, end, &dlen);
		uint8_t *tt = DeCompress(rom, romsize, OFS_TURBOTABLE, &tlen);
		if (!drv || !tt || blen > 0x1000 || dlen > 0x8000)
		{
			free(boot); free(drv); free(tt);
			return false;
		}
		memset(turbo, 0, sizeof(turbo));
		for (long i = 0; i < MAX_TURBO && i * 6 + 6 <= tlen; i++)
		{
			const uint8_t *e = tt + i * 6;
			turbo[i].bwave = e[0];
			turbo[i].addr = e[1] | (e[2] << 8) | (e[3] << 16);
			turbo[i].bytes = U16(e + 4);
		}
		free(tt);

		// Start with the boot code already in place, as if the IPL ROM
		// had loaded it, and run it from $0700.
		static uint8_t img[0x10200];
		memset(img, 0, sizeof(img));
		memcpy(img, "SNES-SPC700 Sound File Data v0.30\x1a\x1a", 35);
		img[0x23] = 27;
		img[0x24] = 30;
		img[0x25] = 0x00; img[0x26] = 0x07;     // PC
		img[0x2B] = 0xEF;                       // SP
		memcpy(img + 0x100 + 0x0700, boot, blen);
		img[0x100 + 0xF1] = 0x00;               // ROM off, timers off
		img[0x10100 + 0x6C] = 0xE0;             // DSP FLG: reset, mute
		free(boot);
		spc.init_rom(loader);
		if (spc.load_spc(img, sizeof(img)))
		{
			free(drv);
			return false;
		}
		spc.clear_echo();

		bool ok = UploadInit(0x0700);
		DBG("init %d\n", ok);
		ok = ok && Upload(drv, dlen);
		DBG("upload %d\n", ok);
		ok = ok && UploadRun();
		DBG("run %d\n", ok);
		free(drv);
		module = -1;
		return ok && LoadModule(0);
	}
};

extern "C" {

snes_apu_t *SAPU_Open(const uint8_t *rom, size_t romsize)
{
	if (romsize < OFS_TURBOTABLE + 0x400)
		return NULL;
	// malloc and placement new: no C++ runtime needed.
	void *mem = malloc(sizeof(snes_apu_t));
	if (!mem)
		return NULL;
	snes_apu_t *a = new (mem) snes_apu_t();
	a->rom = rom;
	a->romsize = romsize;
	a->filter.set_gain(SPC_Filter::gain_unit);
	a->filter.set_bass(SPC_Filter::bass_norm);
	if (a->spc.init() || !a->Boot() || a->failed)
	{
		SAPU_Close(a);
		return NULL;
	}
	return a;
}

void SAPU_Close(snes_apu_t *a)
{
	if (a)
	{
		free(a->sink);
		a->~snes_apu_t();
		free(a);
	}
}

int SAPU_PlaySong(snes_apu_t *a, unsigned song)
{
	int m = (song >> 8) & 0xff;
	a->failed = false;
	a->Command(DCOM_STOP_SONG, 0);
	a->Command(DCOM_STOP_SOUND, 0x8080);
	a->Command(DCOM_FADE_AND_STOP, 0x7f01);
	a->Advance(256);
	if (m != a->module && !a->LoadModule(m))
		return 0;
	a->Advance(256);
	a->Command(DCOM_FADE_AND_STOP, 0x7f01);
	a->Advance(256);
	a->Command(DCOM_ALLOCATION_MODE, 1);
	a->Command(DCOM_START_SONG, song);
	a->Command(DCOM_FADEIN, 0x7f01);
	return !a->failed;
}

void SAPU_StopSong(snes_apu_t *a)
{
	a->failed = false;
	a->Command(DCOM_STOP_SONG, 0);
}

int SAPU_LoadModule(snes_apu_t *a, int module)
{
	a->failed = false;
	return a->LoadModule(module) && !a->failed;
}

int SAPU_Command(snes_apu_t *a, int cmd, unsigned param)
{
	a->failed = false;
	return a->Command(cmd, param);
}

void SAPU_Render(snes_apu_t *a, int16_t *out, int pairs)
{
	while (pairs > 0)
	{
		int n = pairs > 4096 ? 4096 : pairs;
		a->spc.play(n * 2, out);
		a->filter.run(out, n * 2);
		out += n * 2;
		pairs -= n;
	}
}

// Streams a turbo sample into blast slot 0 as _RLIRQUpdateTSound does.
static bool Blast(snes_apu_t *a, const uint8_t *data, unsigned bytes)
{
	unsigned apu = BLAST_BASE;
	unsigned done = 0;
	while (done < bytes)
	{
		// Activate turbo (_RIUTS1000).
		if (!a->Wait(2, a->serial))
			return false;
		uint8_t act = a->serial + 1;
		if (!(act & 0x80))
			act = 0x80;
		a->serial = act;
		a->Out(0, BLAST_END); a->Out(1, BLAST_END >> 8);
		a->Out(2, act); a->Out(3, DCOM_SLOW_BLAST);

		unsigned n = bytes - done;
		if (n > 111)
			n = 111;
		if (!a->Wait(2, a->serial))
			return false;
		uint8_t y = a->serial + 1;
		if (!(y & 0x80))
			y = 0x80;
		a->Out(0, apu); a->Out(1, apu >> 8);
		a->Out(2, y);
		if (!a->Wait(2, y))
			return false;
		const uint8_t *p = data + done;
		unsigned i = 0;
		while (i < n)
		{
			a->Out(0, p[i]);
			a->Out(1, i + 1 < n ? p[i + 1] : 0);
			a->Out(3, i + 2 < n ? p[i + 2] : 0);
			i += 3;
			a->Out(2, i);
			if (!a->Wait(2, i))
				return false;
		}
		// Deactivate.
		a->Out(0, 0); a->Out(1, 0);
		a->Out(2, act);
		a->serial = act;
		apu += n;
		done += n;
		a->Advance(533);     // one 60 Hz frame
	}
	return true;
}

int16_t *SAPU_RenderEffect(snes_apu_t *a, int effect, int volume,
                           long *pairs)
{
	a->failed = false;
	a->sinklen = 0;
	*pairs = 0;
	if (effect < 0 || effect >= MAX_TURBO)
		return NULL;
	if (a->turbo[effect].bwave)
	{
		size_t src = Linear(a->turbo[effect].addr >> 16,
		                    a->turbo[effect].addr & 0xffff);
		unsigned n = a->turbo[effect].bytes;
		if (src + n > a->romsize || n > BLAST_SLOT)
			return NULL;
		if (!Blast(a, a->rom + src, n))
			return NULL;
		a->Command(DCOM_BLAST_ADDR, BLAST_BASE);
		a->Command(DCOM_SETWAVEASBLAST, a->turbo[effect].bwave);
	}
	a->filter.clear();
	a->record = true;
	a->Command(DCOM_SET_NEXT_EFFECT_VOL, volume);
	a->Command(DCOM_START_EFFECT, effect);
	// Run until a quarter second of silence, up to ten seconds.
	long quiet = 0;
	for (long t = 0; t < 32000 * 10 && quiet < 8000; t += 256)
	{
		long from = a->sinklen;
		a->Advance(256);
		bool loud = false;
		for (long i = from; i < a->sinklen; i++)
			if (a->sink[i] > 64 || a->sink[i] < -64)
				loud = true;
		quiet = loud ? 0 : quiet + 256;
	}
	a->record = false;
	if (a->failed)
		return NULL;
	*pairs = a->sinklen / 2 - quiet;
	if (*pairs <= 0)
		return NULL;
	int16_t *r = a->sink;
	a->sink = NULL;
	a->sinkcap = a->sinklen = 0;
	return r;
}

int SAPU_NumEffects(snes_apu_t *a)
{
	(void) a;
	return MAX_TURBO;
}

int SAPU_IsTurbo(snes_apu_t *a, int effect)
{
	return effect >= 0 && effect < MAX_TURBO && a->turbo[effect].bwave;
}

}
