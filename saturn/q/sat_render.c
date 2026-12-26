/*
Quake Engine - Sega Saturn port
sat_render.c: the new renderer, first stage.

Replaces id's software renderer (r_*.c, d_*.c). It turns the map the
engine already holds into flat-colored four-sided polygons for the
Saturn's VDP1, which has no depth buffer:

  1. find the leaf the camera is in, and the leaves visible from it
     (the PVS id's map compiler stored in the map)
  2. walk the BSP tree near to far, collecting the faces that are
     visible and face the camera
  3. clip each face to the view (near plane and the four edges of the
     picture), project it, cut it into quads
  4. hand the quads over far to near, so near ones cover far ones

Everything per vertex is integer math. One color per face for now:
the texture's average color, shaded by the face's average light
through id's own light table (colormap). Textures, moving objects
(doors, monsters) and tinted light come in later stages.

New file, written for this port. GPL v2 or later.
*/
#include "quakedef.h"

/* ---- supplied by main.c ---- */
extern void	sat_quad (int *xy, int color, int order);	/* xy: 4 points in pixels; order: 0 = nearest */

/* The picture: the whole 704 x 480 screen */
#define	R_WIDTH		704
#define	R_HEIGHT	480
#define	R_CX		352
#define	R_CY		240
#define	R_HALFH		240

#define	R_MAXQUADS	970		/* VDP1 command budget per frame */
#define	R_MAXFACES	2048
#define	R_MAXPOLY	72		/* 64 edges + the clip planes */
#define	R_NEAR		(4 << 4)	/* near plane, 4 units, in 28.4 */

typedef struct { int x, y, z; } rvert_t;	/* 28.4 fixed point */

typedef struct
{
	short	xy[8];
	byte	color;
} rquad_t;

static byte		r_palette[768];
static byte		r_colormap[64 * 256];
static qboolean		r_havepalette;
static int		r_black;		/* darkest palette entry that is not index 0 */

extern int		sat_map_serial;
static model_t		*r_world;
static int		r_serial = -1;
static rvert_t		*r_verts;		/* world vertices, 28.4 */
/* per-frame cache: a corner shared by several faces is worked out once */
static int		*r_vstamp;		/* frame this vertex was last worked out */
static rvert_t		*r_vcam;		/* camera space, 28.4 */
static short		*r_vscr;		/* screen x, y (only when inside the view) */
static byte		*r_vcode;		/* which edges of the view it is outside of */
static int		r_framestamp;
static int		r_vertstamp;		/* like r_framestamp, but each moving part has its own */
static rvert_t		r_camu;			/* camera position in whole units */
static byte		*r_facecolor;		/* one palette index per face */

static int		r_visframe;		/* goes up when the camera enters another leaf */
static mleaf_t		*r_oldleaf;
static int		r_yaw, r_pitch;		/* whole degrees */
static rvert_t		r_cam;			/* camera position, 28.4 */
static int		r_sintab[360];		/* sine of each degree, 2.12 */
static int		r_right[3], r_up[3], r_fwd[3];	/* 2.12 */
static int		r_plane[4][3];		/* view edges, world space, 2.12 */

/* the place of each node's faces in this frame's near to far list */
typedef struct { int stamp; short own, far; } rnodepos_t;
static rnodepos_t	*r_nodepos;

/* doors, lifts and other moving parts */
#define	R_MAXPARTS	64
#define	R_MAXPARTFACES	256
typedef struct { msurface_t *surf; int part; short pos; int dist; } rpartface_t;
static edict_t		*r_parts[R_MAXPARTS];
static model_t		*r_partmodel[R_MAXPARTS];
static int		r_numparts;
static rvert_t		*r_partcenter;		/* middle of each face that is not part of the world, 28.4 */
static rpartface_t	r_partfaces[R_MAXPARTFACES];
static int		r_numpartfaces;
static rvert_t		r_partcam[R_MAXPARTS];	/* the camera as seen from the part, which has moved */

