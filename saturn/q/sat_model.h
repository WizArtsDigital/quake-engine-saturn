/*
Quake Engine - Sega Saturn port
sat_model.h: monsters, items, weapons and sprites. Included by sat_render.c only.

make_models.py turned id's triangle models into four sided pieces with one
small image each. The images of every model a map uses go into the VDP1's
memory when the map loads; the shapes go into the Saturn's own low RAM, which
nothing else uses. Per picture: turn the corners of the current pose to the
camera, drop the pieces that face away, sort the rest near to far.

New file, written for this port. GPL v2 or later.
*/

/* ---- supplied by main.c ---- */
extern unsigned char	*sat_lowram;		/* 1 MB */
extern void		sat_seethrough (short *xy, int image, int w, int h, int table, int order);
#define	M_LOWRAM	(1024 * 1024)

typedef struct { unsigned short v[4], img; byte w8, h; } mquad_t;
typedef struct { unsigned short verts, quads; unsigned int ofs; } mlod_t;
typedef struct
{
	unsigned short	numverts, numentries, numskins, flags;
	int		scale[3], org[3];		/* 28.4 with 12 more bits */
	unsigned int	entries, verts, lutbytes, skinbytes;
	mlod_t		lod[3];
	int		pad[6];
} mhead_t;						/* 96 bytes, as in the file */
typedef struct { short ox, oy, w, h; unsigned short img; byte w8, h8; } rsprite_t;

typedef struct { mhead_t *h; int vram; unsigned int *images; int bytes; } rmodel_t;	/* vram: address of the color tables, then the images */

#define	MF_SPRITE	0x8000
#define	MF_ROTATE	8

static rmodel_t		m_models[MAX_MODELS];
static int		m_lowused;
static int		m_weaponvram;		/* the player's weapons share this place: only one is ever seen */
static int		m_weaponin;		/* the one whose images are there now */
int			r_stat_modelvram;

static int M_LowFree (void)
{
	return M_LOWRAM - m_lowused;
}

static byte *M_LowAlloc (int bytes)
{
	byte	*p = sat_lowram + m_lowused;

	m_lowused += (bytes + 3) & ~3;
	return p;
}

#define	M_MAXENTS	96
typedef struct { edict_t *e; rmodel_t *m; int x, y, z, dist; } rent_t;
static rent_t		m_ents[M_MAXENTS];
static int		m_numents;

static short		m_light[MAX_EDICTS];	/* light level 0-15 where each thing stands, -1: not known */
static int		m_lightpos[MAX_EDICTS];
static int		m_lightbudget;
int			r_stat_ents, r_stat_entquads;

#define	M_MAXVERTS	400
static short		m_scr[M_MAXVERTS][2];
static int		m_z[M_MAXVERTS];
static byte		m_code[M_MAXVERTS];

/* ---- blood, sparks, explosions, lightning ---- */
#define	M_BURSTS	24
#define	M_BEAMS		8
#define	M_FXBURST	1000		/* part numbers from here on are bursts, ... */
#define	M_FXBEAM	2000		/* ... and beams */
typedef struct { int org[3], dir[3], color, count, kind, age, seed; } burst_t;
typedef struct { int ent, from[3], to[3], age; } rbeam_t;
static burst_t	m_bursts[M_BURSTS];
static rbeam_t	m_beams[M_BEAMS];
static int	m_nextburst, m_seed;

static void M_Swap (rmodel_t *m, int bytes)
{
#if !defined(__sh__)
	mhead_t	*h = m->h;
	int	i, j;
	mquad_t	*q;

	T_Swap2 (h, 8);
	for (i = 0; i < 10; i++) h->scale[i] = BigLong (h->scale[i]);
	if (h->flags & MF_SPRITE)
	{
		rsprite_t *s = (rsprite_t *)(h + 1);
		for (i = 0; i < h->numentries; i++) T_Swap2 (&s[i], 10);
		return;
	}
	T_Swap2 ((byte *)h + h->entries, h->numentries * 4);
	for (i = 0; i < 3; i++)
	{
		T_Swap2 (&h->lod[i], 4);
		h->lod[i].ofs = BigLong (h->lod[i].ofs);
		if (i && h->lod[i].ofs == h->lod[i-1].ofs)
			continue;
		q = (mquad_t *)((byte *)h + h->lod[i].ofs);
		for (j = 0; j < h->lod[i].quads; j++) T_Swap2 (&q[j], 10);
	}
#endif
}

