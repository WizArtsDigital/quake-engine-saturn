/*
Quake Engine - Sega Saturn port
sat_player.c: the one local player.

On the PC the player sits behind a network connection, even alone. Here the
pad goes straight into the player's movement, and id's own server code does
the rest: walking, stairs, jumping, triggers, doors, level changes. Host.c
calls Sat_RunClient where it used to read network messages.

New file, written for this port. GPL v2 or later.
*/
#include "quakedef.h"

/* ---- supplied by main.c ---- */
extern void	sat_message (char *text, int center);

extern int	sat_map_serial;

#define	BTN_LEFT	1
#define	BTN_RIGHT	2
#define	BTN_UP		4
#define	BTN_DOWN	8
#define	BTN_L		16
#define	BTN_R		32
#define	BTN_LOOKUP	64
#define	BTN_LOOKDOWN	128
#define	BTN_ATTACK	256
#define	BTN_JUMP	512
#define	BTN_WEAPON	1024

#define	P_SPEED		320.0f		/* running speed, units per second */

static int	p_yaw, p_pitch;		/* where the player looks, whole degrees */
static int	p_buttons;		/* held now */
static int	p_pressed;		/* pressed at any time since the last game step */
static int	p_serial = -1;		/* the map the player is in */
static int	p_ready;
static int	p_org[3], p_old[3];	/* eye position now and one step ago, 28.4 */
static int	p_smoothz;		/* eye height, smoothed over stairs */
static int	p_ground, p_nextweapon;

/* what the renderer shows in the player's hands (sat_model.h) */
extern int	r_weapon_model, r_weapon_frame, r_weapon_bob;

/* The pad, once per picture. ticks: how long the last picture took, in 1/60 s: turning is as fast at any picture rate. */
void QSat_Input (int buttons, int ticks)
{
	if (buttons & ~p_buttons & BTN_WEAPON)
		p_nextweapon = 1;
	p_buttons = buttons;
	p_pressed |= buttons;
	if (buttons & BTN_LEFT)  p_yaw += 2 * ticks;
	if (buttons & BTN_RIGHT) p_yaw -= 2 * ticks;
	if (buttons & BTN_LOOKDOWN) p_pitch += ticks;
	if (buttons & BTN_LOOKUP)   p_pitch -= ticks;
	if (p_pitch > 70) p_pitch = 70;
	if (p_pitch < -70) p_pitch = -70;
	if (p_yaw >= 360) p_yaw -= 360;
	if (p_yaw < 0) p_yaw += 360;
}

/* Chance: the same row of numbers on every machine, so that a demo repeats. */
unsigned int	sat_seed = 1;

int Sat_Rand (void)
{
	sat_seed = sat_seed * 1103515245 + 12345;
	return (sat_seed >> 16) & 0x7fff;
}

/* The demo player (sat_demo.c) reads and sets where he looks. */
void QSat_Aim (int *yaw, int *pitch, int set)
{
	if (set)
	{
		p_yaw = *yaw;
		p_pitch = *pitch;
	}
	*yaw = p_yaw;
	*pitch = p_pitch;
}

/* Put the player into the map: what the PC does after a network sign-on. */
static void Sat_EnterMap (client_t *c)
{
	edict_t	*ent = c->edict;
	int	i;

	if (!c->active)
	{
		/* first map since power on */
		memset (c, 0, sizeof(*c));
		c->edict = ent = EDICT_NUM(1);
		strcpy (c->name, "player");
		c->active = true;
		c->message.data = c->msgbuf;
		c->message.maxsize = sizeof(c->msgbuf);
		c->message.allowoverflow = true;
		pr_global_struct->self = EDICT_TO_PROG(ent);
		PR_ExecuteProgram (pr_global_struct->SetNewParms);
		for (i = 0; i < NUM_SPAWN_PARMS; i++)
			c->spawn_parms[i] = (&pr_global_struct->parm1)[i];
	}

	memset (&ent->v, 0, progs->entityfields * 4);
	ent->v.colormap = NUM_FOR_EDICT(ent);
	ent->v.team = 1;
	ent->v.netname = c->name - pr_strings;
	for (i = 0; i < NUM_SPAWN_PARMS; i++)
		(&pr_global_struct->parm1)[i] = c->spawn_parms[i];
	pr_global_struct->time = sv.time;
	pr_global_struct->self = EDICT_TO_PROG(ent);
	PR_ExecuteProgram (pr_global_struct->ClientConnect);
	pr_global_struct->self = EDICT_TO_PROG(ent);
	PR_ExecuteProgram (pr_global_struct->PutClientInServer);

	c->spawned = true;
	p_serial = sat_map_serial;
	p_pitch = 0;
	p_ready = 0;
	ent->v.fixangle = 1;		/* face the way the start point says */
}