static msurface_t	*r_faces[R_MAXFACES];
static int		r_numfaces;
static rquad_t		r_quads[R_MAXQUADS];
static int		r_numquads;

int	r_stat_faces, r_stat_quads, r_stat_leaf;
int	r_sound_org[3], r_sound_ambient[2];
int	r_textured = 1;			/* 0: flat colors, to compare the speed */

/* ------------------------------------------------------------------ */

void R_Sat_Init (void)
{
	byte	*p;
	int	i, best, d;

	for (i = 0; i < 360; i++)
		r_sintab[i] = (int)(sin (i * (M_PI / 180.0)) * 4096.0);

	r_havepalette = false;
	p = COM_LoadHunkFile ("gfx/palette.lmp");
	if (!p)
		return;
	memcpy (r_palette, p, 768);
	p = COM_LoadHunkFile ("gfx/colormap.lmp");
	if (!p)
		return;
	memcpy (r_colormap, p, 64 * 256);

	best = 1 << 30;
	r_black = 1;
	for (i = 1; i < 224; i++)
	{
		d = r_palette[i*3] + r_palette[i*3+1] + r_palette[i*3+2];
		if (d < best)
		{
			best = d;
			r_black = i;
		}
	}
	r_havepalette = true;
}

void R_Sat_GetPalette (byte *rgb768)
{
	memcpy (rgb768, r_palette, 768);
	/* the VDP2 takes color 254 of an 8 bit picture for a shadow: white is at 255 on the Saturn */
	memcpy (rgb768 + 255 * 3, r_palette + 254 * 3, 3);
}

/* Called while a map's textures are being loaded: average color of one texture. */
int R_Sat_TextureColor (byte *pixels, int count)
{
	int	i, r, g, b, best, bestd, d, dr, dg, db, step;

	if (!r_havepalette || count <= 0)
		return 1;
	r = g = b = 0;
	step = count > 1024 ? count / 1024 : 1;		/* sample big textures */
	d = 0;
	for (i = 0; i < count; i += step)
	{
		r += r_palette[pixels[i]*3];
		g += r_palette[pixels[i]*3+1];
		b += r_palette[pixels[i]*3+2];
		d++;
	}
	r /= d; g /= d; b /= d;
	best = 1;
	bestd = 1 << 30;
	for (i = 1; i < 224; i++)	/* 224 and up are id's full-bright colors: they ignore light */
	{
		dr = r - r_palette[i*3];
		dg = g - r_palette[i*3+1];
		db = b - r_palette[i*3+2];
		d = dr*dr + dg*dg + db*db;
		if (d < bestd)
		{
			bestd = d;
			best = i;
		}
	}
	return best;
}

static int R_FaceVertex (model_t *m, msurface_t *s, int i)
{
	int	e = m->surfedges[s->firstedge + i];

	return e > 0 ? m->edges[e].v[0] : m->edges[-e].v[1];
}

/* Build the per-map tables the first time a new map is seen. */
static void T_NewMap (char *mapname);
extern void SatS_NewMap (void);
static int M_NewMap (void);
static int t_modelbytes;

