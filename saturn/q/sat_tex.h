/*
Quake Engine - Sega Saturn port
sat_tex.h: textured drawing for the VDP1. Included by sat_render.c only.

The VDP1 stretches one whole rectangular image over four corners. So each
piece of a wall needs its own image, cut from the repeating texture.
make_satmap.py lists the pieces; the images are cut here, when a piece comes
into view, and kept in the VDP1's memory until the room is needed (the same
idea as id's surface cache). Images are 16 colors; a small color table per
texture and light level does the lighting, so one image serves every light.

Pieces close to the camera are drawn as 4 x 4 smaller ones: the VDP1 knows
nothing of perspective, and cannot draw what is behind the camera.

New file, written for this port. GPL v2 or later.
*/

/* ---- supplied by main.c ---- */
extern void		sat_textured (short *xy, int image, int w, int h, int table, int order);
extern void		sat_flat (short *xy, int color, int order);
extern unsigned char	*sat_vram;		/* VDP1 memory */
extern unsigned int	sat_ticks (void);

#if defined(__sh__)
#define	R_DIVSTART(n,d)	(*(volatile int *)0xFFFFFF00 = (d), *(volatile int *)0xFFFFFF04 = (n))
#define	R_DIVEND()	(*(volatile int *)0xFFFFFF14)
#define	R_BE32(x)	(x)
#else
static int r_quot;
#define	R_DIVSTART(n,d)	(r_quot = (n) / (d))
#define	R_DIVEND()	(r_quot)
#define	R_BE32(x)	BigLong (x)
#endif

#define	T_LUTBASE	0x10000			/* color tables: textures x 16 lights x 32 bytes */
#define	T_BASE		(0x7E000 - (T_PAGES << T_PAGEBITS))	/* images from here... */
#define	T_PAGES		52			/* ...in pages of 8 KB (ends at 0x7E000); the first ones may hold tables */
#define	T_PAGEBITS	13
#define	T_CLASSES	7			/* image sizes 128, 256 ... 8192 bytes */
#define	T_SLOTS		(T_PAGES * 64)
#define	T_NONE		0xffff
#define	T_SAFE		4			/* pictures the VDP1 may still be drawing from an image */

#define	R_NEARSPLIT	(200 << 4)		/* closer than this, long pieces are split */
#define	R_LIMIT		1000			/* the VDP1's coordinates stop at 1023 */

typedef struct { unsigned short v[4], image; byte light, pad; } tquad_t;
typedef struct { unsigned short tex, eu, ev; short st[4][2]; unsigned short pad; } timage_t;
typedef struct { unsigned int pix; byte lw, lh; unsigned short avg; } ttex_t;

static int		t_ready;
static int		t_numimages;
static unsigned int	*t_faces;
static tquad_t		*t_quads;
static timage_t		*t_images;
static ttex_t		*t_texs;
static byte		*t_pix;
static unsigned short	*t_where[2];		/* image -> slot; [1]: the version cut in 4 x 4 */

static unsigned short	t_slotimage[T_SLOTS];
static byte		t_slotkind[T_SLOTS];	/* version << 7 | detail level */
static unsigned short	t_slotused[T_SLOTS];
static signed char	t_pageclass[T_PAGES];
static unsigned short	t_hand[T_CLASSES];
static int		t_nextpage;
static int		t_firstpage;		/* pages before this one hold color tables */
static int		t_fill;			/* first picture of a map: cut everything at once */

int	r_tex_budget = 3072;			/* pixels cut per picture to sharpen images, at most */
int	r_tex_coarse = 6144;			/* more for images new in view: they start small and blurry */
#define	T_COST		192			/* what starting an image costs, in pixels */
static int	t_spent;
static int	t_full[T_CLASSES];		/* frame in which there was no room left for this size */
int	t_bias;				/* 1 to 3: this place needs too much, use less detail for what is far */
/* up to which distance each detail level is used, for each t_bias */
static const short	t_reach[4][3] = {{160, 640, 9999}, {130, 400, 1200}, {100, 270, 700}, {70, 170, 400}};
static int	t_nospace, t_failrun, t_calm;
static int	t_budget;
int	r_stat_cut, r_stat_missing, r_stat_split, r_stat_coarse;
unsigned int	r_stat_cutticks;

