/*
Copyright (C) 2026 Wiz Arts Digital

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
*/
/* sat_cart.c -- test of the RAM cartridge, run before the engine puts its heap there.
   An emulator's cartridge never fails; a real one can, if the bus timing does not suit it. */

#include "sat_cart.h"

/* every address has its own value, so a wrong address line shows too */
#define PAT(i)	(((unsigned int)(i) * 0x9E3779B1u) ^ 0x5A3CC3A5u)

static void Bad (satcart_t *t, int step, unsigned int at, unsigned int want, unsigned int got)
{
	if (!t->errors)
	{
		t->step = step;
		t->at = at;
		t->want = want;
		t->got = got;
	}
	t->errors++;
}

void SatCart_Test (volatile unsigned int *base, int bytes, satcart_t *t)
{
	unsigned int	words = bytes / 4, i, j, k, want, got, seed;
	volatile unsigned char	*b;
	volatile unsigned short	*h;

	t->errors = t->step = 0;
	t->at = t->want = t->got = 0;

	/* 1: short bursts of write and read back, the way the game uses it */
	for (i = 0 ; i < 4096 && t->errors < SATCART_MAXERR ; i++)
	{
		j = (i * 257) % words;
		base[j] = PAT(j);
		got = base[j];
		if (got != PAT(j))
			Bad (t, 1, j*4, PAT(j), got);
	}

	/* 2: all of it, written first and read after */
	for (i = 0 ; i < words && t->errors < SATCART_MAXERR ; i++)
		base[i] = PAT(i);
	for (i = 0 ; i < words && t->errors < SATCART_MAXERR ; i++)
	{
		got = base[i];
		if (got != PAT(i))
			Bad (t, 2, i*4, PAT(i), got);
	}

	/* 3: jumping around, reads and writes mixed */
	seed = 12345;
	for (i = 0 ; i < 120000 && t->errors < SATCART_MAXERR ; i++)
	{
		seed = seed * 1664525u + 1013904223u;
		j = (seed >> 8) % words;
		want = PAT(j);
		got = base[j];
		if (got != want)
			Bad (t, 3, j*4, want, got);
		base[j] = ~want;
		k = (j + 5) % words;
		got = base[k];
		if (got != PAT(k))
			Bad (t, 3, k*4, PAT(k), got);
		got = base[j];
		if (got != ~want)
			Bad (t, 3, j*4, ~want, got);
		base[j] = want;
	}

	/* 4: single bytes and halves must not disturb their neighbours */
	for (i = 0 ; i < 20000 && t->errors < SATCART_MAXERR ; i++)
	{
		j = (i * 7919) % words;
		want = PAT(j);
		b = (volatile unsigned char *)&base[j];
		h = (volatile unsigned short *)&base[j];
		b[i & 3] = b[i & 3] ^ 0xFF;
		h[(i >> 2) & 1] = h[(i >> 2) & 1] ^ 0xFFFF;
		b[i & 3] = b[i & 3] ^ 0xFF;
		h[(i >> 2) & 1] = h[(i >> 2) & 1] ^ 0xFFFF;
		got = base[j];
		if (got != want)
			Bad (t, 4, j*4, want, got);
	}

	/* 5: still all there at the end (the memory has to be refreshed) */
	for (i = 0 ; i < words && t->errors < SATCART_MAXERR ; i += 3)
	{
		got = base[i];
		if (got != PAT(i))
			Bad (t, 5, i*4, PAT(i), got);
	}
}
