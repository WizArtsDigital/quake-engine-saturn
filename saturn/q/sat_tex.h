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
/* The colors are in the second group of 256. In the 704 pixel modes the VDP1 keeps only the low
   byte and the VDP2 adds the group; in the 352 pixel mode the group must be in the color itself. */
#if defined(__sh__)
#define	SAT_LUTBANK	0x01000100
#else
#define	SAT_LUTBANK	0
#endif

#define	T_SAFE		4			/* pictures the VDP1 may still be drawing from an image */

#define	R_NEARSPLIT	(200 << 4)		/* closer than this, long pieces are split */
#define	R_LIMIT		1000			/* the VDP1's coordinates stop at 1023 */

typedef struct { unsigned short v[4], image, table; } tquad_t;	/* table: in the file light, 0; then the color table, address / 8 */
#define	T_LIGHT(q)	((((q)->table - (T_LUTBASE >> 3)) >> 2) & 15)
#define	T_TEX(q)	(((q)->table - (T_LUTBASE >> 3)) >> 6)
typedef struct { unsigned short tex, eu, ev; short st[4][2]; unsigned short pad; } timage_t;
typedef struct { unsigned int pix; byte lw, lh; unsigned short avg; } ttex_t;

extern void	sat_piece (short *xy, int image, int size, int table, int order);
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
static unsigned short	t_slotsize[T_SLOTS];	/* as the VDP1 wants it: width << 5 | height */
#define	T_FASTIMAGES	4900
static unsigned short	t_wherebuf[T_FASTIMAGES * 2];
#define	T_ADDR(slot)	((T_BASE + (((slot) >> 6) << T_PAGEBITS) + (((slot) & 63) << (7 + t_pageclass[(slot) >> 6]))) >> 3)
static signed char	t_pageclass[T_PAGES];
static unsigned short	t_hand[T_CLASSES];
static int		t_nextpage;
static int		t_firstpage;		/* pages before this one hold color tables */
static int		t_lastpage;		/* from this one on: the images of monsters and items */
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
static int	t_modelbytes;

static byte *M_LowAlloc (int bytes);
static int M_LowFree (void);

