/*
Quake Engine - Sega Saturn port
sat_photo.c: poses the game for screenshots. Only used when main.c is built
with PHOTO set to 1.

New file, written for this port. GPL v2 or later.
*/
#include "quakedef.h"

typedef struct
{
	char	*map;
	short	x, y, z, yaw, pitch;	/* where the player stands and looks */
	byte	weapon;			/* 0: what he has, or id's impulse number */
	byte	run, fire;		/* pictures of play before the shot, the last of them firing */
} pose_t;

static pose_t	poses[] =
{
#include "sat_photo.h"
};
#define	NUMPOSES	((int)(sizeof(poses) / sizeof(poses[0])))

int		photo_shot;		/* 1 and up while a picture is held still, 0 while it is set up */
static int	ph_pose, ph_time, ph_placed;

/* Once per picture, before QSat_Input. hold: pictures to stand still. Returns the buttons. */
int QSat_Photo (int hold)
{
	pose_t	*p = &poses[ph_pose];
	edict_t	*e = svs.clients ? svs.clients[0].edict : NULL;

	if (ph_pose >= NUMPOSES || !sv.active || !e)
		return 0;
	if (strcmp (sv.name, p->map))
	{
		if (!ph_time++)
			Cbuf_AddText (va ("skill 1\nmap %s\n", p->map));
		return 0;
	}
	if (!ph_placed)
	{
		if (sv.time < 2)		/* everything has landed on the floor */
			return 0;
		e->v.origin[0] = p->x; e->v.origin[1] = p->y; e->v.origin[2] = p->z;
		VectorCopy (vec3_origin, e->v.velocity);
		e->v.angles[PITCH] = p->pitch; e->v.angles[YAW] = p->yaw; e->v.angles[ROLL] = 0;
		e->v.fixangle = 1;
		e->v.health = 100;
		e->v.ammo_shells = 40; e->v.ammo_nails = 80; e->v.currentammo = 40;
		e->v.items = (int)e->v.items | IT_SUPER_SHOTGUN | IT_NAILGUN;
		if (p->weapon)
			e->v.impulse = p->weapon;
		SV_LinkEdict (e, false);
		ph_placed = 1;
		ph_time = 0;
	}
	ph_time++;
	if (ph_time > p->run)
	{
		photo_shot = ph_pose + 1;
		if (ph_time > p->run + hold)
		{
			photo_shot = 0;
			ph_placed = ph_time = 0;
			ph_pose++;
		}
		return 0;
	}
	return ph_time > p->run - p->fire ? 256 : 0;
}