/* The color tables are at the start of a model's images: mark their colors (see SAT_LUTBANK) */
static void M_MarkTables (unsigned int *p, mhead_t *h, int hud)
{
	int	i, n = hud ? h->numentries * 8 : (h->numskins ? h->numskins : 1) * 128;

	for (i = 0; i < n; i++)
		p[i] |= SAT_LUTBANK;
}

/* Load the models this map uses. Returns how much VDP1 memory they took at the top end. */
static int M_NewMap (void)
{
	typedef struct { char name[32]; int ofs, main, vram, pad; } dir_t;
	dir_t		*dir;
	int		h, i, j, k, n, head[4], total, at, mark, weapon;
	short		which[MAX_MODELS];
	unsigned int	*buf;
	volatile unsigned int *out;

	memset (m_models, 0, sizeof(m_models));
	memset (m_light, -1, sizeof(m_light));
	memset (m_bursts, 0, sizeof(m_bursts));
	memset (m_beams, 0, sizeof(m_beams));
	m_lowused = 0;
	m_numents = 0;
	if (Sys_FileOpenRead ("MODELS.DAT", &h) < 0)
		return 0;
	Sys_FileRead (h, head, 16);
	if (memcmp (head, "QMD1", 4))
		return 0;
	n = BigLong (head[1]);
	mark = Hunk_LowMark ();
	dir = Hunk_AllocName (n * sizeof(dir_t), "satmodel");
	Sys_FileRead (h, dir, n * sizeof(dir_t));
	total = weapon = m_weaponin = 0;
	for (i = 0; i < MAX_MODELS && (!i || sv.model_precache[i]); i++)
	{
		which[i] = -1;
		for (j = 0; j < n; j++)
			if (!strcmp (dir[j].name, i ? sv.model_precache[i] : "hud"))	/* number 0: the status bar */
			{
				which[i] = j;
				k = BigLong (dir[j].vram);
				if (!strncmp (dir[j].name, "progs/v_", 8))
					weapon = k > weapon ? k : weapon;
				else
					total += k;
				break;
			}
	}
	buf = Hunk_AllocName (40 * 1024, "satmodel");
	total += weapon;
	r_stat_modelvram = total;
	at = 0x7E000 - total;
	m_weaponvram = at;
	at += weapon;
	n = i;
	/* in the order of the file: the disc drive only moves forward */
	for (j = 0; ; j++)
	{
		for (i = 0, k = 0; i < n; i++)
		{
			if (which[i] < 0)
				continue;
			k = 1;
			if (which[i] == j)
				break;
		}
		if (!k)
			break;
		if (i == n)
			continue;
		which[i] = -1;
		k = BigLong (dir[j].main);
		if (m_lowused + k + 40 * 1024 > M_LOWRAM)
		{
			Con_Printf ("no room for %s\n", dir[j].name);
			continue;
		}
		m_models[i].h = (mhead_t *)(sat_lowram + m_lowused);
		m_models[i].vram = at;
		m_lowused += k;
		Sys_FileSeek (h, BigLong (dir[j].ofs));
		Sys_FileRead (h, m_models[i].h, k);
		M_Swap (&m_models[i], k);
		k = BigLong (dir[j].vram);
		if (!strncmp (dir[j].name, "progs/v_", 8))
		{
			/* kept in low RAM, copied over when the player takes this weapon */
			m_models[i].vram = m_weaponvram;
			m_models[i].images = (unsigned int *)(sat_lowram + m_lowused);
			m_models[i].bytes = k;
			m_lowused += k;
			Sys_FileRead (h, m_models[i].images, k);
			M_MarkTables (m_models[i].images, m_models[i].h, 0);
			continue;
		}
		Sys_FileRead (h, buf, k);
		M_MarkTables (buf, m_models[i].h, i == 0);
		out = (volatile unsigned int *)(sat_vram + at);
		at += k;
		for (k >>= 2, i = 0; i < k; i++)
			out[i] = buf[i];
	}
	Sys_FileClose (h);
	Hunk_FreeToLowMark (mark);
	Con_DPrintf ("models: %i KB low RAM, %i KB VDP1\n", m_lowused >> 10, total >> 10);
	return total;
}