static void T_NewMap (char *mapname)
{
	char		name[16];
	int		i, n, h, size, *head, hbuf[16];
	byte		*f, *pix;

	t_ready = 0;
	COM_FileBase (mapname, name);
	name[8] = 0;
	strcat (name, ".SAT");
	size = Sys_FileOpenRead (name, &h);
	if (size < 0)
		return;
	/* the texture pixels, or all of it, go to the low RAM the models left free */
	Sys_FileRead (h, hbuf, 64);
	head = hbuf;
	for (i = 1; i < 16; i++)
		head[i] = BigLong (head[i]);
	Sys_FileSeek (h, 0);
	pix = NULL;
	if (M_LowFree () >= size)
	{
		f = M_LowAlloc (size);
		Sys_FileRead (h, f, size);
	}
	else if (M_LowFree () >= size - head[11])
	{
		f = Hunk_AllocName (head[11], "sattex");
		Sys_FileRead (h, f, head[11]);
		pix = M_LowAlloc (size - head[11]);
		Sys_FileRead (h, pix, size - head[11]);
	}
	else
	{
		f = Hunk_AllocName (size, "sattex");
		Sys_FileRead (h, f, size);
	}
	Sys_FileClose (h);
	if (memcmp (f, "QST1", 4) || head[1] != r_world->numsurfaces)
		return;
	t_numimages = head[3];
	t_faces = (unsigned int *)(f + head[6]);
	t_quads = (tquad_t *)(f + head[7]);
	t_images = (timage_t *)(f + head[8]);
	t_texs = (ttex_t *)(f + head[9]);
	t_pix = pix ? pix : f + head[11];
#if !defined(__sh__)
	for (i = 0; i < head[1]; i++) t_faces[i] = BigLong (t_faces[i]);
	for (i = 0; i < head[2]; i++) T_Swap2 (&t_quads[i], 12);
	T_Swap2 (t_images, head[3] * sizeof(timage_t));
	for (i = 0; i < head[4]; i++) { t_texs[i].pix = BigLong (t_texs[i].pix); T_Swap2 (&t_texs[i].avg, 2); }
#endif
	for (i = 0; i < head[2]; i++)
		t_quads[i].table = (T_LUTBASE + (t_images[t_quads[i].image].tex << 9) + ((t_quads[i].table >> 8) << 5)) >> 3;
	t_faces = CACHED (t_faces);
	t_quads = CACHED (t_quads);
	n = head[4] * 512 / 4;
	for (i = 0; i < n; i++)
		((volatile unsigned int *)(sat_vram + T_LUTBASE))[i] = ((unsigned int *)(f + head[10]))[i] | SAT_LUTBANK;

	t_where[0] = t_numimages <= T_FASTIMAGES ? t_wherebuf : Hunk_AllocName (t_numimages * 4, "sattex");
	t_where[1] = t_where[0] + t_numimages;
	memset (t_where[0], 0xff, t_numimages * 4);
	memset (t_slotimage, 0xff, sizeof(t_slotimage));
	memset (t_pageclass, -1, sizeof(t_pageclass));
	memset (t_hand, 0, sizeof(t_hand));
	/* the tables end somewhere in the first pages: images start after them */
	t_firstpage = (T_LUTBASE + (head[4] << 9) - T_BASE + (1 << T_PAGEBITS) - 1) >> T_PAGEBITS;
	if (t_firstpage < 0)
		t_firstpage = 0;
	t_lastpage = (0x7E000 - t_modelbytes - T_BASE) >> T_PAGEBITS;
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
			for (i = t_firstpage; i < t_lastpage; i++)
			{
				for (k = 0; k < 64; k++)
					if ((unsigned short)(r_framestamp - t_slotused[(i << 6) + k]) < 8 && t_slotimage[(i << 6) + k] != T_NONE)
						break;
				idle += k == 64;
			}
			if (idle * 2 > t_lastpage - t_firstpage)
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
		for (i = 0; i <= t_lastpage; i++)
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
			if (++p == t_lastpage)
				p = 0;
		}
		if (!pass && t_nextpage < t_lastpage)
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
	for (i = 0; i < t_lastpage; i++)
	{
		p = (t_hand[cls] >> 6) + i;
		if (p >= t_lastpage) p -= t_lastpage;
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

/* The place an image has in the VDP1's memory, cut now if need be. -1: not this time. */
static int T_Find (int image, int level, int cut);

static __inline__ int T_Get (int image, int level, int cut)
{
	int	slot = t_where[cut][image], have;

	if (slot != T_NONE)
	{
		have = t_slotkind[slot] & 127;
		/* one step too fine is kept: no flip-flop when walking back and forth */
		if (have == level || have == level - 1 || t_spent >= t_budget)
		{
			t_slotused[slot] = r_framestamp;
			return slot;
		}
	}
	return T_Find (image, level, cut);
}

static int T_Find (int image, int level, int cut)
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
	t_slotsize[slot] = t_w << 5 | t_h;
	t_where[cut][image] = slot;
found:
	t_slotused[slot] = r_framestamp;
	return slot;
}

