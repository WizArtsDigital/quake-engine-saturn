/*
Quake Engine - Sega Saturn port
sat_sound.c: sound effects.

Takes the place of id's sound mixer. The Saturn's sound chip mixes 32 sounds
by itself: this file decides which sound plays on which of its channels, how
loud, and from which side. Rules for who may interrupt whom are id's.

New file, written for this port. GPL v2 or later.
*/
#include "quakedef.h"

/* ---- supplied by main.c ---- */
extern int	sat_snd_ready;
extern void	sat_snd_put (int at, void *data, int bytes);	/* into sound memory */
extern void	sat_snd_play (int slot, int at, int samples, int loop, int half, int volume, int pan);
extern void	sat_snd_level (int slot, int volume, int pan);	/* volume 0-255, pan -15 left .. 15 right */
extern void	sat_snd_stop (int slot);

#define	S_BASE		0x1000			/* the first 4 KB belong to the sound CPU */
#define	S_ROOM		(0x7F000 - S_BASE)
#define	S_DYNAMIC	22			/* channels 0-21: things that happen */
#define	S_STATICS	6			/* channels 22-27: the nearest humming and dripping things */
#define	S_AMBIENT	28			/* 28, 29: wind and water of the place */
#define	S_MAXSTATIC	96

typedef struct { int at, samples, loop, half, ms; } sfx2_t;
static sfx2_t	s_sfx[MAX_SOUNDS + 16];

typedef struct { int ent, channel, sfx, org[3], vol, atten, end; } chan2_t;
static chan2_t	s_chan[S_DYNAMIC];

typedef struct { int sfx, org[3], vol, atten; } stat2_t;
static stat2_t	s_static[S_MAXSTATIC];
static int	s_numstatic;
static int	s_staticon[S_STATICS];		/* which static plays on this channel, -1 none */
static int	s_ambient[2], s_ambientvol[2];
static int	s_serial = -1, s_clock;

extern int	sat_map_serial;
extern int	r_sound_yaw, r_sound_org[3], r_sound_ambient[2];	/* the renderer's camera, whole units */

/* sounds the PC client plays by itself */
static char	*s_own[] = {"wizard/hit.wav", "hknight/hit.wav", "weapons/tink1.wav", "weapons/ric1.wav",
			"weapons/ric2.wav", "weapons/ric3.wav", "weapons/r_exp3.wav", "ambience/water1.wav", "ambience/wind2.wav"};
#define	S_NUMOWN	9

/*
Not every map's sounds fit, even at half quality: the Saturn has 512 KB for
them. What fights comes first, then doors and the like, then the humming of the
place, and last what is rarely heard.
*/
static int SatS_Rank (char *name)
{
	static char	*last[] = {"items/suit", "items/damage", "items/inv", "items/protect", "misc/r_tele", "misc/power",
				"misc/runekey", "player/h2odeath", "player/death3", "player/death4", "player/death5",
				"player/drown", "player/lburn", "player/inlava", "doors/rune", "weapons/lstart", "weapons/lhit"};
	static char	*place[] = {"doors/", "plats/", "misc/", "player/gasp", "player/h2o", "player/inh2o"};
	int		i;

	for (i = 0; i < sizeof(last) / sizeof(last[0]); i++)
		if (!strncmp (name, last[i], strlen (last[i])))
			return 3;
	if (!strncmp (name, "ambience/", 9))
		return 2;
	for (i = 0; i < sizeof(place) / sizeof(place[0]); i++)
		if (!strncmp (name, place[i], strlen (place[i])))
			return 1;
	return 0;
}