static void T_Swap2 (void *p, int n)
{
#if !defined(__sh__)
	unsigned short *s = p;
	for (n >>= 1; n > 0; n--, s++) *s = BigShort (*s);
#endif
}

/* Load the prepared textures of the map. Without the file the map is drawn flat. */
static void T_NewMap (char *mapname)
{
	char		name[16];
	int		i, n, h, size, *head;
	byte		*f;

	t_ready = 0;
	COM_FileBase (mapname, name);
	name[8] = 0;
	strcat (name, ".SAT");
	size = Sys_FileOpenRead (name, &h);
	if (size < 0)
		return;
	f = Hunk_AllocName (size, "sattex");
	Sys_FileRead (h, f, size);
	Sys_FileClose (h);
	head = (int *)f;
	for (i = 1; i < 16; i++)
		head[i] = BigLong (head[i]);
	if (memcmp (f, "QST1", 4) || head[1] != r_world->numsurfaces)
		return;
	t_numimages = head[3];
	t_faces = (unsigned int *)(f + head[6]);
	t_quads = (tquad_t *)(f + head[7]);
	t_images = (timage_t *)(f + head[8]);
	t_texs = (ttex_t *)(f + head[9]);
	t_pix = f + head[11];
#if !defined(__sh__)
	for (i = 0; i < head[1]; i++) t_faces[i] = BigLong (t_faces[i]);
	for (i = 0; i < head[2]; i++) T_Swap2 (&t_quads[i], 10);
	T_Swap2 (t_images, head[3] * sizeof(timage_t));
	for (i = 0; i < head[4]; i++) { t_texs[i].pix = BigLong (t_texs[i].pix); T_Swap2 (&t_texs[i].avg, 2); }
#endif
	n = head[4] * 512 / 4;
	for (i = 0; i < n; i++)
		((volatile unsigned int *)(sat_vram + T_LUTBASE))[i] = ((unsigned int *)(f + head[10]))[i];

	t_where[0] = Hunk_AllocName (t_numimages * 4, "sattex");
	t_where[1] = t_where[0] + t_numimages;
	memset (t_where[0], 0xff, t_numimages * 4);
	memset (t_slotimage, 0xff, sizeof(t_slotimage));
	memset (t_pageclass, -1, sizeof(t_pageclass));
	memset (t_hand, 0, sizeof(t_hand));
	/* the tables end somewhere in the first pages: images start after them */
	t_firstpage = (T_LUTBASE + (head[4] << 9) - T_BASE + (1 << T_PAGEBITS) - 1) >> T_PAGEBITS;
	if (t_firstpage < 0)
		t_firstpage = 0;
	t_nextpage = t_firstpage;
	t_bias = t_nospace = t_failrun = t_calm = 0;
	t_fill = 1;
	t_ready = 1;
}

/*
Once per picture. When a place needs more images than fit, drop them all and
start over with less detail far away. Go back to full detail some time after.
*/
static void T_Balance (void)
{
	int	old = t_bias, i;

	if (t_nospace)
	{
		t_calm = 0;
		if (++t_failrun > 3 && t_bias < 3)
			t_bias++;
	}
	else
	{
		t_failrun = 0;
		/* room for detail again? only when most of the pages are not in use now */
		if (t_bias && ++t_calm > 30)
		{
			int	k, idle = 0;

			t_calm = 0;
			for (i = t_firstpage; i < T_PAGES; i++)
			{
				for (k = 0; k < 64; k++)
					if ((unsigned short)(r_framestamp - t_slotused[(i << 6) + k]) < 8 && t_slotimage[(i << 6) + k] != T_NONE)
						break;
				idle += k == 64;
			}
			if (idle * 2 > T_PAGES - t_firstpage)
				t_bias--;		/* sharper from here on, no need to drop anything */
		}
	}
	t_nospace = 0;
	if (t_bias <= old)
		return;
	t_failrun = 0;
	memset (t_where[0], 0xff, t_numimages * 4);
	memset (t_slotimage, 0xff, sizeof(t_slotimage));
	memset (t_pageclass, -1, sizeof(t_pageclass));
	memset (t_hand, 0, sizeof(t_hand));
	t_nextpage = t_firstpage;
}

static void T_Forget (int slot)
{
	int	im = t_slotimage[slot];

	if (im != T_NONE && t_where[t_slotkind[slot] >> 7][im] == slot)
		t_where[t_slotkind[slot] >> 7][im] = T_NONE;
	t_slotimage[slot] = T_NONE;
}