static void R_Sat_NewMap (void)
{
	model_t		*m = sv.worldmodel;
	int		i, j, n, light, base, c;
	msurface_t	*s;
	edict_t		*e;

	r_world = m;
	r_serial = sat_map_serial;
	r_verts = Hunk_AllocName (m->numvertexes * sizeof(rvert_t), "satverts");
	r_facecolor = Hunk_AllocName (m->numsurfaces, "satfaces");
	r_vstamp = Hunk_AllocName (m->numvertexes * sizeof(int), "satcache");
	r_vcam = Hunk_AllocName (m->numvertexes * sizeof(rvert_t), "satcache");
	r_vscr = Hunk_AllocName (m->numvertexes * 2 * sizeof(short), "satcache");
	r_vcode = Hunk_AllocName (m->numvertexes, "satcache");

	for (i = 0; i < m->numvertexes; i++)
	{
		r_verts[i].x = (int)(m->vertexes[i].position[0] * 16.0f);
		r_verts[i].y = (int)(m->vertexes[i].position[1] * 16.0f);
		r_verts[i].z = (int)(m->vertexes[i].position[2] * 16.0f);
	}

	for (i = 0, s = m->surfaces; i < m->numsurfaces; i++, s++)
	{
		base = s->texinfo->texture ? s->texinfo->texture->sat_basecolor : 1;
		if (s->flags & (SURF_DRAWSKY | SURF_DRAWTURB))
			light = 200;			/* sky and liquids light themselves */
		else if (!s->samples)
			light = 0;			/* no light reaches this face */
		else
		{
			n = ((s->extents[0] >> 4) + 1) * ((s->extents[1] >> 4) + 1);
			light = 0;
			for (j = 0; j < n; j++)
				light += s->samples[j];
			light /= n;
		}
		if (light > 255)
			light = 255;
		c = r_colormap[((255 - light) >> 2) * 256 + base];
		if (c == 0)
			c = r_black;			/* index 0 is see-through on the VDP1 */
		r_facecolor[i] = (byte)c;
	}

	SatS_NewMap ();
	t_modelbytes = M_NewMap ();
	T_NewMap (m->name);

	r_nodepos = Hunk_AllocName (m->numnodes * sizeof(rnodepos_t), "satnodes");
	r_vertstamp = 0;
	n = m->numsurfaces - m->nummodelsurfaces;
	r_partcenter = Hunk_AllocName ((n + 1) * sizeof(rvert_t), "satparts");
	for (i = 0; i < n; i++)
	{
		s = m->surfaces + m->nummodelsurfaces + i;
		for (j = 0; j < s->numedges; j++)
		{
			c = R_FaceVertex (m, s, j);
			r_partcenter[i].x += r_verts[c].x;
			r_partcenter[i].y += r_verts[c].y;
			r_partcenter[i].z += r_verts[c].z;
		}
		if (s->numedges)
		{
			r_partcenter[i].x /= s->numedges;
			r_partcenter[i].y /= s->numedges;
			r_partcenter[i].z /= s->numedges;
		}
	}
	r_numparts = 0;
	for (i = 1; i < sv.num_edicts && r_numparts < R_MAXPARTS; i++)
	{
		model_t	*pm;

		e = EDICT_NUM (i);
		if (e->free || e->v.modelindex < 2 || e->v.modelindex >= MAX_MODELS)
			continue;
		pm = sv.models[(int)e->v.modelindex];
		if (!pm || pm->name[0] != '*')
			continue;
		r_parts[r_numparts] = e;
		r_partmodel[r_numparts++] = pm;
	}

	/* start where the player would start */
	r_cam.x = r_cam.y = r_cam.z = 0;
	r_yaw = r_pitch = 0;
	r_oldleaf = NULL;
	for (i = 1; i < sv.num_edicts; i++)
	{
		e = EDICT_NUM (i);
		if (e->free)
			continue;
		if (!strcmp (pr_strings + e->v.classname, "info_player_start"))
		{
			r_cam.x = (int)(e->v.origin[0] * 16.0f);
			r_cam.y = (int)(e->v.origin[1] * 16.0f);
			r_cam.z = (int)((e->v.origin[2] + 22) * 16.0f);		/* eye height */
			r_yaw = ((int)e->v.angles[1] % 360 + 360) % 360;
			break;
		}
	}
}

/* ------------------------------------------------------------------ */

#define	R_SIN(deg)	(r_sintab[((deg) % 360 + 360) % 360])
#define	R_COS(deg)	R_SIN ((deg) + 90)