/* (a * b) >> 16 */
#if defined(__sh__)
static __inline__ int R_Mul16 (int a, int b)
{
	int	hi, lo;

	__asm__ ("dmuls.l %2,%3\n\tsts mach,%0\n\tsts macl,%1\n\txtrct %0,%1" : "=&r" (hi), "=&r" (lo) : "r" (a), "r" (b) : "mach", "macl");
	return lo;
}
/* (v . m) >> 16 for 3 numbers each; both move on to the next 3 */
/* ((v . m) + off) >> 13 for a vertex (shorts, 13.3) and a row of r_vmat; m and off move on */
#define	R_VDOT(out,v,m,off) do { int hi_; __asm__ ("lds.l @%4+,mach\n\tlds.l @%4+,macl\n\tmac.w @%2+,@%3+\n\tmac.w @%2+,@%3+\n\tmac.w @%2+,@%3+\n\t" \
	"add #-6,%2\n\tsts mach,%0\n\tsts macl,%1\n\tshll %1\n\trotcl %0\n\tshll %1\n\trotcl %0\n\tshll %1\n\trotcl %0\n\txtrct %0,%1" \
	: "=&r" (hi_), "=&r" (out), "+r" (v), "+r" (m), "+r" (off) : : "mach", "macl", "t", "memory"); } while (0)
#define	R_DOT(out,v,m) do { int hi_; __asm__ ("clrmac\n\tmac.l @%2+,@%3+\n\tmac.l @%2+,@%3+\n\tmac.l @%2+,@%3+\n\tsts mach,%0\n\tsts macl,%1\n\txtrct %0,%1" \
	: "=&r" (hi_), "=&r" (out), "+r" (v), "+r" (m) : : "mach", "macl", "memory"); } while (0)
#else
static int R_Mul16 (int a, int b) { return (int)(((fixed64_t)a * b) >> 16); }
#define	R_VDOT(out,v,m,off) do { out = (int)((((fixed64_t)v[0] * m[0] + v[1] * m[1] + v[2] * m[2]) + *(fixed64_t *)off) >> 13); m += 3; off += 2; } while (0)
#define	R_DOT(out,v,m) do { out = (int)(((fixed64_t)v[0] * m[0] + (fixed64_t)v[1] * m[1] + (fixed64_t)v[2] * m[2]) >> 16); v += 3; m += 3; } while (0)
#endif

/* Work out one world vertex for this picture: camera space, edge codes, screen position. */
static fixed64_t	s_off[3] __attribute__((aligned(16)));	/* the camera in camera space, for each row of r_vmat */

/* Work from here; for a moving part: the camera as seen from it. */
static void S_SetCam (rvert_t *c)
{
	int	i;

	for (i = 0; i < 3; i++)
		s_off[i] = -((fixed64_t)c->x * r_vmat[i * 3] + (fixed64_t)c->y * r_vmat[i * 3 + 1] + (fixed64_t)c->z * r_vmat[i * 3 + 2]) >> 1;
}

/* One vertex in camera space only. */
static void R_VertexPos (int vi, rvert_t *out)
{
	short	*p = r_vpos + vi * 3, *m = r_vmat;
	int	*off = (int *)s_off, x, y, z;

	R_VDOT (z, p, m, off);
	R_VDOT (x, p, m, off);
	R_VDOT (y, p, m, off);
	out->x = x; out->y = y; out->z = z;
}

static rv_t *R_CacheVertex (int vi)
{
	rv_t	*c;
	short	*p = r_vpos + vi * 3, *m = r_vmat;
	int	*off = (int *)s_off, x, y, z, code, k, sx, sy, n;

	n = r_vcount;
	if (n == R_MAXCACHE)
	{
		/* full: the last 8 take turns (a piece needs 4 at a time) */
		r_vspare = (r_vspare + 1) & 7;
		n = R_MAXCACHE - 8 + r_vspare;
	}
	else
		r_vcount = n + 1;
	c = &r_vc[n];
	r_vmap[vi] = n;
	c->key = vi | r_curpart;

	R_VDOT (z, p, m, off);
	c->z = z;
	if (z >= R_NEAR)
	{
		R_DIVSTART (R_CX << 16, z);	/* the divider works by itself meanwhile */
	}
	R_VDOT (x, p, m, off);
	R_VDOT (y, p, m, off);

	if (z >= R_NEAR)
	{
		/* in front of the camera: one divide, two multiplies */
		k = R_DIVEND ();
		sx = R_CX + R_Mul16 (x, k);
		sy = R_CY - R_Mul16 (y, k);
		code = 0;
		if (sx < 0) code = 2;
		if (sx > R_WIDTH) code |= 4;
		if (sy < 0) code |= 8;
		if (sy > R_HEIGHT) code |= 16;
		if (code && (sx < -R_LIMIT || sx > R_LIMIT || sy < -R_LIMIT || sy > R_LIMIT))
		{
			code |= 32;
			if (sx < -8000 || sx > 8000 || sy < -8000 || sy > 8000)
				code |= 64;		/* too far out to look at its edges */
		}
		c->sx = (short)sx;
		c->sy = (short)sy;
	}
	else
	{
		code = 1;
		if (z + x < 0) code |= 2;
		if (z - x < 0) code |= 4;
		k = z * R_HALFH;
		y *= R_CX;
		if (k - y < 0) code |= 8;
		if (k + y < 0) code |= 16;
	}
	c->code = code;
	return c;
}

