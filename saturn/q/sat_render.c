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

/*
Everything a picture needs over and over is kept in the Saturn's own fast RAM: one look at the
cartridge costs as much as 30 instructions. What does not fit there is packed so that one look
(16 bytes) brings all of it.
*/
#define	R_FASTVERTS	8400
#define	R_FASTFACES	6200
static short		r_vposbuf[R_FASTVERTS * 3];
static unsigned short	r_vmapbuf[R_FASTVERTS];
static unsigned short	r_fvisbuf[R_FASTFACES];
static short		*r_vpos;		/* world vertices, 13.3 */
static unsigned short	*r_vmap;		/* vertex -> its place in r_vc, if it was worked out this picture */
static unsigned short	*r_fvis;		/* face: r_visframe << 1 | SURF_PLANEBACK */

/* a corner shared by several faces is worked out once per picture */
#define	R_MAXCACHE	1536
typedef struct
{
	int	key;		/* vertex | r_curpart */
	short	sx, sy;		/* on the screen (only in front of the camera) */
	int	z;
	int	code;		/* which edges of the view it is outside of */
} rv_t;
static rv_t		r_vc[R_MAXCACHE] __attribute__((aligned(16)));
static int		r_vcount, r_vspare;
static int		r_curpart;		/* 0: the world, else (number of the moving part + 1) << 16 */
static int		r_mat[9] __attribute__((aligned(16)));	/* right, up, forward: 2.16 */
static short		r_vmat[9] __attribute__((aligned(16)));	/* forward, right, up: 2.14, for the vertices */

/* the BSP tree, packed for the walk */
typedef struct
{
	short		vis;			/* r_visframe when something in it can be seen */
	byte		type;			/* of the plane */
	byte		count;			/* faces in it and below it, at most 255 */
	short		mm[6];
	int		dist;			/* of the plane, 16.16 */
	short		child[2];		/* -1: nothing to draw there */
	unsigned short	first, num;		/* faces */
	unsigned short	plane;
	short		items;			/* r_framestamp when something has its place in it or below it */
} rnode_t;
static rnode_t		*r_node;

static int		r_framestamp;
static rvert_t		r_camu;			/* camera position in whole units */
static byte		*r_facecolor;		/* one palette index per face */

static int		r_visframe;		/* goes up when the camera enters another leaf */
static mleaf_t		*r_oldleaf;
static int		r_yaw, r_pitch;		/* whole degrees */
static rvert_t		r_cam;			/* camera position, 28.4 */
static int		r_sintab[360];		/* sine of each degree, 2.12 */
static int		r_right[3], r_up[3], r_fwd[3];	/* 2.12 */
static int		r_plane[4][3];		/* view edges, world space, 2.12 */

/* doors, lifts and other moving parts */
#define	R_MAXPARTS	64
#define	R_MAXPARTFACES	256
typedef struct { msurface_t *surf; int part; int pos; int dist; } rpartface_t;	/* pos: node * 2 + side */
static edict_t		*r_parts[R_MAXPARTS];
static model_t		*r_partmodel[R_MAXPARTS];
static int		r_numparts;
static rvert_t		*r_partcenter;		/* middle of each face that is not part of the world, 28.4 */
static rpartface_t	r_partfaces[R_MAXPARTFACES];
static int		r_numpartfaces;
static rvert_t		r_partcam[R_MAXPARTS];	/* the camera as seen from the part, which has moved */