/* How bright is it here? id's R_LightPoint: the light on the floor below. */
static int M_LightBelow (mnode_t *node, float *start, float *end)
{
	float		front, back, frac, mid[3];
	int		side, i, s, t, ds, dt, r;
	msurface_t	*surf;
	mtexinfo_t	*tex;

	for (;;)
	{
		if (node->contents < 0)
			return -1;
		/* start and end are above each other: planes that stand upright never split them */
		if (node->plane->type < 2)
		{
			node = node->children[start[node->plane->type] < node->plane->dist];
			continue;
		}
		front = DotProduct (start, node->plane->normal) - node->plane->dist;
		back = DotProduct (end, node->plane->normal) - node->plane->dist;
		side = front < 0;
		if ((back < 0) != side)
			break;
		node = node->children[side];
	}
	frac = front / (front - back);
	mid[0] = start[0];
	mid[1] = start[1];
	mid[2] = start[2] + (end[2] - start[2]) * frac;
	r = M_LightBelow (node->children[side], start, mid);
	if (r >= 0)
		return r;
	surf = r_world->surfaces + node->firstsurface;
	for (i = 0; i < node->numsurfaces; i++, surf++)
	{
		if (surf->flags & (SURF_DRAWTILED))
			continue;
		tex = surf->texinfo;
		s = DotProduct (mid, tex->vecs[0]) + tex->vecs[0][3];
		t = DotProduct (mid, tex->vecs[1]) + tex->vecs[1][3];
		if (s < surf->texturemins[0] || t < surf->texturemins[1])
			continue;
		ds = s - surf->texturemins[0];
		dt = t - surf->texturemins[1];
		if (ds > surf->extents[0] || dt > surf->extents[1])
			continue;
		if (!surf->samples)
			return 0;
		return surf->samples[(dt >> 4) * ((surf->extents[0] >> 4) + 1) + (ds >> 4)];
	}
	return M_LightBelow (node->children[!side], mid, end);
}

/* The color table to use for something standing at e: 0 bright, 15 dark. */
static int M_LightLevel (edict_t *e)
{
	int	n = NUM_FOR_EDICT (e), pos, l;
	float	end[3], start[3];

	pos = (((int)e->v.origin[0] >> 4) & 1023) << 20 | (((int)e->v.origin[1] >> 4) & 1023) << 10 | (((int)e->v.origin[2] >> 4) & 1023);
	if (m_light[n] >= 0 && (pos == m_lightpos[n] || m_lightbudget <= 0))
		return m_light[n];
	m_lightbudget--;
	m_lightpos[n] = pos;
	start[0] = end[0] = e->v.origin[0] + 0.5f;
	start[1] = end[1] = e->v.origin[1] + 0.5f;
	start[2] = e->v.origin[2] + 8;
	end[2] = start[2] - 2048;
	l = M_LightBelow (r_world->nodes, start, end);
	if (l < 0)
		l = 64;
	l += 24;				/* never quite black: you have to see what bites you */
	if (l > 255)
		l = 255;
	m_light[n] = (255 - l) >> 4;
	return m_light[n];
}

/* Slot something at p into the world's near to far order. part: what the walk gets to see. */
static int M_Slot (int part, rvert_t *at)
{
	return R_AddItem (NULL, part, at);
}

/* kind 0: sparks or blood, 1: explosion, 2: slow glitter. org in whole units, dir times 16. */
void R_Sat_Burst (int *org, int *dir, int color, int count, int kind)
{
	burst_t	*b = &m_bursts[m_nextburst];
	int	i;

	m_nextburst = (m_nextburst + 1) % M_BURSTS;
	for (i = 0; i < 3; i++)
	{
		b->org[i] = org[i] << 4;
		b->dir[i] = dir[i];
	}
	b->color = color; b->count = count; b->kind = kind;
	b->age = 1;
	b->seed = m_seed += 7919;
}

void R_Sat_Beam (int ent, int *from, int *to)
{
	int	i, best = 0;

	for (i = 0; i < M_BEAMS; i++)
	{
		if (m_beams[i].age && m_beams[i].ent == ent)
		{
			best = i;
			break;
		}
		if (!m_beams[i].age)
			best = i;
	}
	m_beams[best].ent = ent;
	m_beams[best].age = 1;
	for (i = 0; i < 3; i++)
	{
		m_beams[best].from[i] = from[i] << 4;
		m_beams[best].to[i] = to[i] << 4;
	}
}

