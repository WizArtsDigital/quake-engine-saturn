/*
Quake Engine - Sega Saturn port
sat_demo.c: the game plays itself. Follows a route through a level, shoots at
what it sees and presses the buttons on the way, with the same controls and
the same rules as a player. Only used when main.c is built with DEMO set to 1.

New file, written for this port. GPL v2 or later.
*/
#include "quakedef.h"

#define	D_WALK	0		/* pass by here */
#define	D_PRESS	1		/* walk into it for a while (a button) */
#define	D_LOWER	2		/* stand here until the lift is below z */
#define	D_HIGHER 3		/* ... above z */
#define	D_STAND	4		/* walk here exactly */

typedef struct { short x, y, z, what; } spot_t;

extern void	QSat_Aim (int *yaw, int *pitch, int set);	/* sat_player.c */

#define	D_MAX	400
static spot_t	d_route[D_MAX] =
{
#include "sat_demo.h"
};
int		d_count, d_at;		/* host test: the route is made while playing */
static int	d_time, d_stuck, d_steps, d_side, d_best, d_lost;
static edict_t	*d_enemy;
static int	d_wantyaw, d_wantpitch, d_fire, d_move;
int		d_shots;
static edict_t	*d_item;
static float	d_itemx, d_itemy;
static int	d_itemtime, d_itemrest, d_box;
static int	d_far, d_farstep;
extern int	q_intermission;

void QSat_DemoAdd (int x, int y, int z, int what)
{
	if (d_count < D_MAX)
	{
		d_route[d_count].x = x; d_route[d_count].y = y; d_route[d_count].z = z;
		d_route[d_count++].what = what;
	}
}

static int D_Turn (int from, int to)
{
	int	d = (to - from) % 360;

	if (d > 180) d -= 360;
	if (d < -180) d += 360;
	return d;
}

static int D_Yaw (float dx, float dy)
{
	int	a = (int)(atan2 (dy, dx) * 57.29578 + 360.5);

	return a % 360;
}

/* The nearest living monster in plain sight. */
static edict_t *D_Look (edict_t *me)
{
	edict_t	*e, *found = NULL;
	int	i, n, k, d, best, last = 0;
	float	dx, dy, dz;
	vec3_t	eye, to;
	trace_t	t;

	VectorAdd (me->v.origin, me->v.view_ofs, eye);
	for (k = 0; k < 3; k++)
	{
		best = 620;
		found = NULL;
		for (i = 2, e = EDICT_NUM(2); i < sv.num_edicts; i++, e = NEXT_EDICT(e))
		{
			if (e->free || !((int)e->v.flags & FL_MONSTER) || e->v.health <= 0)
				continue;
			dx = e->v.origin[0] - me->v.origin[0]; if (dx < 0) dx = -dx;
			dy = e->v.origin[1] - me->v.origin[1]; if (dy < 0) dy = -dy;
			dz = e->v.origin[2] - me->v.origin[2]; if (dz < 0) dz = -dz;
			if (dz > 200)
				continue;
			n = (int)(dx > dy ? dx + dy * 0.5f : dy + dx * 0.5f);
			d = n * 1024 + i;
			if (n < best && d > last)
			{
				best = n;
				found = e;
			}
		}
		if (!found)
			return NULL;
		last = best * 1024 + NUM_FOR_EDICT(found);
		VectorCopy (found->v.origin, to);
		to[2] += 10;
		t = SV_Move (eye, vec3_origin, vec3_origin, to, false, me);
		if (t.fraction == 1 || t.ent == found)
			return found;
	}
	return NULL;
}

/* Is it safe to go that way (degrees)? Dry floor there, counting how fast he moves already. */
static int D_Safe (edict_t *me, int way)
{
	float	a = way * 0.0174533f, c = cos (a), sn = sin (a);
	vec3_t	from, to;
	trace_t	t;
	int	i;

	for (i = 1; i <= 2; i++)
	{
		from[0] = me->v.origin[0] + me->v.velocity[0] * 0.12f * i + c * 26 * i;
		from[1] = me->v.origin[1] + me->v.velocity[1] * 0.12f * i + sn * 26 * i;
		from[2] = me->v.origin[2];
		VectorCopy (from, to);
		to[2] -= 50;
		t = SV_Move (from, vec3_origin, vec3_origin, to, true, me);
		if (t.startsolid)
			return i > 1;			/* a wall: he only bumps into it */
		if (t.fraction == 1)
			return 0;
		if (SV_PointContents (t.endpos) < CONTENTS_SOLID)
			return 0;			/* slime */
	}
	return 1;
}