/* Find room for an image of 128 << cls bytes. */
static int T_Alloc (int cls)
{
	int	per = 64 >> cls, pass, i, p, s, k, old, age;

	if (t_full[cls] == r_framestamp)
		return -1;		/* looked already, this very picture */

	for (pass = 0; pass < 2; pass++)
	{
		/* a free place, or an image not drawn lately, in the pages of this size */
		old = pass ? T_SAFE : 40;
		p = t_hand[cls] >> 6;
		k = t_hand[cls] & 63;
		for (i = 0; i <= T_PAGES; i++)
		{
			if (t_pageclass[p] == cls)
				for (; k < per; k++)
				{
					s = (p << 6) + k;
					age = (unsigned short)(r_framestamp - t_slotused[s]);
					if (t_slotimage[s] == T_NONE ? age > T_SAFE : age > old)
					{
						T_Forget (s);
						t_hand[cls] = s;
						return s;
					}
				}
			k = 0;
			if (++p == T_PAGES)
				p = 0;
		}
		if (!pass && t_nextpage < T_PAGES)
		{
			p = t_nextpage++;
			t_pageclass[p] = cls;
			for (k = 0; k < 64; k++)
				t_slotused[(p << 6) + k] = r_framestamp - 1000;
			t_hand[cls] = p << 6;
			return p << 6;
		}
	}
	/* take a whole page from another size */
	for (i = 0; i < T_PAGES; i++)
	{
		p = (t_hand[cls] >> 6) + i;
		if (p >= T_PAGES) p -= T_PAGES;
		if (p < t_firstpage || t_pageclass[p] == cls)
			continue;
		per = 64 >> t_pageclass[p];
		for (k = 0; k < per; k++)
			if ((unsigned short)(r_framestamp - t_slotused[(p << 6) + k]) <= T_SAFE)
				break;
		if (k < per)
			continue;
		for (k = 0; k < per; k++)
			T_Forget ((p << 6) + k);
		for (k = 0; k < 64; k++)
			t_slotused[(p << 6) + k] = r_framestamp - 1000;
		t_pageclass[p] = cls;
		t_hand[cls] = p << 6;
		return p << 6;
	}
	t_full[cls] = r_framestamp;
	return -1;
}

/*
Cut one image out of its texture into the VDP1's memory. The corners of the
piece are blended the way the VDP1 stretches the image, so any four sided
piece comes out right. strips: 1, or 4 columns stored one after the other.
*/
static void T_Cut (timage_t *im, int level, int w, int h, int strips, volatile unsigned int *out)
{
	ttex_t		*tx = &t_texs[im->tex];
	byte		*src, *row;
	int		sw, lw, lh, i, strip, x, y, sh;
	int		ls, lt, rs, rt, dls, dlt, drs, drt;	/* left and right side of the image, 16.16 */
	int		sls, slt, srs, srt, ds, dt, rcp;
	unsigned int	s, t, wm, hm, word;

	src = t_pix + tx->pix;
	lw = tx->lw; lh = tx->lh;
	for (i = 0; i < level; i++)
	{
		src += 1 << (lw + lh);
		lw--; lh--;
	}
	wm = (1 << lw) - 1;
	hm = ((1 << lh) - 1) << lw;
	sw = w / strips;
	sh = 12 - level;
	/* corners: 12.4 to 16.16 of this detail level */
	sls = im->st[0][0] << sh; slt = im->st[0][1] << sh;
	srs = im->st[1][0] << sh; srt = im->st[1][1] << sh;
	dls = ((im->st[3][0] << sh) - sls) / h; dlt = ((im->st[3][1] << sh) - slt) / h;
	drs = ((im->st[2][0] << sh) - srs) / h; drt = ((im->st[2][1] << sh) - srt) / h;
	rcp = 65536 / w;

#define	T_PIX	word = (word << 4) | src[((t >> 16) & hm) + ((s >> 16) & wm)]; s += ds; t += dt;
#define	T_PIXR	word = (word << 4) | row[(s >> 16) & wm]; s += ds;
	for (strip = 0; strip < strips; strip++)
	{
		ls = sls + (dls >> 1); lt = slt + (dlt >> 1);
		rs = srs + (drs >> 1); rt = srt + (drt >> 1);
		for (y = 0; y < h; y++)
		{
			ds = (int)(((fixed64_t)(rs - ls) * rcp) >> 16);
			dt = (int)(((fixed64_t)(rt - lt) * rcp) >> 16);
			s = ls + (ds >> 1) + ds * sw * strip;
			t = lt + (dt >> 1) + dt * sw * strip;
			if (dt > -64 && dt < 64)
			{
				/* the usual case: along a row of the texture */
				row = src + (((t >> 16) << lw) & hm);
				for (x = sw >> 3; x > 0; x--)
				{
					word = 0;
					T_PIXR T_PIXR T_PIXR T_PIXR T_PIXR T_PIXR T_PIXR T_PIXR
					*out++ = R_BE32 (word);
				}
			}
			else
			{
				t <<= lw;
				dt <<= lw;
				for (x = sw >> 3; x > 0; x--)
				{
					word = 0;
					T_PIX T_PIX T_PIX T_PIX T_PIX T_PIX T_PIX T_PIX
					*out++ = R_BE32 (word);
				}
			}
			ls += dls; lt += dlt; rs += drs; rt += drt;
		}
	}
}