static void M_AddFx (void)
{
	int	i;
	rvert_t	p;
	static const byte life[3] = {14, 18, 24};

	for (i = 0; i < M_BURSTS; i++)
	{
		if (!m_bursts[i].age)
			continue;
		if (++m_bursts[i].age > life[m_bursts[i].kind])
		{
			m_bursts[i].age = 0;
			continue;
		}
		p.x = m_bursts[i].org[0]; p.y = m_bursts[i].org[1]; p.z = m_bursts[i].org[2] + 16;
		M_Slot (M_FXBURST + i, &p);
	}
	for (i = 0; i < M_BEAMS; i++)
	{
		if (!m_beams[i].age)
			continue;
		if (++m_beams[i].age > 7)
		{
			m_beams[i].age = 0;
			continue;
		}
		p.x = (m_beams[i].from[0] + m_beams[i].to[0]) >> 1;
		p.y = (m_beams[i].from[1] + m_beams[i].to[1]) >> 1;
		p.z = (m_beams[i].from[2] + m_beams[i].to[2]) >> 1;
		M_Slot (M_FXBEAM + i, &p);
	}
}

/* World position (28.4) to screen. Returns the depth, 0 when it cannot be seen. */
static int M_ToScreen (int px, int py, int pz, int *sx, int *sy)
{
	int	x, y, z, k;

	px -= r_cam.x; py -= r_cam.y; pz -= r_cam.z;
	z = (px * r_fwd[0] + py * r_fwd[1] + pz * r_fwd[2]) >> 12;
	if (z < R_NEAR)
		return 0;
	x = (px * r_right[0] + py * r_right[1] + pz * r_right[2]) >> 12;
	y = (px * r_up[0] + py * r_up[1] + pz * r_up[2]) >> 12;
	k = (R_CX << 16) / z;
	*sx = R_CX + (int)(((fixed64_t)x * k) >> 16);
	*sy = R_CY - (int)(((fixed64_t)y * k) >> 16);
	if (*sx < -R_LIMIT + 32 || *sx > R_LIMIT - 32 || *sy < -R_LIMIT + 32 || *sy > R_LIMIT - 32)
		return 0;
	return z;
}

static void M_DrawBurst (burst_t *b)
{
	static const byte	fire[8] = {0x6f, 0x6d, 0x6b, 0x69, 0x67, 0x65, 0x63, 0x61};
	int			i, j, r = b->seed, p[3], x, y, z, s, c, a = b->age;
	short			xy[8] __attribute__((aligned(4)));

	for (i = 0; i < b->count && r_numquads < R_MAXQUADS; i++)
	{
		for (j = 0; j < 3; j++)
		{
			r = r * 69069 + 12345;
			s = ((r >> 16) & 255) - 128;		/* -128 .. 127 */
			if (b->kind == 1)
				p[j] = b->org[j] + ((s * a * 9) >> 4);
			else if (b->kind == 2)
				p[j] = b->org[j] + s * 4 + (j == 2 ? a * 24 : 0);
			else
				p[j] = b->org[j] + s + b->dir[j] * a * 2 / 3;
		}
		p[2] -= a * a;					/* they fall */
		z = M_ToScreen (p[0], p[1], p[2], &x, &y);
		if (!z || x < -8 || x > R_WIDTH + 8 || y < -8 || y > R_HEIGHT + 8)
			continue;
		s = (b->kind == 1 ? 36 : 16) * R_CX / z;
		if (s < 2) s = 2;
		if (s > 24) s = 24;
		c = b->kind == 1 ? fire[(a >> 1) - 1 + (i & 1) > 7 ? 7 : (a >> 1) + (i & 1) > 0 ? (a >> 1) - 1 + (i & 1) : 0] : (b->color & ~7) + ((r >> 8) & 7);
		if (!c) c = r_black;
		xy[0] = x; xy[1] = y; xy[2] = x + s; xy[3] = y; xy[4] = x + s; xy[5] = y + s; xy[6] = x; xy[7] = y + s;
		sat_flat (xy, c, r_numquads++);
	}
}

static void M_DrawBeam (rbeam_t *b)
{
	int	i, n = 10, x0, y0, x1, y1, z0, z1, w0, w1, r = b->ent * 77 + r_framestamp * 131;
	short	xy[8] __attribute__((aligned(4)));

	z0 = 0;
	for (i = 0; i <= n && r_numquads < R_MAXQUADS; i++)
	{
		int	j, p[3];

		for (j = 0; j < 3; j++)
		{
			r = r * 69069 + 12345;
			p[j] = b->from[j] + (b->to[j] - b->from[j]) * i / n;
			if (i && i < n)
				p[j] += (((r >> 16) & 255) - 128);
		}
		z1 = M_ToScreen (p[0], p[1], p[2], &x1, &y1);
		if (z0 && z1)
		{
			w0 = 32 * R_CX / z0; if (w0 < 1) w0 = 1; if (w0 > 16) w0 = 16;
			w1 = 32 * R_CX / z1; if (w1 < 1) w1 = 1; if (w1 > 16) w1 = 16;
			if ((x1 > x0 ? x1 - x0 : x0 - x1) > (y1 > y0 ? y1 - y0 : y0 - y1))
			{
				xy[0] = x0; xy[1] = y0 - w0; xy[2] = x1; xy[3] = y1 - w1; xy[4] = x1; xy[5] = y1 + w1; xy[6] = x0; xy[7] = y0 + w0;
			}
			else
			{
				xy[0] = x0 - w0; xy[1] = y0; xy[2] = x1 - w1; xy[3] = y1; xy[4] = x1 + w1; xy[5] = y1; xy[6] = x0 + w0; xy[7] = y0;
			}
			sat_flat (xy, i & 1 ? 254 : 244, r_numquads++);
		}
		x0 = x1; y0 = y1; z0 = z1;
	}
}