/* Called for every map: put its sounds into sound memory. */
void SatS_NewMap (void)
{
	typedef struct { char name[40]; int ofs, full, half, loop, samples, pad; } dir_t;
	dir_t	*dir;
	int	h, i, j, n, head[4], mark, total, best, at, k, got, rank, left = 0;
	short	want[MAX_SOUNDS + 16];
	byte	*usehalf, *buf;
	char	*name;

	s_serial = sat_map_serial;
	for (i = 0; i < 30; i++)
		sat_snd_stop (i);
	memset (s_sfx, 0, sizeof(s_sfx));
	memset (s_chan, 0, sizeof(s_chan));
	memset (s_staticon, -1, sizeof(s_staticon));
	s_ambientvol[0] = s_ambientvol[1] = -1;
	if (!sat_snd_ready || Sys_FileOpenRead ("SOUNDS.DAT", &h) < 0)
		return;
	Sys_FileRead (h, head, 16);
	if (memcmp (head, "QSN1", 4))
		return;
	n = BigLong (head[1]);
	mark = Hunk_LowMark ();
	dir = Hunk_AllocName (n * sizeof(dir_t), "satsound");
	usehalf = Hunk_AllocName (n, "satsound");
	buf = Hunk_AllocName (16384, "satsound");
	Sys_FileRead (h, dir, n * sizeof(dir_t));
	total = 0;
	for (i = 0; i < MAX_SOUNDS + S_NUMOWN; i++)
	{
		want[i] = -1;
		if (i == 0)
			continue;
		name = i < MAX_SOUNDS ? sv.sound_precache[i] : s_own[i - MAX_SOUNDS];
		if (!name || !name[0])
			continue;
		for (j = 0; j < n; j++)
			if (!strcmp (dir[j].name, name))
				break;
		if (j == n)
			continue;
		want[i] = j;
		if (!usehalf[j])
		{
			usehalf[j] = 1;			/* 1: wanted, 2: wanted, small version */
			total += BigLong (dir[j].full);
			if (BigLong (dir[j].samples) > 65000)
			{
				usehalf[j] = 2;
				total += BigLong (dir[j].half) - BigLong (dir[j].full);
			}
		}
	}
	/* too much: the longest ones first give up half of their samples */
	while (total > S_ROOM)
	{
		best = -1;
		for (j = 0; j < n; j++)
			if (usehalf[j] == 1 && (best < 0 || BigLong (dir[j].full) > BigLong (dir[best].full)))
				best = j;
		if (best < 0)
			break;
		usehalf[best] = 2;
		total += BigLong (dir[best].half) - BigLong (dir[best].full);
	}
	at = S_BASE;
	for (rank = 0; rank < 4; rank++)
	for (j = 0; j < n; j++)
	{
		int	len, half, loop;

		if (!usehalf[j] || SatS_Rank (dir[j].name) != rank)
			continue;
		half = usehalf[j] == 2;
		len = BigLong (half ? dir[j].half : dir[j].full);
		if (at + len > S_BASE + S_ROOM)
		{
			left++;
			Con_DPrintf ("no room for %s\n", dir[j].name);
			continue;
		}
		loop = BigLong (dir[j].loop);
		for (i = 1; i < MAX_SOUNDS + S_NUMOWN; i++)
			if (want[i] == j)
			{
				s_sfx[i].at = at;
				s_sfx[i].half = half;
				s_sfx[i].samples = BigLong (dir[j].samples) >> half;
				if (s_sfx[i].samples > 65535)	/* all the chip can count */
					s_sfx[i].samples = 65535;
				s_sfx[i].loop = loop < 0 ? -1 : loop >> half;
				s_sfx[i].ms = BigLong (dir[j].samples) / 11 + 1;
			}
		Sys_FileSeek (h, BigLong (dir[j].ofs) + (half ? BigLong (dir[j].full) : 0));
		for (k = 0; k < len; k += got)
		{
			got = len - k > 16384 ? 16384 : len - k;
			Sys_FileRead (h, buf, got);
			sat_snd_put (at + k, buf, got);
		}
		at += len;
	}
	Sys_FileClose (h);
	Hunk_FreeToLowMark (mark);
	Con_DPrintf ("sounds: %i KB, %i left out\n", at >> 10, left);
}