static void R_SetupView (void)
{
	int	sy, cy, sp, cp, i;

	sy = R_SIN (r_yaw);   cy = R_COS (r_yaw);
	sp = R_SIN (r_pitch); cp = R_COS (r_pitch);

	/* id's axes: x east, y north, z up. Pitch positive looks down. All 2.12. */
	r_fwd[0] = (cp * cy) >> 12;  r_fwd[1] = (cp * sy) >> 12;  r_fwd[2] = -sp;
	r_right[0] = sy;             r_right[1] = -cy;            r_right[2] = 0;
	r_up[0] = (sp * cy) >> 12;   r_up[1] = (sp * sy) >> 12;   r_up[2] = cp;

	/* the four edges of the picture as planes facing inward */
	for (i = 0; i < 3; i++)
	{
		r_plane[0][i] = r_fwd[i] + r_right[i];					/* left */
		r_plane[1][i] = r_fwd[i] - r_right[i];					/* right */
		r_plane[2][i] = (r_fwd[i] * R_HALFH) / R_CX - r_up[i];			/* top */
		r_plane[3][i] = (r_fwd[i] * R_HALFH) / R_CX + r_up[i];			/* bottom */
	}
}

/* true when the box is completely outside one edge of the picture */
static int R_CullBox (short *mm)
{
	int	p, x, y, z;

	for (p = 0; p < 4; p++)
	{
		/* the corner of the box farthest inside this edge, in whole units from the camera */
		x = (r_plane[p][0] >= 0 ? mm[3] : mm[0]) - r_camu.x;
		y = (r_plane[p][1] >= 0 ? mm[4] : mm[1]) - r_camu.y;
		z = (r_plane[p][2] >= 0 ? mm[5] : mm[2]) - r_camu.z;
		if (x * r_plane[p][0] + y * r_plane[p][1] + z * r_plane[p][2] < 0)
			return true;
	}
	return false;
}

static void R_MarkLeaves (mleaf_t *viewleaf)
{
	byte	*vis;
	mnode_t	*node;
	mleaf_t	*leaf;
	msurface_t	**mark;
	int	i, c;

	vis = Mod_LeafPVS (viewleaf, r_world);
	for (i = 0; i < r_world->numleafs; i++)
	{
		if (!(vis[i >> 3] & (1 << (i & 7))))
			continue;
		leaf = &r_world->leafs[i + 1];
		mark = leaf->firstmarksurface;
		for (c = leaf->nummarksurfaces; c > 0; c--)
			(*mark++)->visframe = r_visframe;
		node = (mnode_t *)leaf;
		do
		{
			if (node->visframe == r_visframe)
				break;
			node->visframe = r_visframe;
			node = node->parent;
		} while (node);
	}
}

/* near to far: collect the faces to draw */
static void R_WalkNode (mnode_t *node)
{
	mplane_t	*plane;
	msurface_t	*surf;
	fixed64_t	d;
	int		side, c;
	rnodepos_t	*np;

	for (;;)
	{
		if (node->contents == CONTENTS_SOLID)
			return;
		if (node->visframe != r_visframe)
			return;
		if (node->contents < 0)
			return;		/* a leaf: its faces were marked already */
		if (R_CullBox (node->minmaxs))
			return;

		plane = node->plane;
		/* camera 28.4 -> 16.16 is << 12; plane normal 2.30, distance 16.16 */
		if (plane->type < 3)
		{
			/* most walls and floors are square to an axis: no multiply needed */
			d = ((&r_cam.x)[plane->type] << 12) - plane->fdist;
		}
		else
		{
			d = (fixed64_t)(r_cam.x << 12) * plane->fnormal[0]
			  + (fixed64_t)(r_cam.y << 12) * plane->fnormal[1]
			  + (fixed64_t)(r_cam.z << 12) * plane->fnormal[2];
			d = (d >> 30) - plane->fdist;
		}
		side = d >= 0 ? 0 : 1;

		R_WalkNode (node->children[side]);	/* the side the camera is on first */
		np = &r_nodepos[node - r_world->nodes];
		np->own = r_numfaces;

		surf = r_world->surfaces + node->firstsurface;
		for (c = node->numsurfaces; c > 0; c--, surf++)
		{
			if (surf->visframe != r_visframe)
				continue;
			if (((surf->flags & SURF_PLANEBACK) ? 1 : 0) != side)
				continue;	/* faces away from the camera */
			if (r_numfaces < R_MAXFACES)
				r_faces[r_numfaces++] = surf;
		}

		np->far = r_numfaces;
		np->stamp = r_framestamp * 2 + side;

		node = node->children[!side];		/* then the far side */
	}
}