/* Once per game step, before the world moves. */
void Sat_RunClient (void)
{
	client_t	*c = svs.clients;
	edict_t		*ent;

	host_client = c;
	if (p_serial != sat_map_serial || !c->active || !c->spawned)
		Sat_EnterMap (c);
	sv_player = ent = c->edict;

	if (ent->v.fixangle)
	{
		/* a start point, teleporter or the end-of-level camera turned the player */
		p_yaw = (((int)ent->v.angles[YAW]) % 360 + 360) % 360;
		p_pitch = (int)ent->v.angles[PITCH];
		ent->v.fixangle = 0;
		p_ready = 0;
	}

	ent->v.v_angle[PITCH] = p_pitch;
	ent->v.v_angle[YAW] = p_yaw;
	ent->v.v_angle[ROLL] = 0;
	c->cmd.forwardmove = (p_buttons & BTN_UP ? P_SPEED : 0) - (p_buttons & BTN_DOWN ? P_SPEED : 0);
	c->cmd.sidemove = (p_buttons & BTN_R ? P_SPEED : 0) - (p_buttons & BTN_L ? P_SPEED : 0);
	c->cmd.upmove = 0;
	ent->v.button0 = (p_pressed & BTN_ATTACK) != 0;
	ent->v.button2 = (p_pressed & BTN_JUMP) != 0;
	p_pressed = p_buttons;
	if (p_nextweapon)
	{
		ent->v.impulse = 10;		/* id's "next weapon" */
		p_nextweapon = 0;
	}

	SV_ClientThink ();
}

/* The player moved (first half of a step): remember the eye position. */
void Sat_PlayerMoved (void)
{
	edict_t	*ent = svs.clients[0].edict;
	int	i, d, jump = 0;

	for (i = 0; i < 3; i++)
	{
		p_old[i] = p_org[i];
		p_org[i] = (int)((ent->v.origin[i] + ent->v.view_ofs[i]) * 16.0f);
		d = p_org[i] - p_old[i];
		if (d > 100 << 4 || d < -(100 << 4))
			jump = 1;		/* teleported: do not glide there */
	}
	p_ground = ((int)ent->v.flags & FL_ONGROUND) != 0;
	r_weapon_model = 0;
	if (ent->v.weaponmodel && ent->v.health > 0)
		r_weapon_model = SV_ModelIndex (pr_strings + ent->v.weaponmodel);
	r_weapon_frame = (int)ent->v.weaponframe;
	if (jump || !p_ready || ent->v.fixangle)
	{
		for (i = 0; i < 3; i++)
			p_old[i] = p_org[i];
		p_smoothz = p_org[2];
		p_ready = 1;
	}
}

/*
The camera. The game moves 15 times a second and the picture up to 30 times, so
a picture shows a point in between. part: how far into the step, 0 to 4 quarters.
*/
int QSat_View (int part, int *x, int *y, int *z, int *yaw, int *pitch)
{
	int	h;

	if (!sv.active || p_serial != sat_map_serial || !p_ready)
		return 0;
	*x = p_old[0] + ((p_org[0] - p_old[0]) * part >> 2);
	*y = p_old[1] + ((p_org[1] - p_old[1]) * part >> 2);
	h  = p_old[2] + ((p_org[2] - p_old[2]) * part >> 2);
	if (p_ground && h > p_smoothz)
	{
		/* up a stair: rise over a few pictures, never more than 12 units behind */
		p_smoothz += 43;
		if (p_smoothz > h) p_smoothz = h;
		if (p_smoothz < h - (12 << 4)) p_smoothz = h - (12 << 4);
	}
	else
		p_smoothz = h;
	*z = p_smoothz;
	*yaw = p_yaw;
	*pitch = p_pitch;
	return 1;
}

/* For the status line. */
void QSat_PlayerInfo (char *map, int *skill_, int *health, int *x, int *y, int *z)
{
	edict_t	*ent = svs.clients[0].edict;

	strcpy (map, sv.name);
	*skill_ = current_skill;
	*health = 0;
	if (!sv.active || !ent || p_serial != sat_map_serial)
		return;
	*health = (int)ent->v.health;
	*x = p_org[0] >> 4; *y = p_org[1] >> 4; *z = p_org[2] >> 4;
}