/* Loudness and side of a sound at org, for the player's ears. */
static int SatS_Spatial (int *org, int vol, int atten, int *pan)
{
	int	d[3], i, a, b, c, dist, side;
	float	s, co;

	for (i = 0; i < 3; i++)
		d[i] = org[i] - r_sound_org[i];
	a = d[0] < 0 ? -d[0] : d[0]; b = d[1] < 0 ? -d[1] : d[1]; c = d[2] < 0 ? -d[2] : d[2];
	if (a < b) { i = a; a = b; b = i; }
	if (a < c) { i = a; a = c; c = i; }
	dist = a + ((b + c) * 3 >> 3);			/* near enough to the real distance */
	*pan = 0;
	/* id: gone at 1000 units / attenuation. atten comes times 64. */
	vol = vol * (64000 - dist * atten) / 64000;
	if (vol <= 0)
		return 0;
	if (dist > 24 && atten)
	{
		extern int R_Sat_Side (int dx, int dy);

		side = R_Sat_Side (d[0], d[1]);		/* to the right, units */
		i = side * 10 / dist;
		*pan = i > 10 ? 10 : i < -10 ? -10 : i;
	}
	return vol;
}

/* id's S_StartSound */
void SatS_Start (int ent, int channel, int sfx, int *org, int vol, int atten)
{
	int	i, best = -1, left, bestleft = 1 << 30, pan, v;

	if (sfx <= 0 || !s_sfx[sfx].samples || s_serial != sat_map_serial)
		return;
	for (i = 0; i < S_DYNAMIC; i++)
	{
		if (channel != 0 && s_chan[i].ent == ent && s_chan[i].channel == channel && s_chan[i].sfx)
		{
			best = i;			/* always override a sound from the same place */
			break;
		}
		left = s_chan[i].sfx ? s_chan[i].end - s_clock : 0;
		if (s_chan[i].sfx && s_chan[i].ent == 1 && ent != 1 && left > 0)
			continue;			/* do not let monsters override the player */
		if (left < bestleft)
		{
			bestleft = left;
			best = i;
		}
	}
	if (best < 0)
		return;
	v = ent == 1 ? vol : SatS_Spatial (org, vol, atten, &pan);
	if (ent == 1)
		pan = 0;
	if (s_chan[best].sfx)
		sat_snd_stop (best);
	s_chan[best].sfx = 0;
	if (v <= 0 && s_sfx[sfx].loop < 0)
		return;
	s_chan[best].ent = ent;
	s_chan[best].channel = channel;
	s_chan[best].sfx = sfx;
	s_chan[best].vol = vol;
	s_chan[best].atten = atten;
	for (i = 0; i < 3; i++)
		s_chan[best].org[i] = org[i];
	s_chan[best].end = s_clock + (s_sfx[sfx].loop >= 0 ? 1 << 28 : s_sfx[sfx].ms);
	sat_snd_play (best, s_sfx[sfx].at, s_sfx[sfx].samples, s_sfx[sfx].loop, s_sfx[sfx].half, v, pan);
}

void SatS_StartOwn (int which, int *org)
{
	SatS_Start (0, 0, MAX_SOUNDS + which, org, 255, 64);
}

/* a sound that never stops: called while the map loads */
void SatS_AddStatic (float *pos, int sfx, float vol, float atten)
{
	stat2_t	*s;

	if (s_numstatic >= S_MAXSTATIC)
		return;
	s = &s_static[s_numstatic++];
	s->sfx = sfx;
	s->org[0] = pos[0]; s->org[1] = pos[1]; s->org[2] = pos[2];
	s->vol = vol * 255;
	s->atten = atten * 64;
}

void SatS_ClearStatics (void)
{
	int	i;

	s_numstatic = 0;
	for (i = 0; i < 30; i++)
		sat_snd_stop (i);
}