static __inline__ rv_t *R_Vertex (int vi)
{
	int	n = r_vmap[vi];

	if (n < r_vcount && r_vc[n].key == (vi | r_curpart))
		return &r_vc[n];
	return R_CacheVertex (vi);
}

static void T_Flat (short *xy, tquad_t *q)
{
	int	c;

	c = r_colormap[(T_LIGHT (q) << 10) + t_texs[T_TEX (q)].avg];
	sat_flat (xy, c ? c : r_black, r_numquads++);
}

/*
What is hidden (second CPU): looked at on 60 lines, one for every 8 points (4 lines of the real
picture). Each has the stretches that solid pieces cover, from left to right, joined where they
touch. Everything comes nearest first, so a piece that lies only in such stretches can not be
seen, and is not drawn.
*/
#define	C_LINES		60
#define	C_SPANS		7
#define	C_UP(y)		(((y) + 3) >> 3)	/* the first line at or below y; line n is at 8 n + 4 */
#define	C_DOWN(y)	(((y) - 4) >> 3)	/* the last line at or above y */
#define	C_END		0x7fff			/* after the last stretch: one that starts and ends out of reach */
typedef struct { short x[C_SPANS * 2 + 2]; } crow_t;		/* first, last + 1, first, ... */
static crow_t		c_row[C_LINES] __attribute__((aligned(16)));
static int		r_numlast;		/* pieces in the picture before */
int			r_stat_hidden;

static void C_Clear (void)
{
	int	i;

	for (i = 0; i < C_LINES; i++)
		*(int *)c_row[i].x = C_END << 16 | C_END;
	r_stat_hidden = 0;
}

/* Is the line covered from a to b? */
static __inline__ int C_Covered (crow_t *r, int a, int b)
{
	short	*x = r->x;

	while (x[1] < b)
		x += 2;
	return x[0] <= a;
}

/* Note that a to b is covered from now on. x: the first stretch that does not end before a. */
#if defined(__sh__)
__attribute__((optimize("no-tree-loop-distribute-patterns")))	/* no call for the few words it moves */
#endif
static void C_Cover (crow_t *r, short *x, int a, int b)
{
	short	*k;

	if (x[0] > b)
	{
		/* a new one */
		for (k = x; *k != C_END; k += 2)
			;
		if (k == r->x + C_SPANS * 2)
			return;			/* no room: it just hides nothing */
		for (; k >= x; k -= 2)
			((int *)k)[1] = ((int *)k)[0];
		x[0] = a;
		x[1] = b;
		return;
	}
	/* it grows, and may take in those behind it */
	if (x[0] < a) a = x[0];
	for (k = x; k[2] <= b; k += 2)
		;
	if (k[1] > b) b = k[1];
	x[0] = a;
	x[1] = b;
	if (k > x)
		do
		{
			k += 2;
			x += 2;
			((int *)x)[0] = ((int *)k)[0];
		}
		while (*k != C_END);
}