static int	t_w, t_h;		/* size of the image T_Get found */

/* The size of an image at a detail level (0: every texture pixel, 1: half, 2: quarter). */
static void T_Size (timage_t *im, int level, int cut)
{
	int	w = im->eu >> level, h = im->ev >> level;

	if (cut)
	{
		w = (w + 16) & ~31;  h = (h + 4) & ~7;
		if (w < 32) w = 32;
		if (h < 8) h = 8;
	}
	else
	{
		w = (w + 4) & ~7;
		if (w < 8) w = 8;
		if (h < 1) h = 1;
	}
	if (w > 128) w = 128;
	if (h > 128) h = 128;
	t_w = w; t_h = h;
}

/* Where an image is in the VDP1's memory (address / 8), cut now if need be. -1: not this time. */
static int T_Get (int image, int level, int cut)
{
	timage_t	*im = &t_images[image];
	int		slot, have, cls, bytes;
	unsigned int	tk;

	slot = t_where[cut][image];
	if (slot != T_NONE)
	{
		have = t_slotkind[slot] & 127;
		/* one step too fine is kept: no flip-flop when walking back and forth */
		if (have == level || have == level - 1 || t_spent >= t_budget)
			goto found;
		/* too much for this picture: go as far as the time allows, sharper next time */
		for (T_Size (im, level, cut); t_spent + t_w * t_h > t_budget; T_Size (im, level, cut))
		{
			if (level + 1 >= have)
			{
				if (t_spent || level > have)
					goto found;
				break;		/* a big one, but it is first in line */
			}
			level++;
		}
	}
	else
	{
		T_Size (im, level, cut);
		if (t_spent + t_w * t_h > t_budget)
		{
			/* new in view, and no time to do it properly: a tiny version for now */
			if (t_spent >= t_budget + r_tex_coarse)
			{
				r_stat_missing++;
				return -1;
			}
			level = 3;
			T_Size (im, level, cut);
			r_stat_coarse++;
		}
	}
	for (;;)
	{
		bytes = (t_w * t_h) >> 1;
		for (cls = 0; (128 << cls) < bytes; cls++)
			;
		have = T_Alloc (cls);
		if (have >= 0 || slot != T_NONE || level >= 3)
			break;
		level++;			/* no room: a smaller version is better than none */
		T_Size (im, level, cut);
	}
	if (have < 0)
	{
		if (slot != T_NONE)
			goto found;
		t_nospace++;
		r_stat_missing++;
		return -1;
	}
	if (slot != T_NONE)
		t_slotimage[slot] = T_NONE;	/* the old one: free once the VDP1 is done with it */
	slot = have;
	tk = sat_ticks ();
	T_Cut (im, level, t_w, t_h, cut ? 4 : 1, (volatile unsigned int *)(sat_vram + T_BASE
		+ ((slot >> 6) << T_PAGEBITS) + ((slot & 63) << (7 + cls))));
	r_stat_cutticks += sat_ticks () - tk;
	r_stat_cut += t_w * t_h;
	t_spent += t_w * t_h + T_COST;
	t_slotimage[slot] = image;
	t_slotkind[slot] = cut << 7 | level;
	t_where[cut][image] = slot;
found:
	T_Size (im, t_slotkind[slot] & 127, cut);
	t_slotused[slot] = r_framestamp;
	return (T_BASE + ((slot >> 6) << T_PAGEBITS) + ((slot & 63) << (7 + t_pageclass[slot >> 6]))) >> 3;
}