static unsigned short	r_faces[R_MAXFACES];
static int		r_numfaces;
static rquad_t		*r_quads;		/* only for the flat colors */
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
	r_vpos = m->numvertexes <= R_FASTVERTS ? r_vposbuf : Hunk_AllocName (m->numvertexes * 6, "satverts");
	r_vmap = m->numvertexes <= R_FASTVERTS ? r_vmapbuf : Hunk_AllocName (m->numvertexes * 2, "satverts");
	r_fvis = m->numsurfaces <= R_FASTFACES ? r_fvisbuf : Hunk_AllocName (m->numsurfaces * 2, "satfaces");
	r_visframe = 0;
	r_quads = Hunk_AllocName (R_MAXQUADS * sizeof(rquad_t), "satquads");
	r_facecolor = Hunk_AllocName (m->numsurfaces, "satfaces");
	for (i = 0; i < m->numvertexes; i++)
	{
		r_vpos[i*3] = (short)(int)(m->vertexes[i].position[0] * 8.0f);
		r_vpos[i*3+1] = (short)(int)(m->vertexes[i].position[1] * 8.0f);
		r_vpos[i*3+2] = (short)(int)(m->vertexes[i].position[2] * 8.0f);
	}

	for (i = 0, s = m->surfaces; i < m->numsurfaces; i++, s++)
	{
		r_fvis[i] = (s->flags & SURF_PLANEBACK) ? 1 : 0;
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

	{
		rnode_t	*rn = r_node = Hot_Alloc (m->numnodes * sizeof(rnode_t), "satnodes");
		mnode_t	*mn = m->nodes;

		for (i = 0; i < m->numnodes; i++, rn++, mn++)
		{
			rn->vis = 0;
			rn->type = mn->plane->type;
			for (j = 0; j < 6; j++)
				rn->mm[j] = mn->minmaxs[j];
			rn->dist = mn->plane->fdist;
			for (j = 0; j < 2; j++)
				rn->child[j] = mn->children[j]->contents < 0 ? -1 : mn->children[j] - m->nodes;
			rn->first = mn->firstsurface;
			rn->num = mn->numsurfaces;
			rn->plane = mn->plane - m->planes;
			rn->items = 0;
		}
		for (i = m->numnodes - 1, rn--; i >= 0; i--, rn--)
		{
			c = rn->num;
			for (j = 0; j < 2; j++)
				if (rn->child[j] > i)
					c += r_node[rn->child[j]].count;
			rn->count = c > 255 ? 255 : c;
		}
	}
	n = m->numsurfaces - m->nummodelsurfaces;
	r_partcenter = Hunk_AllocName ((n + 1) * sizeof(rvert_t), "satparts");
	for (i = 0; i < n; i++)
	{
		s = m->surfaces + m->nummodelsurfaces + i;
		for (j = 0; j < s->numedges; j++)
		{
			c = R_FaceVertex (m, s, j);
			r_partcenter[i].x += r_vpos[c*3+0] << 1;
			r_partcenter[i].y += r_vpos[c*3+1] << 1;
			r_partcenter[i].z += r_vpos[c*3+2] << 1;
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

	for (i = 0; i < 3; i++)
	{
		r_mat[i] = r_right[i] << 4;
		r_mat[3 + i] = r_up[i] << 4;
		r_mat[6 + i] = r_fwd[i] << 4;
		r_vmat[i] = r_fwd[i] << 2;
		r_vmat[3 + i] = r_right[i] << 2;
		r_vmat[6 + i] = r_up[i] << 2;
	}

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

/*
The same for the boxes of the tree. clip: the edges that still have to be looked at, one bit
each; a box completely inside an edge has only boxes inside it, which need not look again.
Returns what is left of clip, or -1 when the box is outside. Faces and boxes are in whole units.
*/
static int	r_edge[4][4];		/* x, y, z, distance of the camera */

static __inline__ int R_ClipBox (short *mm, int clip)
{
	int	*e = r_edge[0], bit, a, b, c, d;

	for (bit = 1; bit < 16; bit <<= 1, e += 4)
	{
		if (!(clip & bit))
			continue;
		a = (short)e[0]; b = (short)e[1]; c = (short)e[2]; d = e[3];
		if ((a >= 0 ? mm[3] : mm[0]) * a + (b >= 0 ? mm[4] : mm[1]) * b + (c >= 0 ? mm[5] : mm[2]) * c < d)
			return -1;
		if ((a >= 0 ? mm[0] : mm[3]) * a + (b >= 0 ? mm[1] : mm[4]) * b + (c >= 0 ? mm[2] : mm[5]) * c >= d)
			clip &= ~bit;
	}
	return clip;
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
		{
			unsigned short	*fv = &r_fvis[*mark++ - r_world->surfaces];

			*fv = (*fv & 1) | (r_visframe << 1);
		}
		node = (mnode_t *)leaf;
		do
		{
			if (node->visframe == r_visframe)
				break;
			node->visframe = r_visframe;
			if (node->contents >= 0)
				r_node[node - r_world->nodes].vis = (short)r_visframe;
			node = node->parent;
		} while (node);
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
static int R_AddItem (msurface_t *surf, int part, rvert_t *at);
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
Everything that is not part of the world (moving parts, monsters, items ...) needs its place in
the near to far order too. The walk below finds it on its way: each thing is followed down the
same tree, and noted where the walk will not go deeper on its side of the plane.
*/
static int R_AddItem (msurface_t *surf, int part, rvert_t *at)
{
	rpartface_t	t;
	rnode_t		*rn;
	int		n = 0, side, c, x, y, z;

	if (r_numpartfaces >= R_MAXPARTFACES)
		return 0;
	for (;;)
	{
		rn = &r_node[n];
		rn->items = (short)r_framestamp;
		side = R_PointDist (at, &r_world->planes[rn->plane]) >= 0 ? 0 : 1;
		c = rn->child[side];
		if (c < 0 || r_node[c].vis != (short)r_visframe)
			break;
		n = c;
	}
	t.surf = surf;
	t.part = part;
	t.pos = n * 2 + side;
	x = at->x - r_cam.x; y = at->y - r_cam.y; z = at->z - r_cam.z;
	t.dist = (x < 0 ? -x : x) + (y < 0 ? -y : y) + (z < 0 ? -z : z);
	for (c = r_numpartfaces++; c > 0 && r_partfaces[c - 1].dist > t.dist; c--)
		r_partfaces[c] = r_partfaces[c - 1];
	r_partfaces[c] = t;
	return t.dist;
}

/* Doors, lifts and the like: each face goes where its middle is. */
static void R_AddParts (void)
{
	int		i, j, n, back;
	short		mm[6];
	edict_t		*e;
	model_t		*pm;
	msurface_t	*s;
	rvert_t		cam, p, *c;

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

			R_AddItem (s, i, &p);
		}
	}
}

static void R_DrawFace (int face)
{
	static rvert_t	bufa[R_MAXPOLY], bufb[R_MAXPOLY];
	static short	scr[R_MAXPOLY][2];
	static rv_t	*vidx[64];
	msurface_t	*s = r_world->surfaces + face;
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
		vidx[i] = R_Vertex (vi);
		if (r_vcount == R_MAXCACHE)
			return;
		ormask |= vidx[i]->code & 31;
		andmask &= vidx[i]->code;
	}
	if (andmask)
		return;			/* completely outside one edge of the view */

	if (!ormask)
	{
		/* completely inside (most faces): the corners are ready */
		for (i = 0; i < n; i++)
		{
			scr[i][0] = vidx[i]->sx;
			scr[i][1] = vidx[i]->sy;
		}
	}
	else
	{
		for (i = 0; i < n; i++)
		{
			R_VertexPos (vidx[i]->key & 0xffff, &bufa[i]);
		}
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
	color = r_facecolor[face];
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

static void R_DrawFaces (int face, int count, int want)
{
	for (; count > 0; count--, face++)
		if (r_fvis[face] == want)
			R_DrawFace (face);
}

static void	(*s_draw) (int first, int count, int want);	/* the faces whose r_fvis is want */

/* The things whose place is on this side of this node, nearest first. */
static void S_Items (int pos)
{
	rpartface_t	*pf = r_partfaces;
	int		i, face;

	for (i = r_numpartfaces; i > 0; i--, pf++)
	{
		if (pf->pos != pos)
			continue;
		if (!pf->surf)
		{
			if (s_num < S_MAXRECS)
			{
				s_recs[s_num].flags = S_ENT;
				s_recs[s_num].image = pf->part;
				S_MEM (s_count) = ++s_num;
			}
			continue;
		}
		/* the part has moved: same as the camera having moved the other way */
		S_SetCam (&r_partcam[pf->part]);
		r_curpart = (pf->part + 1) << 16;
		face = pf->surf - r_world->surfaces;
		s_draw (face, 1, r_fvis[face]);
		S_SetCam (&r_cam);
		r_curpart = 0;
	}
}

/* Near to far through the tree, drawing. What is outside the view is left out whole. */
static void S_Walk (int num, int clip)
{
	rnode_t		*node;
	mplane_t	*plane;
	fixed64_t	d;
	int		side, c, items;

	while (num >= 0)
	{
		node = &r_node[num];
		if (node->vis != (short)r_visframe)
			return;
		items = node->items == (short)r_framestamp;
		if (clip)
		{
			c = R_ClipBox (node->mm, clip);
			if (c >= 0)
				clip = c;
			else if (!items)
				return;
		}

		/* camera 28.4 -> 16.16 is << 12; plane normal 2.30, distance 16.16 */
		if (node->type < 3)
		{
			/* most walls and floors are square to an axis: no multiply needed */
			side = ((&r_cam.x)[node->type] << 12) >= node->dist ? 0 : 1;
		}
		else
		{
			plane = &r_world->planes[node->plane];
			d = (fixed64_t)(r_cam.x << 12) * plane->fnormal[0]
			  + (fixed64_t)(r_cam.y << 12) * plane->fnormal[1]
			  + (fixed64_t)(r_cam.z << 12) * plane->fnormal[2];
			side = (d >> 30) >= node->dist ? 0 : 1;
		}

		/* the side the camera is on first */
		if (items)
			S_Items (num * 2 + side);
		if (node->child[side] >= 0)
			S_Walk (node->child[side], clip);

		/* its own faces: seen from here, and facing the camera */
		if (node->num)
			s_draw (node->first, node->num, ((r_visframe << 1) | side) & 0xffff);

		/* then the far side */
		if (items)
			S_Items (num * 2 + !side);
		num = node->child[!side];
	}
}

static void R_DrawAll (void (*draw) (int, int, int))
{
	s_num = 0;
	S_SetCam (&r_cam);
	r_curpart = 0;
	r_vcount = 0;
	s_draw = draw;
	S_Walk (0, 15);
}

static __inline__ int S_Hidden (srec_t *r)
{
	if (r->flags & S_ENT)
		return M_EntHidden (r->image);
	return !(r->flags & S_NOTEST) && C_Hidden (r->xy);
}

/* The second CPU's whole job for a picture. */
static void S_Main (void *unused)
{
	int	i;

	R_DrawAll (S_Faces);

	S_MEM (s_wants) = 1;
	i = 0;
	if (S_MEM (s_mine))
		while ((i = S_MEM (s_from)) < 0)
			S_PAUSE ();
	if (!i)
		C_Clear ();
	while (i < s_num)
	{
		srec_t	*r = &s_recs[i];

		i += r->flags & S_SPLIT ? 3 : 1;
		if (S_Hidden (r))
			r->flags |= S_GONE;
		S_MEM (s_checked) = i;
	}
	S_MEM (s_checked) = s_num;
	S_MEM (s_done) = 1;
}

extern void	sat_second_cpu (void (*job) (void *));	/* main.c: starts it, and empties the cache of this one */

/* Before the memory a picture is made from goes away (a new map). */
void R_Sat_Stop (void)
{
	if (s_busy)
		while (!S_MEM (s_done))
			;
	s_busy = 0;
}

static void R_Consume (void)
{
	int	i = 0, n, mine;
	srec_t	*r;

	S_MEM (s_mine) = 1;
	mine = !S_MEM (s_wants);
	if (mine)
		C_Clear ();
	else
		S_MEM (s_from) = 0;		/* it began already, or will now */
	for (;;)
	{
		if (mine && S_MEM (s_wants))
		{
			mine = 0;
			S_MEM (s_from) = i;
		}
		n = mine ? S_MEM (s_count) : S_MEM (s_checked);
		if (i >= n)
		{
			if (!mine && S_MEM (s_done) && S_MEM (s_checked) <= i)
				return;
			S_PAUSE ();
			continue;
		}
		r = &s_recs[i];
		i += r->flags & S_SPLIT ? 3 : 1;
		if (mine ? S_Hidden (r) : r->flags & S_GONE)
			continue;
		if (r->flags & S_SOLID)
			T_DrawRec (r);
		else if (r->flags & S_ENT)
			M_DrawEnt (r->image);
		else
			T_Split (r);
	}
}

/*
A picture in two halves. R_Sat_Begin finds the faces and sets the second CPU to work; between
the two the first CPU is free for the game. R_Sat_End draws.
*/
int R_Sat_Begin (void)

{
	mleaf_t	*leaf;
	int	i;

	if (!sv.active || !sv.worldmodel || !r_havepalette)
		return 0;
	if (sv.worldmodel != r_world || r_serial != sat_map_serial)
		R_Sat_NewMap ();

	R_SetupView ();

	r_vcount = r_curpart = 0;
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
	for (i = 0; i < 4; i++)
	{
		r_edge[i][0] = r_plane[i][0];
		r_edge[i][1] = r_plane[i][1];
		r_edge[i][2] = r_plane[i][2];
		r_edge[i][3] = r_camu.x * r_plane[i][0] + r_camu.y * r_plane[i][1] + r_camu.z * r_plane[i][2];
	}
	r_numpartfaces = 0;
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
		r_numlast = r_stat_quads;
		S_MEM (s_count) = S_MEM (s_checked) = S_MEM (s_wants) = S_MEM (s_mine) = 0;
		S_MEM (s_from) = -1;
		S_MEM (s_done) = 0;
		s_busy = 1;
		sat_second_cpu (S_Main);
		return 1;
	}
	return 1;
}

int R_Sat_End (void)
{
	if (!r_world || !r_havepalette || !sv.active || sv.worldmodel != r_world || r_serial != sat_map_serial)
	{
		R_Sat_Stop ();
		return 0;
	}
	if (t_ready && r_textured)
	{
		if (!s_busy)
			return 0;
		/* these go straight to the hardware side, nearest first, with their depth */
		r_stat_entquads = 0;
		M_DrawHud ();
		M_DrawWeapon ();
		R_Consume ();
		s_busy = 0;
		r_stat_faces = r_numfaces;
		r_stat_quads = r_numquads;
		return r_numquads;
	}
	R_DrawAll (R_DrawFaces);

	r_stat_faces = r_numfaces;
	r_stat_quads = r_numquads;
	return r_numquads;
}

int R_Sat_Frame (void)
{
	return R_Sat_Begin () ? R_Sat_End () : 0;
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