/* Is everything between these screen edges hidden? */
static int C_BoxHidden (int x0, int y0, int x1, int y1)
{
	int	i, n;

	if (x0 < 0) x0 = 0;
	if (x1 > R_WIDTH - 1) x1 = R_WIDTH - 1;
	if (x0 > x1 || y1 < 0 || y0 > R_HEIGHT - 1)
		return 1;				/* not on the screen */
	i = C_DOWN (y0);				/* the lines around it too */
	n = C_UP (y1);
	if (i < 0) i = 0;
	if (n > C_LINES - 1) n = C_LINES - 1;
	for (; i <= n; i++)
		if (!C_Covered (&c_row[i], x0, x1 + 1))
			return 0;
	r_stat_hidden++;
	return 1;
}

/*
The same for a piece. If it can be seen: note what it covers. Its left and right side are
followed down from its top corner, line by line; no corner may be far outside the screen.
*/
static int C_Hidden (short *xy)
{
	int	t, o, i, j, k, n, r1, ni, nj, xi, xj, si, sj, a, b, yt, yb, y, seen;
	crow_t	*r;
	short	*x;

	t = o = 0;
	yt = yb = xy[1];
	for (i = 1; i < 4; i++)
	{
		y = xy[i * 2 + 1];
		if (y < yt) { yt = y; t = i; }
		else if (y > yb) { yb = y; o = i; }
	}
	k = C_UP (yt);
	r1 = C_DOWN (yb);
	if (k < 0) k = 0;
	if (r1 > C_LINES - 1) r1 = C_LINES - 1;
	if (k >= r1)
	{
		int	x0 = xy[0], x1 = xy[0];

		for (i = 2; i < 8; i += 2)
		{
			a = xy[i];
			if (a < x0) x0 = a; else if (a > x1) x1 = a;
		}
		return C_BoxHidden (x0, yt, x1, yb);	/* too low to look at its shape */
	}

	i = j = t;
	ni = nj = k - 1;
	xi = xj = si = sj = seen = 0;
	r = &c_row[k];
	while (k <= r1)
	{
		/* the next edge on either side, when the last one has ended */
		while (ni < k)
		{
			int	ax, ay;

			if (i == o)
				return 0;		/* not a proper shape */
			ax = xy[i * 2]; ay = xy[i * 2 + 1];
			i = (i + 1) & 3;
			y = xy[i * 2 + 1];
			ni = y > ay ? C_DOWN (y) : k - 1;
			if (ni >= k)
			{
				R_DIVSTART ((xy[i * 2] - ax) << 16, y - ay);
				xi = ax << 16;
				ax = (k << 3) + 4 - ay;
				si = R_DIVEND ();
				xi += ax * si;
				si <<= 3;
			}
		}
		while (nj < k)
		{
			int	ax, ay;

			if (j == o)
				return 0;
			ax = xy[j * 2]; ay = xy[j * 2 + 1];
			j = (j - 1) & 3;
			y = xy[j * 2 + 1];
			nj = y > ay ? C_DOWN (y) : k - 1;
			if (nj >= k)
			{
				R_DIVSTART ((xy[j * 2] - ax) << 16, y - ay);
				xj = ax << 16;
				ax = (k << 3) + 4 - ay;
				sj = R_DIVEND ();
				xj += ax * sj;
				sj <<= 3;
			}
		}
		n = ni < nj ? ni : nj;
		if (n > r1) n = r1;
		n -= k - 1;
		k += n;
		for (; n > 0; n--, r++)
		{
			a = xi >> 16; xi += si;
			b = xj >> 16; xj += sj;
			if (a > b) { y = a; a = b; b = y; }
			b++;
			if (a < 0) a = 0;
			if (b > R_WIDTH) b = R_WIDTH;
			if (a >= b)
				continue;
			for (x = r->x; x[1] < a; x += 2)
				;
			if (x[0] <= a && x[1] >= b)
				continue;
			seen = 1;
			C_Cover (r, x, a, b);
		}
	}
	if (seen)
		return 0;
	r_stat_hidden++;
	return 1;
}