/* The button here has been pressed */
static int D_Pressed (spot_t *s)
{
	edict_t	*e;
	int	i;

	for (i = 2, e = EDICT_NUM(2); i < sv.num_edicts; i++, e = NEXT_EDICT(e))
	{
		if (e->free || strcmp (pr_strings + e->v.classname, "func_button"))
			continue;
		if (s->x < e->v.absmin[0] - 70 || s->x > e->v.absmax[0] + 70 || s->y < e->v.absmin[1] - 70
			|| s->y > e->v.absmax[1] + 70 || s->z < e->v.absmin[2] - 70 || s->z > e->v.absmax[2] + 70)
			continue;
		return e->v.frame != 0;
	}
	return 0;
}

/* How far is the nearest box that explodes? */
static int D_Box (edict_t *me, float *p)
{
	edict_t	*e;
	int	i, n, best = 9999;
	float	dx, dy, dz;

	for (i = 2, e = EDICT_NUM(2); i < sv.num_edicts; i++, e = NEXT_EDICT(e))
	{
		if (e->free || e->v.takedamage == 0 || strncmp (pr_strings + e->v.classname, "misc_explobox", 13))
			continue;
		dx = (e->v.absmin[0] + e->v.absmax[0]) * 0.5f - p[0];
		dy = (e->v.absmin[1] + e->v.absmax[1]) * 0.5f - p[1];
		dz = (e->v.absmin[2] + e->v.absmax[2]) * 0.5f - p[2];
		n = (int)sqrt (dx * dx + dy * dy + dz * dz);
		if (n < best)
			best = n;
	}
	return best;
}

/* Can he simply walk there: nothing in the way, floor all along, no big step? */
static int D_CanWalk (edict_t *me, vec3_t goal)
{
	vec3_t	from, to, at;
	trace_t	t;
	int	i, n;
	float	z = me->v.origin[2];

	VectorCopy (me->v.origin, from);
	VectorCopy (goal, to);
	from[2] += 4;
	to[2] = goal[2] + 28;
	t = SV_Move (from, vec3_origin, vec3_origin, to, true, me);
	if (t.fraction < 1)
		return 0;
	n = (int)((fabs (to[0] - from[0]) + fabs (to[1] - from[1])) / 32) + 1;
	for (i = 1; i <= n; i++)
	{
		at[0] = from[0] + (to[0] - from[0]) * i / n;
		at[1] = from[1] + (to[1] - from[1]) * i / n;
		at[2] = z + 8;
		VectorCopy (at, to);
		to[2] = z - 60;
		t = SV_Move (at, vec3_origin, vec3_origin, to, true, me);
		if (t.startsolid || t.fraction == 1 || t.endpos[2] > z - 5 || t.endpos[2] < z - 44)
			return 0;
		if (SV_PointContents (t.endpos) < CONTENTS_SOLID)
			return 0;			/* slime */
		VectorCopy (goal, to);
	}
	return 1;
}