/* ------------------------------------------------------------------ */

/* Signed distance of a camera-space point to one edge of the view. >= 0 is inside. */
static int R_PlaneDist (rvert_t *v, int plane)
{
	switch (plane)
	{
	case 0: return v->z - R_NEAR;
	case 1: return v->z + v->x;
	case 2: return v->z - v->x;
	case 3: return v->z * R_HALFH - v->y * R_CX;
	default: return v->z * R_HALFH + v->y * R_CX;
	}
}

/* Clip a polygon (camera space, 28.4) to one plane. */
static int R_ClipPoly (rvert_t *in, int n, rvert_t *out, int plane)
{
	int		i, count;
	int		d0, d1, e0, e1, t;
	rvert_t		*a, *b;

	count = 0;
	a = &in[n - 1];
	d0 = R_PlaneDist (a, plane);
	for (i = 0; i < n; i++)
	{
		b = &in[i];
		d1 = R_PlaneDist (b, plane);
		if ((d0 >= 0) != (d1 >= 0))
		{
			/*
			Crossing: how far along the edge, as a 16 bit fraction. The two
			distances are scaled down together until one 32 bit divide does it
			(the Saturn has no fast 64 bit divide).
			*/
			e0 = d0 < 0 ? -d0 : d0;
			e1 = d1 < 0 ? -d1 : d1;
			while (e0 >= 0x8000 || e1 >= 0x8000)
			{
				e0 >>= 1;
				e1 >>= 1;
			}
			if (e0 + e1 == 0)
				t = 0x8000;
			else
				t = (e0 << 16) / (e0 + e1);
			out[count].x = a->x + (int)(((fixed64_t)(b->x - a->x) * t) >> 16);
			out[count].y = a->y + (int)(((fixed64_t)(b->y - a->y) * t) >> 16);
			out[count].z = a->z + (int)(((fixed64_t)(b->z - a->z) * t) >> 16);
			count++;
		}
		if (d1 >= 0)
			out[count++] = *b;
		a = b;
		d0 = d1;
	}
	return count;
}

static void R_AddQuad (short *p0, short *p1, short *p2, short *p3, int color)
{
	rquad_t	*q;

	if (r_numquads >= R_MAXQUADS)
		return;
	q = &r_quads[r_numquads++];
	q->xy[0] = p0[0]; q->xy[1] = p0[1];
	q->xy[2] = p1[0]; q->xy[3] = p1[1];
	q->xy[4] = p2[0]; q->xy[5] = p2[1];
	q->xy[6] = p3[0]; q->xy[7] = p3[1];
	q->color = (byte)color;
}

#include "sat_tex.h"
static int R_CullBox (short *mm);
static fixed64_t R_PointDist (rvert_t *p, mplane_t *plane);
#include "sat_model.h"

/* Signed distance of a point (28.4) to a plane, in 16.16. */
static fixed64_t R_PointDist (rvert_t *p, mplane_t *plane)
{
	fixed64_t	d;

	if (plane->type < 3)
		return ((&p->x)[plane->type] << 12) - plane->fdist;
	d = (fixed64_t)(p->x << 12) * plane->fnormal[0]
	  + (fixed64_t)(p->y << 12) * plane->fnormal[1]
	  + (fixed64_t)(p->z << 12) * plane->fnormal[2];
	return (d >> 30) - plane->fdist;
}