/* May the pieces i .. i + rows - 1 of column j be drawn as one? */
static int T_Joined (rvert_t g[5][5], int sx[5][5], int sy[5][5], byte code[5][5], int i, int j, int rows)
{
	int	c, a, b, x, y;

	for (c = j; c <= j + 1; c++)
	{
		if ((code[i][c] | code[i + rows][c]) & 1)
			return 0;
		a = g[i][c].z;
		b = g[i + rows][c].z;
		if (a > b) { x = a; a = b; b = x; }
		if (b - a > a >> 3)
			return 0;
		x = sx[i][c]; y = sy[i][c];
		if (x < -R_LIMIT || x > R_LIMIT || y < -R_LIMIT || y > R_LIMIT)
			return 0;
		x = sx[i + rows][c]; y = sy[i + rows][c];
		if (x < -R_LIMIT || x > R_LIMIT || y < -R_LIMIT || y > R_LIMIT)
			return 0;
	}
	return 1;
}

/*
The two CPUs share the work of a picture. The second one (S_ functions) does the geometry: it
turns the map, nearest first, into a row of records, one for each piece that may be on the screen.
Then the records are looked through in the same order for pieces that are hidden. Whichever CPU
has time first starts with that; when the second one is done with the geometry it takes over. The
first one follows behind, finds the images and writes the VDP1's commands. Neither sees what the
other has in its cache, so: a record is only read after the count, which both look up in the
memory itself, says it is complete, and each CPU empties its cache before it starts.
*/
#define	S_MAXRECS	1600
#define	S_SPLIT		1		/* near: to be cut in 4 x 4. The next two records hold its corners */
#define	S_SOLID		2
#define	S_ENT		4		/* not a piece: the turn of a monster, item ... (image: which) */
#define	S_GONE		8		/* hidden */
#define	S_NOTEST	16		/* too far out to look at its edges */
typedef struct
{
	short		xy[8];
	unsigned short	image, table;
	byte		flags, level, pad[6];
	tquad_t		*q;
} srec_t;
static srec_t	s_recs[S_MAXRECS] __attribute__((aligned(16)));
static int	s_num;			/* second CPU only */
static int	s_count, s_checked, s_done;		/* only through S_MEM, like the next three */
static int	s_wants, s_mine;	/* the second, the first CPU is ready to look for hidden pieces */
static int	s_from;			/* -1, or the record from where on the second CPU does it */
static int	s_busy;			/* first CPU: a picture is being worked on */
#if defined(__sh__)
#define	S_MEM(x)	(*(volatile int *)((unsigned int)&(x) | 0x20000000))
#define	S_PAUSE()	do { int n_; for (n_ = 0; n_ < 20; n_++) __asm__ volatile ("nop"); } while (0)	/* leaves the memory to the other one */
#else
#define	S_MEM(x)	(x)
#define	S_PAUSE()
#endif