/* Something useful close by, when he needs it. */
static edict_t *D_Item (edict_t *me)
{
	edict_t	*e, *found = NULL;
	int	i, n, best = 420;
	char	*name;
	float	dx, dy;
	vec3_t	mid;

	for (i = 2, e = EDICT_NUM(2); i < sv.num_edicts; i++, e = NEXT_EDICT(e))
	{
		if (e->free || e->v.solid != SOLID_TRIGGER || !e->v.model)
			continue;
		name = pr_strings + e->v.classname;
		if (!strcmp (name, "item_health"))
		{
			if (me->v.health > 75)
				continue;
		}
		else if (!strcmp (name, "item_shells") || !strcmp (name, "backpack"))
		{
			if (me->v.ammo_shells > 40)
				continue;
		}
		else if (strcmp (name, "item_armor1") || me->v.armorvalue > 50)
		{
			if (strcmp (name, "") || me->v.ammo_shells > 40)	/* dropped backpacks have no name */
				continue;
		}
		mid[0] = (e->v.absmin[0] + e->v.absmax[0]) * 0.5f;
		mid[1] = (e->v.absmin[1] + e->v.absmax[1]) * 0.5f;
		mid[2] = e->v.absmin[2];
		dx = mid[0] - me->v.origin[0]; dy = mid[1] - me->v.origin[1];
		if (fabs (mid[2] - me->v.origin[2]) > 60)
			continue;
		n = (int)sqrt (dx * dx + dy * dy);
		if (n < best && D_CanWalk (me, mid))
		{
			best = n;
			found = e;
			d_itemx = mid[0]; d_itemy = mid[1];
		}
	}
	return found;
}

/* Once per game step (15 a second): what to do. */
static void D_Think (edict_t *me, int yaw)
{
	spot_t	*s;
	float	dx, dy, dz;
	int	near, dist;

	d_steps++;
	d_fire = d_move = 0;
	if (!(d_steps & 3))
		d_box = D_Box (me, me->v.origin);
	if (!(d_steps & 1) || !d_enemy || d_enemy->free || d_enemy->v.health <= 0)
		d_enemy = D_Look (me);
	if (d_enemy)
	{
		dx = d_enemy->v.origin[0] + d_enemy->v.velocity[0] * 0.05f - me->v.origin[0];
		dy = d_enemy->v.origin[1] + d_enemy->v.velocity[1] * 0.05f - me->v.origin[1];
		dz = d_enemy->v.origin[2] - me->v.origin[2] - 12;
		d_wantyaw = D_Yaw (dx, dy);
		dist = (int)sqrt (dx * dx + dy * dy);
		d_wantpitch = -(int)(atan2 (dz, dist) * 57.29578);
		near = D_Turn (yaw, d_wantyaw);
		if (near < 0) near = -near;
		/* a shot only when it will hit: the target gets smaller with distance */
		d_fire = near <= 2 + 700 / (dist + 1) && dist < 560;
		if (dist < 420)
		{
			/* side to side, where there is floor */
			if (!(d_steps % 11))
				d_side = d_side > 0 ? -1 : 1;
			if (d_side && D_Safe (me, yaw - 90 * d_side))
				d_move = d_side > 0 ? 32 : 16;
			else
				d_side = -d_side;
			if (dist < 90 && D_Safe (me, yaw + 180))
				d_move |= 8;
		}
		else
			d_move = D_Safe (me, yaw) ? 4 : 0;
		if (d_box < 190)
		{
			/* a shot here would blow him up as well: get away from it first */
			d_fire = 0;
			if (dist > 60 && D_Safe (me, yaw + 180))
				d_move = 8;
		}
		if (dist >= 420 && near > 25)
			d_move = 0;
		d_stuck = 0;
		return;
	}
	/* no way on for 40 seconds: start over */
	if (d_at > d_far) { d_far = d_at; d_farstep = d_steps; }
	if (d_steps - d_farstep > 600)
	{
		Cbuf_AddText ("map e1m1\n");
		d_at = d_time = d_stuck = d_far = 0;
		d_farstep = d_steps;
		d_item = NULL;
		return;
	}
	d_wantpitch = 0;
	/* pick up what lies close by and helps, then back to the route */
	if (d_itemrest > 0)
		d_itemrest--;
	if (d_item && (d_item->free || d_item->v.solid != SOLID_TRIGGER || !d_item->v.model || ++d_itemtime > 45))
	{
		if (d_itemtime > 45)
			d_itemrest = 75;
		d_item = NULL;
		d_stuck = 0; d_best = 99999;
	}
	if (!d_item && !d_itemrest && !(d_steps & 3) && d_at < D_MAX && d_route[d_at].what == D_WALK)
	{
		d_item = D_Item (me);
		d_itemtime = 0;
	}
	if (d_item)
	{
		d_wantyaw = D_Yaw (d_itemx - me->v.origin[0], d_itemy - me->v.origin[1]);
		near = D_Turn (yaw, d_wantyaw);
		if (near > -30 && near < 30)
			d_move = 4;
		return;
	}
	if (d_at >= D_MAX || (d_at >= d_count && !d_route[d_at].what && !d_route[d_at].x && !d_route[d_at].y))
		return;					/* the end of the route */
	s = &d_route[d_at];
	dx = s->x - me->v.origin[0];
	dy = s->y - me->v.origin[1];
	dist = (int)sqrt (dx * dx + dy * dy);
	switch (s->what)
	{
	case D_LOWER:
		if (me->v.origin[2] < s->z) d_at++;
		break;
	case D_HIGHER:
		if (me->v.origin[2] > s->z) d_at++;
		break;
	case D_PRESS:
		/* pushing against it for a moment: only then go on */
		if (me->v.velocity[0] * me->v.velocity[0] + me->v.velocity[1] * me->v.velocity[1] < 40 * 40)
			d_time++;
		if (D_Pressed (s)) { d_at++; d_time = 0; break; }
		if (d_time > 45)
		{
			/* pushing in the wrong place: once more from the spot before */
			d_time = 0;
			while (d_at > 0 && d_route[d_at].what)
				d_at--;
			break;
		}
		d_wantyaw = D_Yaw (dx, dy);
		near = D_Turn (yaw, d_wantyaw);
		d_move = near > -30 && near < 30 ? 4 : 0;
		break;
	default:
		if (dist < (s->what == D_STAND ? 14 : 30))
		{
			d_at++;
			d_stuck = 0; d_best = 99999;
			d_move = s->what == D_STAND ? 0 : 4;
			break;
		}
		d_wantyaw = D_Yaw (dx, dy);
		near = D_Turn (yaw, d_wantyaw);
		if (near < 0) near = -near;
		if (near < (dist < 100 ? 25 : 60))
			d_move = 4;
		if (dist < d_best - 4) { d_best = dist; d_stuck = 0; }
		else if (++d_stuck > 22)
		{
			d_move |= 512 | (d_steps & 32 ? 16 : 32);	/* something is in the way */
			if (d_stuck > 55)
			{
				/* try from the spot before, or the one before that */
				d_stuck = 0; d_best = 99999;
				d_at -= 1 + (++d_lost & 1);
				if (d_at < 0) d_at = 0;
				while (d_at > 0 && d_route[d_at].what)
					d_at++;
			}
		}
	}
}