/* Work out one world vertex for this frame: camera space, edge codes, screen position. */
static void R_CacheVertex (int vi)
{
	rvert_t	*v, *c;
	int	dx, dy, dz, x, y, z, code, k;

	v = &r_verts[vi];
	c = &r_vcam[vi];
	dx = v->x - r_cam.x;
	dy = v->y - r_cam.y;
	dz = v->z - r_cam.z;
	x = (dx * r_right[0] + dy * r_right[1] + dz * r_right[2]) >> 12;
	y = (dx * r_up[0] + dy * r_up[1] + dz * r_up[2]) >> 12;
	z = (dx * r_fwd[0] + dy * r_fwd[1] + dz * r_fwd[2]) >> 12;
	c->x = x; c->y = y; c->z = z;

	code = 0;
	if (z < R_NEAR) code |= 1;
	if (z + x < 0) code |= 2;
	if (z - x < 0) code |= 4;
	k = z * R_HALFH;
	dy = y * R_CX;
	if (k - dy < 0) code |= 8;
	if (k + dy < 0) code |= 16;
	r_vcode[vi] = (byte)code;

	if (!(code & 1))
	{
		/* in front of the camera: project now. One divide, two multiplies. */
		R_DIVSTART (R_CX << 16, z);
		k = R_DIVEND ();
		dx = R_CX + (int)(((fixed64_t)x * k) >> 16);
		dy = R_CY - (int)(((fixed64_t)y * k) >> 16);
		if (dx < -R_LIMIT || dx > R_LIMIT || dy < -R_LIMIT || dy > R_LIMIT)
			r_vcode[vi] = (byte)(code | 32);
		r_vscr[vi*2] = (short)dx;
		r_vscr[vi*2+1] = (short)dy;
	}
	r_vstamp[vi] = r_vertstamp;
}

static void T_Flat (short *xy, tquad_t *q)
{
	int	c;

	c = r_colormap[(q->light << 10) + t_texs[t_images[q->image].tex].avg];
	sat_flat (xy, c ? c : r_black, r_numquads++);
}