/* How far to the player's right something is (for the sound), whole units. */
int R_Sat_Side (int dx, int dy)
{
	return (dx * r_right[0] + dy * r_right[1]) >> 12;
}

/* Collect what is in view and slot it into the world's near to far list. */
static void M_AddEnts (void)
{
	int		i, j;
	edict_t		*e, *player = svs.clients[0].edict;
	rmodel_t	*m;
	rent_t		*r;
	rvert_t		p;
	short		mm[6];

	m_numents = 0;
	m_lightbudget = 2;
	e = NEXT_EDICT (sv.edicts);
	for (i = 1; i < sv.num_edicts; i++, e = NEXT_EDICT (e))
	{
		if (e->free || !*(int *)&e->v.modelindex || e == player)
			continue;
		j = (int)e->v.modelindex;
		if (j < 0 || j >= MAX_MODELS)
			continue;
		m = &m_models[j];
		if (!m->h || !e->v.model)
			continue;
		if (e->num_leafs && e->num_leafs < MAX_ENT_LEAFS)
		{
			for (j = 0; j < e->num_leafs; j++)
				if (r_world->leafs[e->leafnums[j] + 1].visframe == r_visframe)
					break;
			if (j == e->num_leafs)
				continue;
		}
		p.x = (int)e->v.origin[0]; p.y = (int)e->v.origin[1]; p.z = (int)e->v.origin[2];
		mm[0] = p.x - 40; mm[1] = p.y - 40; mm[2] = p.z - 40;
		mm[3] = p.x + 40; mm[4] = p.y + 40; mm[5] = p.z + 56;
		if (R_CullBox (mm))
			continue;
		if (m_numents >= M_MAXENTS || r_numpartfaces >= R_MAXPARTFACES)
			break;
		r = &m_ents[m_numents];
		r->e = e;
		r->m = m;
		r->x = (int)(e->v.origin[0] * 16.0f);
		r->y = (int)(e->v.origin[1] * 16.0f);
		r->z = (int)(e->v.origin[2] * 16.0f);

		/* its place: the middle of the thing, a bit above the floor */
		p.x = r->x; p.y = r->y; p.z = r->z;
		if (m->h->flags == 0 && m->h->numverts == 8)
		{
			p.x += 16 << 4; p.y += 16 << 4; p.z += 12 << 4;	/* boxes have their origin in a corner */
		}
		else
			p.z += 4 << 4;
		r->dist = M_Slot (m_numents++, &p);
	}
	r_stat_ents = m_numents;
	M_AddFx ();
}