/* Once per picture, before the pad is handed over. half: 1 for the picture between two steps */
int QSat_Demo (int half)
{
	edict_t	*me = svs.clients ? svs.clients[0].edict : NULL;
	int	yaw, pitch, d, m;

	static int	dead;

	if (sv.active && me && me->v.health <= 0 && sv.time > 2)
	{
		/* killed: from the top, once the level is back */
		d_at = d_time = d_stuck = d_far = 0;
		d_farstep = d_steps;
		d_enemy = d_item = NULL;
		return ++dead % 60 > 55 ? 256 : 0;
	}
	if (!sv.active || !me || sv.time < 2 || me->v.health <= 0 || strcmp (sv.name, "e1m1") || q_intermission)
		return 0;
	QSat_Aim (&yaw, &pitch, 0);
	if (!half)
		D_Think (me, yaw);
	/* turn like a hand on a pad: fast when far off, gentle at the end */
	d = D_Turn (yaw, d_wantyaw);
	m = d_enemy ? 11 : 7;
	if (d > m) d = m; else if (d < -m) d = -m; else d = d > 3 || d < -3 ? d * 2 / 3 : d;
	yaw = (yaw + d + 360) % 360;
	d = d_wantpitch - pitch;
	if (d > 3) d = 3;
	if (d < -3) d = -3;
	pitch += d;
	QSat_Aim (&yaw, &pitch, 1);
	if (d_fire) d_shots++;
	return d_move | (d_fire ? 256 : 0);
}
void *QSat_Route (void) { return d_route; }

void QSat_DemoStart (int seed)
{
	extern unsigned int	sat_seed;

	sat_seed = seed;
	Cbuf_AddText ("skill 1\nmap e1m1\n");
}
