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
/* sat_pack.c -- loading from a real disc.

   A map needs about 170 reads from four files. On a disc every jump between them costs a
   quarter of a second, and the jumps took longer than the reading. So each map has a file
   (START.LOD, E1M1.LOD ...) with everything it reads, in the order it reads it, made by
   tools/satmap/make_loads.py. The engine still asks for "these bytes of PAK0.PAK"; if the
   map's file has them they come from there, if not from the original file. */

#include "sat_pack.h"

#define MAXRECS		512
#define MAXFILES	8

typedef struct { unsigned int offset, count, pos; } rec_t;	/* offset: the file's number in the top 4 bits */

static struct { char name[12]; int size; }	p_files[MAXFILES];
static rec_t	p_recs[MAXRECS];
static int	p_numfiles, p_numrecs, p_next;
static char	p_name[16];
int		sat_pack_hits, sat_pack_misses;

static unsigned int Big (unsigned int v)
{
#if defined(__sh__)
	return v;
#else
	return v >> 24 | (v >> 8 & 0xff00) | (v << 8 & 0xff0000) | v << 24;
#endif
}

static int Same (const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

/* "e1m1": from now on its file is asked first */
void sat_pack_map (const char *map)
{
	unsigned int	head[4];
	char		name[16];
	int		i;

	for (i = 0 ; i < 8 && map[i] ; i++)
		name[i] = map[i] >= 'a' && map[i] <= 'z' ? map[i] - 32 : map[i];
	name[i++] = '.'; name[i++] = 'L'; name[i++] = 'O'; name[i++] = 'D'; name[i] = 0;
	sat_pack_hits = sat_pack_misses = 0;
	if (Same (name, p_name) && p_numrecs)
	{
		p_next = 0;
		return;
	}
	p_numrecs = p_numfiles = p_next = 0;
	for (i = 0 ; i < 16 ; i++)
		p_name[i] = name[i];
	if (disc_size (name) < 0 || disc_read (name, 0, head, 16) != 16 || Big (head[0]) != 0x534C4F44)
		return;
	if (Big (head[1]) > MAXFILES || Big (head[2]) > MAXRECS)
		return;
	if (disc_read (name, 16, p_files, sizeof(p_files)) != sizeof(p_files))
		return;
	i = Big (head[2]) * sizeof(rec_t);
	if (disc_read (name, 16 + sizeof(p_files), p_recs, i) != i)
		return;
	p_numfiles = Big (head[1]);
	p_numrecs = Big (head[2]);
#if !defined(__sh__)
	for (i = 0 ; i < p_numfiles ; i++)
		p_files[i].size = Big (p_files[i].size);
	for (i = 0 ; i < p_numrecs ; i++)
	{
		p_recs[i].offset = Big (p_recs[i].offset);
		p_recs[i].count = Big (p_recs[i].count);
		p_recs[i].pos = Big (p_recs[i].pos);
	}
#endif
}

static int FileNumber (const char *name)
{
	int	i;

	for (i = 0 ; i < p_numfiles ; i++)
		if (Same (name, p_files[i].name))
			return i;
	return -1;
}

int sat_cd_open (char *name)
{
	int	i = FileNumber (name);

	return i >= 0 ? p_files[i].size : disc_size (name);
}

int sat_cd_read (char *name, int offset, void *dest, int count)
{
	int		f = FileNumber (name), i, k;
	unsigned int	key;
	rec_t		*r;

	if (f >= 0)
	{
		key = (unsigned int)f << 28 | offset;
		for (k = 0, i = p_next ; k < p_numrecs ; k++, i++)
		{
			if (i == p_numrecs)
				i = 0;
			r = &p_recs[i];
			if (r->offset != key || r->count < (unsigned int)count)
				continue;
			p_next = i + 1 == p_numrecs ? 0 : i + 1;
			sat_pack_hits++;
			return disc_read (p_name, r->pos, dest, count);
		}
	}
	sat_pack_misses++;
	return disc_read (name, offset, dest, count);
}