/*
Draw one pose. mat: the model's axes seen from the camera (2.12), pos: its
origin in camera space (28.4).
*/
static void M_DrawPose (rmodel_t *m, int lod, int frame, int skin, int light, int mat[3][3], int *pos, int znear)
{
	static short	next[600], bucket[64];
	static byte	order4[4] = {0, 1, 2, 3};
	mhead_t		*h = m->h;
	unsigned short	*en;
	byte		*v;
	mquad_t		*q, *quads;
	int		i, j, n, x, y, z, k, a[3][3], t[3], zmin, zmax, shift, table, base, c0, c1, c2, c3, ax, ay, bx, by;
	short		xy[8] __attribute__((aligned(4)));

	if (frame < 0 || frame >= h->numentries)
		frame = 0;
	en = (unsigned short *)((byte *)h + h->entries) + frame * 2;
	frame = en[0];
	if (en[1] > 1)
		frame += (r_framestamp / 3) % en[1];
	v = (byte *)h + h->verts + frame * h->numverts * 3;
	n = h->lod[lod].verts;

	for (i = 0; i < 3; i++)
	{
		t[i] = pos[i] << 12;
		for (j = 0; j < 3; j++)
		{
			a[i][j] = (int)(((fixed64_t)mat[i][j] * h->scale[j]) >> 12);
			t[i] += (int)(((fixed64_t)mat[i][j] * h->org[j]) >> 12);
		}
	}
	zmin = 1 << 30;
	zmax = 0;
	for (i = 0; i < n; i++, v += 3)
	{
		x = v[0]; y = v[1]; k = v[2];
		z = (t[2] + a[2][0] * x + a[2][1] * y + a[2][2] * k) >> 12;
		j = (t[1] + a[1][0] * x + a[1][1] * y + a[1][2] * k) >> 12;
		x = (t[0] + a[0][0] * x + a[0][1] * y + a[0][2] * k) >> 12;
		m_z[i] = z;
		if (z < znear)
		{
			m_code[i] = 16;
			continue;
		}
		R_DIVSTART (R_CX << 16, z);
		if (z < zmin) zmin = z;
		if (z > zmax) zmax = z;
		k = R_DIVEND ();
		x = R_CX + (int)(((fixed64_t)x * k) >> 16);
		y = R_CY - (int)(((fixed64_t)j * k) >> 16);
		k = 0;
		if (x < 0) k |= 1;
		if (x >= R_WIDTH) k |= 2;
		if (y < 0) k |= 4;
		if (y >= R_HEIGHT) k |= 8;
		if (x < -R_LIMIT || x > R_LIMIT || y < -R_LIMIT || y > R_LIMIT)
			k |= 16;
		m_code[i] = k;
		m_scr[i][0] = x;
		m_scr[i][1] = y;
	}
	if (!zmax)
		return;
	for (shift = 0; ((zmax - zmin) >> shift) > 63; shift++)
		;

	memset (bucket, -1, sizeof(bucket));
	quads = (mquad_t *)((byte *)h + h->lod[lod].ofs);
	for (i = 0, q = quads; i < h->lod[lod].quads; i++, q++)
	{
		c0 = m_code[q->v[0]]; c1 = m_code[q->v[1]]; c2 = m_code[q->v[2]]; c3 = m_code[q->v[3]];
		if ((c0 | c1 | c2 | c3) & 16)
			continue;
		if (c0 & c1 & c2 & c3)
			continue;
		/* which way does it face? from its two diagonals */
		ax = m_scr[q->v[2]][0] - m_scr[q->v[0]][0];
		ay = m_scr[q->v[2]][1] - m_scr[q->v[0]][1];
		if (q->v[2] == q->v[3])
		{
			bx = m_scr[q->v[2]][0] - m_scr[q->v[1]][0];
			by = m_scr[q->v[2]][1] - m_scr[q->v[1]][1];
		}
		else
		{
			bx = m_scr[q->v[3]][0] - m_scr[q->v[1]][0];
			by = m_scr[q->v[3]][1] - m_scr[q->v[1]][1];
		}
		if (ax * by - ay * bx <= 0)
			continue;
		z = (m_z[q->v[0]] + m_z[q->v[1]] + m_z[q->v[2]] + m_z[q->v[3]]) >> 2;
		z = (z - zmin) >> shift;
		if (z < 0) z = 0;
		if (z > 63) z = 63;
		next[i] = bucket[z];
		bucket[z] = i;
	}

	if (skin < 0 || skin >= h->numskins)
		skin = 0;
	table = (m->vram + (skin << 9) + (light << 5)) >> 3;
	base = (m->vram + h->lutbytes + skin * h->skinbytes) >> 3;
	for (z = 0; z < 64; z++)
		for (i = bucket[z]; i >= 0; i = next[i])
		{
			if (r_numquads >= R_MAXQUADS)
				return;
			q = &quads[i];
			for (j = 0; j < 4; j++)
				((int *)xy)[j] = *(int *)m_scr[q->v[j]];
			sat_textured (xy, base + q->img, q->w8 << 3, q->h, table, r_numquads++);
			r_stat_entquads++;
		}
}