/* Draw a piece near the camera as 4 x 4 smaller ones. */
static void T_DrawSplit (tquad_t *q, int zmin)
{
	static rvert_t	g[5][5];
	static int	sx[5][5], sy[5][5];
	static byte	code[5][5];
	static const byte ci[4] = {0, 0, 1, 1}, cj[4] = {0, 1, 1, 0};
	rvert_t		*a, *b, *c, *d, *v, *n;
	int		i, j, k, m, addr, table, z, x, y, o, all, any, t, sw, sh;
	short		xy[8] __attribute__((aligned(4)));
	rvert_t		cv;

	a = &r_vcam[q->v[0]]; b = &r_vcam[q->v[1]]; c = &r_vcam[q->v[2]]; d = &r_vcam[q->v[3]];
	addr = T_Get (q->image, t_images[q->image].eu > 128 || t_images[q->image].ev > 128, 1);
	sw = t_w >> 2; sh = t_h >> 2;
	table = (T_LUTBASE + (t_images[q->image].tex << 9) + (q->light << 5)) >> 3;
	r_stat_split++;

	for (i = 0; i < 5; i++)
	{
		int lx = (a->x * (4 - i) + d->x * i) >> 2, ly = (a->y * (4 - i) + d->y * i) >> 2, lz = (a->z * (4 - i) + d->z * i) >> 2;
		int rx = (b->x * (4 - i) + c->x * i) >> 2, ry = (b->y * (4 - i) + c->y * i) >> 2, rz = (b->z * (4 - i) + c->z * i) >> 2;
		for (j = 0; j < 5; j++)
		{
			v = &g[i][j];
			v->x = x = (lx * (4 - j) + rx * j) >> 2;
			v->y = y = (ly * (4 - j) + ry * j) >> 2;
			v->z = z = (lz * (4 - j) + rz * j) >> 2;
			o = 0;
			if (z < R_NEAR) o |= 1;
			else
			{
				R_DIVSTART (R_CX << 16, z);
			}
			if (z + x < 0) o |= 2;
			if (z - x < 0) o |= 4;
			if (z * R_HALFH - y * R_CX < 0) o |= 8;
			if (z * R_HALFH + y * R_CX < 0) o |= 16;
			code[i][j] = o;
			if (!(o & 1))
			{
				k = R_DIVEND ();
				sx[i][j] = R_CX + (int)(((fixed64_t)x * k) >> 16);
				sy[i][j] = R_CY - (int)(((fixed64_t)y * k) >> 16);
			}
		}
	}

	for (i = 0; i < 4; i++)
		for (j = 0; j < 4; j++)
		{
			all = 31; any = 0;
			for (k = 0; k < 4; k++)
			{
				o = code[i + ci[k]][j + cj[k]];
				all &= o; any |= o;
			}
			if (all || r_numquads >= R_MAXQUADS)
				continue;
			for (k = 0; k < 4; k++)
			{
				int	ii = i + ci[k], jj = j + cj[k];

				if (code[ii][jj] & 1)
				{
					/* behind the camera: slide along an edge to a corner that is not */
					v = &g[ii][jj];
					m = (k + 1) & 3; o = (k + 3) & 3;
					if (code[i + ci[m]][j + cj[m]] & 1)
						m = o;
					if (code[i + ci[m]][j + cj[m]] & 1)
						m = (k + 2) & 3;
					n = &g[i + ci[m]][j + cj[m]];
					t = ((R_NEAR - v->z) << 12) / (n->z - v->z + 1);
					cv.x = v->x + (((n->x - v->x) * t) >> 12);
					cv.y = v->y + (((n->y - v->y) * t) >> 12);
					x = R_CX + cv.x * R_CX / R_NEAR;
					y = R_CY - cv.y * R_CX / R_NEAR;
				}
				else
				{
					x = sx[ii][jj];
					y = sy[ii][jj];
				}
				if (x < -R_LIMIT || x > R_LIMIT || y < -R_LIMIT || y > R_LIMIT)
				{
					/* too far off the screen for the VDP1: pull it in along the line to the middle */
					int dx = x - R_CX, dy = y - R_CY, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
					if (ay > ax) ax = ay;
					while (ax > 0x3fff) { ax >>= 1; dx >>= 1; dy >>= 1; }
					x = R_CX + dx * 640 / ax;
					y = R_CY + dy * 640 / ax;
				}
				xy[k * 2] = x;
				xy[k * 2 + 1] = y;
			}
			if (addr < 0)
				T_Flat (xy, q);
			else
				sat_textured (xy, addr + ((j * sw * t_h + i * sh * sw) >> 4), sw, sh, table, r_numquads++);
		}
}

static void T_DrawFace (msurface_t *s)
{
	unsigned int	f = t_faces[s - r_world->surfaces];
	tquad_t		*q = t_quads + (f >> 8);
	int		n, i, vi, all, any, zmin, zmax, z, level, addr;
	short		xy[8] __attribute__((aligned(4)));

	for (n = f & 255; n > 0 && r_numquads < R_MAXQUADS; n--, q++)
	{
		all = 31; any = 0; zmin = 1 << 30; zmax = 0;
		for (i = 0; i < 4; i++)
		{
			vi = q->v[i];
			if (r_vstamp[vi] != r_vertstamp)
				R_CacheVertex (vi);
			all &= r_vcode[vi];
			any |= r_vcode[vi];
			z = r_vcam[vi].z;
			if (z < zmin) zmin = z;
			if (z > zmax) zmax = z;
			((int *)xy)[i] = ((int *)r_vscr)[vi];
		}
		if (all)
			continue;
		if ((any & 33) || (zmin < R_NEARSPLIT && zmax > zmin + (zmin >> 1)))
		{
			T_DrawSplit (q, zmin);
			continue;
		}
		z = zmin >> 4;
		level = z < t_reach[t_bias][0] ? 0 : z < t_reach[t_bias][1] ? 1 : z < t_reach[t_bias][2] ? 2 : 3;
		addr = T_Get (q->image, level, 0);
		if (addr < 0)
			T_Flat (xy, q);
		else
			sat_textured (xy, addr, t_w, t_h, (T_LUTBASE + (t_images[q->image].tex << 9) + (q->light << 5)) >> 3, r_numquads++);
	}
}