/*
Doors, lifts and the like. The world comes out of the BSP tree in near to far
order; the VDP1 has nothing else to go by, so each face of a moving part needs
its place in that list. Walk its middle down the same tree: at every node it
is either nearer than the node's own faces or farther.
*/
static void R_AddParts (void)
{
	int		i, j, n, side, lo, back;
	short		mm[6];
	edict_t		*e;
	model_t		*pm;
	msurface_t	*s;
	mnode_t		*node;
	rnodepos_t	*np;
	rvert_t		cam, p, *c;
	rpartface_t	*pf, t;

	r_numpartfaces = 0;
	for (i = 0; i < r_numparts; i++)
	{
		e = r_parts[i];
		if (e->free || !e->v.modelindex)
			continue;
		if (e->num_leafs < MAX_ENT_LEAFS)
		{
			for (j = 0; j < e->num_leafs; j++)
				if (r_world->leafs[e->leafnums[j] + 1].visframe == r_visframe)
					break;
			if (j == e->num_leafs)
				continue;		/* in no room that can be seen from here */
		}
		for (j = 0; j < 3; j++)
		{
			mm[j] = (short)((int)e->v.absmin[j] - 1);
			mm[j + 3] = (short)((int)e->v.absmax[j] + 1);
		}
		if (R_CullBox (mm))
			continue;
		cam.x = r_cam.x - (int)(e->v.origin[0] * 16.0f);
		cam.y = r_cam.y - (int)(e->v.origin[1] * 16.0f);
		cam.z = r_cam.z - (int)(e->v.origin[2] * 16.0f);
		r_partcam[i] = cam;

		pm = r_partmodel[i];
		s = r_world->surfaces + pm->firstmodelsurface;
		for (n = pm->nummodelsurfaces; n > 0; n--, s++)
		{
			back = (s->flags & SURF_PLANEBACK) ? 1 : 0;
			if ((R_PointDist (&cam, s->plane) >= 0 ? 0 : 1) != back)
				continue;
			if (r_numpartfaces >= R_MAXPARTFACES)
				return;
			/* a little behind the face, so one that is flush with a wall loses to the wall */
			c = &r_partcenter[s - r_world->surfaces - r_world->nummodelsurfaces];
			j = back ? 16 : -16;
			p.x = c->x + r_cam.x - cam.x + (((s->plane->fnormal[0] >> 14) * j) >> 16);
			p.y = c->y + r_cam.y - cam.y + (((s->plane->fnormal[1] >> 14) * j) >> 16);
			p.z = c->z + r_cam.z - cam.z + (((s->plane->fnormal[2] >> 14) * j) >> 16);

			lo = 0;
			for (node = r_world->nodes; node->contents >= 0; node = node->children[side])
			{
				np = &r_nodepos[node - r_world->nodes];
				if ((np->stamp >> 1) != r_framestamp)
					break;			/* nothing of the world was drawn beyond here */
				side = R_PointDist (&p, node->plane) >= 0 ? 0 : 1;
				if (side != (np->stamp & 1))
					lo = np->far;
			}
			t.surf = s;
			t.part = i;
			t.pos = lo;
			p.x -= r_cam.x; p.y -= r_cam.y; p.z -= r_cam.z;
			t.dist = (p.x < 0 ? -p.x : p.x) + (p.y < 0 ? -p.y : p.y) + (p.z < 0 ? -p.z : p.z);
			for (j = r_numpartfaces++; j > 0; j--)
			{
				pf = &r_partfaces[j - 1];
				if (pf->pos < t.pos || (pf->pos == t.pos && pf->dist <= t.dist))
					break;
				r_partfaces[j] = *pf;
			}
			r_partfaces[j] = t;
		}
	}
}