/* Draw a piece near the camera as 4 x 4 smaller ones (first CPU). */
static void T_Split (srec_t *r)
{
	static rvert_t	g[5][5];
	static int	sx[5][5], sy[5][5];
	static byte	code[5][5];
	static const byte ci[4] = {0, 0, 1, 1}, cj[4] = {0, 1, 1, 0};
	tquad_t		*q = r->q;
	short		xy[8] __attribute__((aligned(4)));
	rvert_t		*a, *b, *c, *d;
	rvert_t		*v, *n;
	int		i, j, k, m, z, x, y, o, all, t, addr, w, h, rows;
	rvert_t		cv;

	a = (rvert_t *)(r + 1); b = a + 1; c = a + 2; d = a + 3;
	addr = T_Get (q->image, t_images[q->image].eu > 128 || t_images[q->image].ev > 128, 1);
	w = h = 0;
	if (addr >= 0)
	{
		h = t_slotsize[addr] & 255;
		w = (t_slotsize[addr] >> 8) << 1;		/* a quarter */
		addr = T_ADDR (addr);
	}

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
				sx[i][j] = R_CX + R_Mul16 (x, k);
				sy[i][j] = R_CY - R_Mul16 (y, k);
			}
		}
	}

	/*
	A column of the image lies in one piece in memory, so pieces above each other
	can be drawn as one. That looks the same as long as they are about equally far
	away from top to bottom: true for every wall. Floors need all of them.
	*/
	for (j = 0; j < 4; j++)
		for (i = 0; i < 4; i += rows)
		{
			for (rows = i == 0 ? 4 : i == 2 ? 2 : 1; rows > 1; rows >>= 1)
				if (T_Joined (g, sx, sy, code, i, j, rows))
					break;
			all = 31;
			for (k = 0; k < 4; k++)
			{
				o = code[i + ci[k] * rows][j + cj[k]];
				all &= o;
			}
			if (all || r_numquads >= R_MAXQUADS)
				continue;
			for (k = 0; k < 4; k++)
			{
				int	ii = i + ci[k] * rows, jj = j + cj[k];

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
				sat_piece (xy, addr + ((j * w * h + i * (h >> 2) * w) >> 4), w << 5 | (h >> 2) * rows, q->table, r_numquads++);
		}
}

static void S_Faces (int face, int count, int want)
{
	unsigned int	f;
	tquad_t		*q;
	unsigned short	*fv = r_fvis + face;
	unsigned int	*faces = t_faces + face;
	rv_t		*c[4];
	srec_t		*r;
	int		n, all, any, zmin, zmax, z;
	short		*reach = (short *)t_reach[t_bias];

    for (; count > 0; count--)
    {
	if (*fv++ != want)
	{
		faces++;
		continue;
	}
	f = *faces++;
	q = t_quads + (f >> 8);
	for (n = f & 255; n > 0 && s_num < S_MAXRECS; n--, q++)
	{
		r = &s_recs[s_num];
#define	T_CORNER(i)	c[i] = R_Vertex (q->v[i]); all &= c[i]->code; any |= c[i]->code; z = c[i]->z; \
			if (z < zmin) zmin = z; if (z > zmax) zmax = z; ((int *)r->xy)[i] = *(int *)&c[i]->sx;
		c[0] = R_Vertex (q->v[0]);
		all = any = c[0]->code;
		zmin = zmax = c[0]->z;
		((int *)r->xy)[0] = *(int *)&c[0]->sx;
		T_CORNER (1)
		T_CORNER (2)
		T_CORNER (3)
		if (all & 31)
			continue;
		if ((any & 33) || (zmin < R_NEARSPLIT && zmax > zmin + (zmin >> 1)))
		{
			if (s_num + 3 > S_MAXRECS)
				break;
			r->flags = (any & 65) ? S_SPLIT | S_NOTEST : S_SPLIT;
			r->q = q;
			{
				rvert_t	*v = (rvert_t *)(r + 1);

				for (z = 0; z < 4; z++, v++)
					R_VertexPos (q->v[z], v);
			}
			s_num += 3;
			S_MEM (s_count) = s_num;
			continue;
		}
		z = zmin >> 4;
		r->image = q->image;
		r->table = q->table;
		r->flags = S_SOLID;
		r->level = z < reach[0] ? 0 : z < reach[1] ? 1 : z < reach[2] ? 2 : 3;
		r->q = q;
		S_MEM (s_count) = ++s_num;
	}
    }
}

/* The first CPU's half of a piece. */
static __inline__ void T_DrawRec (srec_t *r)
{
	int	slot;

	if (r_numquads >= R_MAXQUADS)
		return;
	slot = T_Get (r->image, r->level, 0);
	if (slot < 0)
		T_Flat (r->xy, r->q);
	else
		sat_piece (r->xy, T_ADDR (slot), t_slotsize[slot], r->table, r_numquads++);
}