static void M_DrawSprite (rmodel_t *m, rent_t *r, int *pos)
{
	rsprite_t	*s;
	int		k, x0, x1, y0, y1, f;
	short		xy[8] __attribute__((aligned(4)));

	if (pos[2] < R_NEAR || r_numquads >= R_MAXQUADS)
		return;
	f = (int)r->e->v.frame;
	if (f < 0 || f >= m->h->numentries)
		f = 0;
	s = (rsprite_t *)(m->h + 1) + f;
	k = (R_CX << 16) / pos[2];
	x0 = R_CX + (int)(((fixed64_t)(pos[0] + s->ox * 16) * k) >> 16);
	x1 = R_CX + (int)(((fixed64_t)(pos[0] + (s->ox + s->w) * 16) * k) >> 16);
	y0 = R_CY - (int)(((fixed64_t)(pos[1] + s->oy * 16) * k) >> 16);
	y1 = R_CY - (int)(((fixed64_t)(pos[1] + (s->oy - s->h) * 16) * k) >> 16);
	if (x0 < -R_LIMIT) x0 = -R_LIMIT;
	if (x1 > R_LIMIT) x1 = R_LIMIT;
	if (y0 < -R_LIMIT) y0 = -R_LIMIT;
	if (y1 > R_LIMIT) y1 = R_LIMIT;
	if (x1 < 0 || x0 >= R_WIDTH || y1 < 0 || y0 >= R_HEIGHT)
		return;
	xy[0] = x0; xy[1] = y0; xy[2] = x1; xy[3] = y0; xy[4] = x1; xy[5] = y1; xy[6] = x0; xy[7] = y1;
	sat_seethrough (xy, ((m->vram + 512) >> 3) + s->img, s->w8 << 3, s->h8, m->vram >> 3, r_numquads++);
}

/* Is it behind something? Asked when its turn comes. */
static int M_EntHidden (int part)
{
	rent_t	*r = &m_ents[part];
	int	dx, dy, dz, pos[3];

	if (part >= M_FXBURST)
		return 0;
	dx = r->x - r_cam.x; dy = r->y - r_cam.y; dz = r->z - r_cam.z;
	pos[0] = (dx * r_right[0] + dy * r_right[1] + dz * r_right[2]) >> 12;
	pos[1] = (dx * r_up[0] + dy * r_up[1] + dz * r_up[2]) >> 12;
	pos[2] = (dx * r_fwd[0] + dy * r_fwd[1] + dz * r_fwd[2]) >> 12;
	/* behind something? The box M_AddEnts gives it, a bit wider: whichever way he looks */
	if (pos[2] > 80 << 4)
	{
		int	w, h, x, y;

		dx = (R_CX << 12) / pos[2];
		dy = (R_CX << 12) / (pos[2] - (57 << 4));		/* its near side is bigger */
		x = pos[0] < 0 ? -pos[0] : pos[0];
		y = pos[1] < 0 ? -pos[1] : pos[1];
		w = ((57 << 4) * dy + x * (dy - dx)) >> 12;
		h = ((70 << 4) * dy + y * (dy - dx)) >> 12;
		x = R_CX + (pos[0] * dx >> 12);
		y = R_CY - (pos[1] * dx >> 12);
		if (C_BoxHidden (x - w, y - h, x + w, y + h))
			return 1;
	}
	return 0;
}

static void M_DrawEnt (int part)
{
	rent_t		*r = &m_ents[part];
	rmodel_t	*m;
	int		i, dx, dy, dz, pos[3], mat[3][3], yaw, pitch, sy, cy, sp, cp, ax[3][3], *row, lod, big;

	if (part >= M_FXBEAM)
	{
		M_DrawBeam (&m_beams[part - M_FXBEAM]);
		return;
	}
	if (part >= M_FXBURST)
	{
		M_DrawBurst (&m_bursts[part - M_FXBURST]);
		return;
	}
	m = r->m;
	dx = r->x - r_cam.x; dy = r->y - r_cam.y; dz = r->z - r_cam.z;
	pos[0] = (dx * r_right[0] + dy * r_right[1] + dz * r_right[2]) >> 12;
	pos[1] = (dx * r_up[0] + dy * r_up[1] + dz * r_up[2]) >> 12;
	pos[2] = (dx * r_fwd[0] + dy * r_fwd[1] + dz * r_fwd[2]) >> 12;
	if (m->h->flags & MF_SPRITE)
	{
		M_DrawSprite (m, r, pos);
		return;
	}
	yaw = (m->h->flags & MF_ROTATE) ? (r_framestamp * 10 / 3) % 360 : (int)r->e->v.angles[1];
	pitch = -(int)r->e->v.angles[0];
	sy = R_SIN (yaw); cy = R_COS (yaw);
	if (pitch)
	{
		sp = R_SIN (pitch); cp = R_COS (pitch);
	}
	else
	{
		sp = 0; cp = 4096;
	}
	/* the model's x axis points forward, y left, z up */
	ax[0][0] = (cp * cy) >> 12; ax[1][0] = (cp * sy) >> 12; ax[2][0] = -sp;
	ax[0][1] = -sy;             ax[1][1] = cy;              ax[2][1] = 0;
	ax[0][2] = (sp * cy) >> 12; ax[1][2] = (sp * sy) >> 12; ax[2][2] = cp;
	for (i = 0; i < 3; i++)
	{
		row = i == 0 ? r_right : i == 1 ? r_up : r_fwd;
		mat[i][0] = (row[0] * ax[0][0] + row[1] * ax[1][0] + row[2] * ax[2][0]) >> 12;
		mat[i][1] = (row[0] * ax[0][1] + row[1] * ax[1][1] + row[2] * ax[2][1]) >> 12;
		mat[i][2] = (row[0] * ax[0][2] + row[1] * ax[1][2] + row[2] * ax[2][2]) >> 12;
	}
	big = m->h->lod[0].quads > 80;
	i = pos[2] >> 4;
	lod = i < (big ? 170 : 220) ? 0 : i < 480 ? 1 : 2;
	M_DrawPose (m, lod, (int)r->e->v.frame, (int)r->e->v.skin, M_LightLevel (r->e), mat, pos, R_NEAR);
}