static void R_DrawFace (msurface_t *s)
{
	static rvert_t	bufa[R_MAXPOLY], bufb[R_MAXPOLY];
	static short	scr[R_MAXPOLY][2];
	static int	vidx[64];
	rvert_t		*in, *out, *tmp;
	int		i, n, p, color, z, k, ormask, andmask, vi;

	n = s->numedges;
	if (n < 3 || n > 64)
		return;

	ormask = 0;
	andmask = 31;
	for (i = 0; i < n; i++)
	{
		vi = R_FaceVertex (r_world, s, i);
		if (r_vstamp[vi] != r_vertstamp)
			R_CacheVertex (vi);
		vidx[i] = vi;
		ormask |= r_vcode[vi] & 31;
		andmask &= r_vcode[vi];
	}
	if (andmask)
		return;			/* completely outside one edge of the view */

	if (!ormask)
	{
		/* completely inside (most faces): the corners are ready */
		for (i = 0; i < n; i++)
		{
			scr[i][0] = r_vscr[vidx[i]*2];
			scr[i][1] = r_vscr[vidx[i]*2+1];
		}
	}
	else
	{
		for (i = 0; i < n; i++)
			bufa[i] = r_vcam[vidx[i]];
		in = bufa;
		out = bufb;
		for (p = 0; p < 5; p++)
		{
			if (!(ormask & (1 << p)))
				continue;
			n = R_ClipPoly (in, n, out, p);
			if (n < 3)
				return;
			tmp = in; in = out; out = tmp;
		}
		for (i = 0; i < n; i++)
		{
			z = in[i].z;
			if (z < R_NEAR)
				z = R_NEAR;
			k = (R_CX << 16) / z;
			scr[i][0] = (short)(R_CX + (int)(((fixed64_t)in[i].x * k) >> 16));
			scr[i][1] = (short)(R_CY - (int)(((fixed64_t)in[i].y * k) >> 16));
		}
	}

	for (i = 0; i < n; i++)
	{
		if (scr[i][0] < 0) scr[i][0] = 0;
		if (scr[i][0] > R_WIDTH - 1) scr[i][0] = R_WIDTH - 1;
		if (scr[i][1] < R_CY - R_HALFH) scr[i][1] = R_CY - R_HALFH;
		if (scr[i][1] > R_CY + R_HALFH - 1) scr[i][1] = R_CY + R_HALFH - 1;
	}

	/* cut into four-sided pieces sharing the first corner */
	color = r_facecolor[s - r_world->surfaces];
	for (i = 1; i + 2 < n; i += 2)
		R_AddQuad (scr[0], scr[i], scr[i+1], scr[i+2], color);
	if (i + 1 < n)
		R_AddQuad (scr[0], scr[i], scr[i+1], scr[i+1], color);
}

/* ------------------------------------------------------------------ */

/* For tests: put the camera somewhere. */
/* The player's eye: position 28.4, whole degrees. */
void R_Sat_SetView (int x, int y, int z, int yaw, int pitch)
{
	r_cam.x = x; r_cam.y = y; r_cam.z = z;
	r_yaw = yaw; r_pitch = pitch;
}

void R_Sat_SetCamera (float x, float y, float z, float yaw, float pitch)
{
	r_cam.x = (int)(x * 16); r_cam.y = (int)(y * 16); r_cam.z = (int)(z * 16);
	r_yaw = (int)yaw; r_pitch = (int)pitch;
}

/* The leaf the camera is in: id's Mod_PointInLeaf with integer math. */
static mleaf_t *R_ViewLeaf (void)
{
	mnode_t		*node;
	mplane_t	*plane;
	fixed64_t	d;

	node = r_world->nodes;
	for (;;)
	{
		if (node->contents < 0)
			return (mleaf_t *)node;
		plane = node->plane;
		if (plane->type < 3)
			d = ((&r_cam.x)[plane->type] << 12) - plane->fdist;
		else
		{
			d = (fixed64_t)(r_cam.x << 12) * plane->fnormal[0]
			  + (fixed64_t)(r_cam.y << 12) * plane->fnormal[1]
			  + (fixed64_t)(r_cam.z << 12) * plane->fnormal[2];
			d = (d >> 30) - plane->fdist;
		}
		node = node->children[d > 0 ? 0 : 1];
	}
}