/* Fifteen times a second: the player moved, so everything sounds different. */
void SatS_Update (void)
{
	int	i, j, k, v, pan, vols[S_STATICS], pick[S_STATICS], pans[S_STATICS];

	s_clock += 67;
	if (!sat_snd_ready || !sv.active)
		return;
	if (s_serial != sat_map_serial)
		return;
	for (i = 0; i < S_DYNAMIC; i++)
	{
		if (!s_chan[i].sfx)
			continue;
		if (s_chan[i].end <= s_clock)
		{
			s_chan[i].sfx = 0;
			continue;
		}
		if (s_chan[i].ent == 1)
			continue;
		v = SatS_Spatial (s_chan[i].org, s_chan[i].vol, s_chan[i].atten, &pan);
		sat_snd_level (i, v, pan);
	}

	/* the loudest few of the sounds that never stop */
	if (!((s_clock / 67) & 3))
	{
		for (j = 0; j < S_STATICS; j++)
			pick[j] = -1, vols[j] = 0;
		for (i = 0; i < s_numstatic; i++)
		{
			v = SatS_Spatial (s_static[i].org, s_static[i].vol, s_static[i].atten, &pan);
			if (v < 6)
				continue;
			/* the same humming twice: only the louder one counts */
			for (j = 0; j < S_STATICS; j++)
				if (pick[j] >= 0 && s_static[pick[j]].sfx == s_static[i].sfx)
					break;
			if (j == S_STATICS)
				for (j = 0, k = 1; k < S_STATICS; k++)
					if (vols[k] < vols[j])
						j = k;
			if (v > vols[j])
			{
				vols[j] = v;
				pick[j] = i;
				pans[j] = pan;
			}
		}
		for (j = 0; j < S_STATICS; j++)
		{
			/* keep what plays already on its channel */
			for (k = 0; k < S_STATICS; k++)
				if (pick[k] >= 0 && s_staticon[j] >= 0 && s_static[pick[k]].sfx == s_static[s_staticon[j]].sfx)
					break;
			if (k < S_STATICS)
			{
				s_staticon[j] = pick[k];
				sat_snd_level (S_DYNAMIC + j, vols[k], pans[k]);
				pick[k] = -1;
			}
			else if (s_staticon[j] >= 0)
			{
				sat_snd_stop (S_DYNAMIC + j);
				s_staticon[j] = -1;
			}
		}
		for (k = 0; k < S_STATICS; k++)
		{
			if (pick[k] < 0)
				continue;
			for (j = 0; j < S_STATICS; j++)
				if (s_staticon[j] < 0)
					break;
			if (j == S_STATICS)
				break;
			i = s_static[pick[k]].sfx;
			if (!s_sfx[i].samples)
				continue;
			s_staticon[j] = pick[k];
			sat_snd_play (S_DYNAMIC + j, s_sfx[i].at, s_sfx[i].samples, s_sfx[i].loop < 0 ? 0 : s_sfx[i].loop, s_sfx[i].half, vols[k], pans[k]);
		}
	}

	/* wind and water: id's compiler noted for every room how much of it can be heard */
	for (i = 0; i < 2; i++)
	{
		sfx2_t	*s = &s_sfx[MAX_SOUNDS + 7 + i];

		v = r_sound_ambient[i] * 77 >> 8;		/* id: ambient_level 0.3 */
		if (v < 8) v = 0;
		if (!s->samples)
			continue;
		if (s_ambientvol[i] < 0)
		{
			s_ambientvol[i] = 0;
			sat_snd_play (S_AMBIENT + i, s->at, s->samples, s->loop < 0 ? 0 : s->loop, s->half, 0, 0);
		}
		if (s_ambientvol[i] < v) { s_ambientvol[i] += 7; if (s_ambientvol[i] > v) s_ambientvol[i] = v; }
		if (s_ambientvol[i] > v) { s_ambientvol[i] -= 7; if (s_ambientvol[i] < v) s_ambientvol[i] = v; }
		sat_snd_level (S_AMBIENT + i, s_ambientvol[i], 0);
	}
}