/* The weapon in the player's hands: drawn first, it is nearer than anything. */
int	r_weapon_model, r_weapon_frame, r_weapon_bob;	/* sat_player.c */

static void M_DrawWeapon (void)
{
	static int	mat[3][3] = {{0, -4096, 0}, {0, 0, 4096}, {4096, 0, 0}};
	int		pos[3];

	if (r_weapon_model <= 0 || r_weapon_model >= MAX_MODELS || !m_models[r_weapon_model].h)
		return;
	if (m_weaponin != r_weapon_model)
	{
		rmodel_t		*m = &m_models[r_weapon_model];
		volatile unsigned int	*out = (volatile unsigned int *)(sat_vram + m->vram);
		int			i;

		m_weaponin = r_weapon_model;
		for (i = 0; i < m->bytes >> 2; i++)
			out[i] = m->images[i];
	}
	pos[0] = 0;
	pos[1] = 0;
	pos[2] = r_weapon_bob;
	m_lightbudget = 1;
	M_DrawPose (&m_models[r_weapon_model], 0, r_weapon_frame, 0, M_LightLevel (svs.clients[0].edict), mat, pos, 2 << 4);
}

/* ---- status bar ---- */
typedef struct { int health, armor, armortype, ammo, ammotype, face, hurt, keys, tint; } hud_t;
extern int	QSat_Hud (hud_t *h);			/* sat_events.c */
int		r_hud_tint;

static void H_Pic (int n, int x, int y)
{
	rsprite_t	*s = (rsprite_t *)(m_models[0].h + 1) + n;
	short		xy[8] __attribute__((aligned(4)));

	xy[0] = xy[6] = x; xy[1] = xy[3] = y;
	xy[2] = xy[4] = x + s->w * 2 - 1; xy[5] = xy[7] = y + s->h * 2 - 1;
	sat_seethrough (xy, (m_models[0].vram >> 3) + s->img, s->w8 << 3, s->h8, (m_models[0].vram >> 3) + n * 4, r_numquads++);
}

static void H_Number (int v, int x, int y, int red)
{
	int	d = 100, on = 0;

	if (v > 999) v = 999;
	for (; d; d /= 10, x += 48)
	{
		if (v / d % 10 || on || d == 1)
		{
			H_Pic (v / d % 10 + (red ? 10 : 0), x, y);
			on = 1;
		}
	}
}

static void M_DrawHud (void)
{
	hud_t	h;

	r_hud_tint = 0;
	if (!m_models[0].h || !QSat_Hud (&h))
		return;
	r_hud_tint = h.tint;
	if (h.armor > 0 && h.armortype)
	{
		H_Pic (20 + h.armortype - 1, 24, 360);
		H_Number (h.armor, 76, 360, h.armor <= 25);
	}
	H_Pic (h.face >= 5 ? 37 + h.face - 5 : (h.hurt ? 32 : 27) + h.face, 24, 416);
	H_Number (h.health, 76, 416, h.health <= 25);
	if (h.ammotype)
	{
		H_Pic (23 + h.ammotype - 1, 484, 416);
		H_Number (h.ammo, 536, 416, h.ammo <= 10);
	}
	if (h.keys & 1) H_Pic (40, 640, 372);
	if (h.keys & 2) H_Pic (41, 600, 372);
}

int QSat_LowUsed (void)
{
	return m_lowused;
}