/* Work out one picture. Returns the number of quads; R_Sat_Emit() draws them. */
/* The world's faces near to far, with the moving parts slotted in. */
static void R_DrawAll (void (*draw) (msurface_t *))
{
	rvert_t		world = r_cam;
	rpartface_t	*pf = r_partfaces;
	int		i, left = r_numpartfaces, base = r_vertstamp + 1;

	for (i = 0; i <= r_numfaces && r_numquads < R_MAXQUADS; i++)
	{
		if (left && pf->pos <= i)
		{
			for (; left && pf->pos <= i; left--, pf++)
			{
				if (!pf->surf)
				{
					r_cam = world;
					M_DrawEnt (pf->part);
					continue;
				}
				/* the part has moved: same as the camera having moved the other way */
				r_cam = r_partcam[pf->part];
				r_vertstamp = base + 1 + pf->part;
				draw (pf->surf);
			}
			r_cam = world;
		}
		r_vertstamp = base;
		if (i < r_numfaces)
			draw (r_faces[i]);
	}
	r_cam = world;
	r_vertstamp = base + R_MAXPARTS + 1;
}

int R_Sat_Frame (void)
{
	mleaf_t	*leaf;
	int	i;

	if (!sv.active || !sv.worldmodel || !r_havepalette)
		return 0;
	if (sv.worldmodel != r_world || r_serial != sat_map_serial)
		R_Sat_NewMap ();

	R_SetupView ();

	r_numfaces = 0;
	r_numquads = 0;
	r_framestamp++;
	r_camu.x = r_cam.x >> 4;
	r_camu.y = r_cam.y >> 4;
	r_camu.z = r_cam.z >> 4;

	leaf = R_ViewLeaf ();
	/* where the player's ears are (sat_sound.c) */
	r_sound_org[0] = r_camu.x; r_sound_org[1] = r_camu.y; r_sound_org[2] = r_camu.z;
	r_sound_ambient[0] = leaf->ambient_sound_level[0];
	r_sound_ambient[1] = leaf->ambient_sound_level[1];
	r_stat_leaf = leaf - r_world->leafs;
	if (leaf != r_oldleaf)
	{
		/* what is visible only changes when the camera enters another leaf */
		r_oldleaf = leaf;
		r_visframe++;
		R_MarkLeaves (leaf);
	}
	R_WalkNode (r_world->nodes);
	R_AddParts ();
	if (t_ready && r_textured)
		M_AddEnts ();

	/* nearest faces first, until the quad budget is spent */
	r_stat_cut = r_stat_missing = r_stat_split = r_stat_coarse = t_spent = 0;
	r_stat_cutticks = 0;
	if (t_ready && r_textured)
	{
		T_Balance ();
		t_budget = t_fill ? 1 << 30 : r_tex_budget;
		t_fill = 0;
		/* these go straight to the hardware side, nearest first, with their depth */
		r_stat_entquads = 0;
		r_numlast = r_stat_quads;
		C_Clear ();
		M_DrawHud ();
		M_DrawWeapon ();
		R_DrawAll (T_DrawFace);
		r_stat_faces = r_numfaces;
		r_stat_quads = r_numquads;
		return r_numquads;
	}
	R_DrawAll (R_DrawFace);

	r_stat_faces = r_numfaces;
	r_stat_quads = r_numquads;
	return r_numquads;
}

/* Hand the quads of the last R_Sat_Frame() to the hardware side, far to near. */
void R_Sat_Emit (void)
{
	int	i, k, xy[8];

	if (t_ready && r_textured)
		return;			/* textured pieces are already on their way */

	for (i = r_numquads - 1; i >= 0; i--)
	{
		for (k = 0; k < 8; k++)
			xy[k] = r_quads[i].xy[k];
		sat_quad (xy, r_quads[i].color, i);
	}
}
