/*
Quake Engine - Sega Saturn port
sat_events.c: what the game tells the player's screen and ears.

On the PC, blood, explosions, lightning and end-of-level screens travel from
the game to the client in network messages. The messages are still written;
this file reads them on the spot. It also gathers the numbers for the status
bar.

New file, written for this port. GPL v2 or later.
*/
#include "quakedef.h"

extern void	R_Sat_Burst (int *org, int *dir, int color, int count, int kind);
extern void	R_Sat_Beam (int ent, int *from, int *to);
extern void	SatS_StartOwn (int which, int *org);
extern void	sat_message (char *text, int center);
extern void	sat_cdtrack (int track, int loop);

int		q_intermission;			/* 1: end of level numbers, 2: end of episode text */
static int	q_leveltime;

static byte	*e_p, *e_end;

static int E_Byte (void) { return e_p < e_end ? *e_p++ : 0; }
static int E_Char (void) { return (signed char)E_Byte (); }
static int E_Short (void) { int a = E_Byte (); return (short)(a | E_Byte () << 8); }
static char *E_String (void)
{
	char	*s = (char *)e_p;

	while (e_p < e_end && *e_p)
		e_p++;
	e_p++;
	return s;
}
/* 13.3 in the message, whole units here */
static void E_Pos (int *org) { org[0] = E_Short () >> 3; org[1] = E_Short () >> 3; org[2] = E_Short () >> 3; }

static void E_TempEntity (void)
{
	static int	none[3] = {0, 0, 0};
	int		type, org[3], end[3], ent, r;

	type = E_Byte ();
	switch (type)
	{
	case TE_LIGHTNING1:
	case TE_LIGHTNING2:
	case TE_LIGHTNING3:
		ent = E_Short ();
		E_Pos (org);
		E_Pos (end);
		R_Sat_Beam (ent, org, end);
		return;
	}
	E_Pos (org);
	switch (type)
	{
	case TE_WIZSPIKE:
		R_Sat_Burst (org, none, 20, 10, 0);
		SatS_StartOwn (0, org);
		break;
	case TE_KNIGHTSPIKE:
		R_Sat_Burst (org, none, 226, 10, 0);
		SatS_StartOwn (1, org);
		break;
	case TE_SPIKE:
	case TE_SUPERSPIKE:
		R_Sat_Burst (org, none, 0, type == TE_SPIKE ? 6 : 10, 0);
		r = rand () % 5;
		SatS_StartOwn (r ? 2 : 3 + rand () % 3, org);
		break;
	case TE_GUNSHOT:
		R_Sat_Burst (org, none, 0, 5, 0);
		break;
	case TE_EXPLOSION:
	case TE_TAREXPLOSION:
		R_Sat_Burst (org, none, 107, 24, 1);
		SatS_StartOwn (6, org);
		break;
	case TE_LAVASPLASH:
		R_Sat_Burst (org, none, 224, 24, 2);
		break;
	case TE_TELEPORT:
		R_Sat_Burst (org, none, 7, 24, 2);
		break;
	}
}

static void E_Read (sizebuf_t *buf)
{
	int	cmd, i, org[3], dir[3], count, color;
	char	text[96];

	e_p = buf->data;
	e_end = buf->data + buf->cursize;
	while (e_p < e_end)
	{
		cmd = E_Byte ();
		switch (cmd)
		{
		case svc_nop: break;
		case svc_updatestat: E_Byte (); E_Short (); E_Short (); break;
		case svc_setview: E_Short (); break;
		case svc_print: sat_message (E_String (), 0); break;
		case svc_centerprint: sat_message (E_String (), 1); break;
		case svc_stufftext: E_String (); break;
		case svc_setangle: E_Byte (); E_Byte (); E_Byte (); break;
		case svc_lightstyle: E_Byte (); E_String (); break;
		case svc_updatename: E_Byte (); E_String (); break;
		case svc_updatefrags: E_Byte (); E_Short (); break;
		case svc_updatecolors: E_Byte (); E_Byte (); break;
		case svc_stopsound: E_Short (); break;
		case svc_particle:
			E_Pos (org);
			for (i = 0; i < 3; i++) dir[i] = E_Char ();
			count = E_Byte ();
			color = E_Byte ();
			R_Sat_Burst (org, dir, color, count == 255 ? 24 : count > 16 ? 16 : count, count == 255 ? 1 : 0);
			break;
		case svc_temp_entity: E_TempEntity (); break;
		case svc_setpause: E_Byte (); break;
		case svc_killedmonster:
		case svc_foundsecret: break;
		case svc_cdtrack: i = E_Byte (); sat_cdtrack (i, E_Byte ()); break;
		case svc_intermission:
			q_intermission = 1;
			q_leveltime = (int)sv.time;
			sprintf (text, "LEVEL COMPLETE\n\nTIME  %d:%02d\n\nSECRETS  %d OF %d\n\nMONSTERS  %d OF %d", q_leveltime / 60, q_leveltime % 60,
				(int)pr_global_struct->found_secrets, (int)pr_global_struct->total_secrets,
				(int)pr_global_struct->killed_monsters, (int)pr_global_struct->total_monsters);
			sat_message (text, 2);
			break;
		case svc_finale:
			q_intermission = 2;
			sat_message (E_String (), 2);
			break;
		default:
			return;			/* not one of ours: the rest cannot be read */
		}
	}
}

/* After each half of a game step. */
void Sat_ReadEvents (void)
{
	E_Read (&sv.datagram);
	SZ_Clear (&sv.datagram);
	E_Read (&sv.reliable_datagram);
	SZ_Clear (&sv.reliable_datagram);
	E_Read (&svs.clients[0].message);
	SZ_Clear (&svs.clients[0].message);
}

/* The numbers of the status bar. Returns 0 when there is nothing to show. */
typedef struct { int health, armor, armortype, ammo, ammotype, face, hurt, keys, tint; } hud_t;

int QSat_Hud (hud_t *h)
{
	edict_t		*e = svs.clients[0].edict;
	int		items;
	static int	lasthealth, pain, flash, lastitems, lastammo;

	if (!sv.active || !e || !svs.clients[0].spawned || q_intermission)
		return 0;
	items = (int)e->v.items;
	h->health = (int)e->v.health;
	if (h->health < 0) h->health = 0;
	h->armor = (int)e->v.armorvalue;
	h->armortype = items & IT_ARMOR3 ? 3 : items & IT_ARMOR2 ? 2 : items & IT_ARMOR1 ? 1 : 0;
	h->ammo = (int)e->v.currentammo;
	h->ammotype = items & IT_SHELLS ? 1 : items & IT_NAILS ? 2 : items & IT_ROCKETS ? 3 : items & IT_CELLS ? 4 : 0;
	h->keys = (items & IT_KEY1 ? 1 : 0) | (items & IT_KEY2 ? 2 : 0);

	if (h->health < lasthealth)
	{
		pain = 6;
		flash = 8 + (lasthealth - h->health);
		if (flash > 40) flash = 40;
	}
	else if (items & ~lastitems)
		flash = -10;				/* picked something up */
	lasthealth = h->health;
	lastitems = items;
	h->tint = flash;
	if (flash > 0) flash -= 2, flash = flash < 0 ? 0 : flash;
	if (flash < 0) flash += 2;
	h->hurt = pain > 0;
	if (pain > 0) pain--;
	h->face = h->health >= 100 ? 0 : h->health >= 80 ? 1 : h->health >= 60 ? 2 : h->health >= 40 ? 3 : h->health >= 20 ? 4 : 4;
	h->face = 4 - h->face;			/* 0 worst .. 4 best, as the images are stored */
	if (items & IT_INVISIBILITY) h->face = 7;
	if (items & IT_INVULNERABILITY) h->face = 6;
	if (items & IT_QUAD) h->face = 5;
	return 1;
}

/* Pause menu: on to the next map of the episode. */
void QSat_NextMap (void)
{
	static char	*maps[] = {"start", "e1m1", "e1m2", "e1m3", "e1m4", "e1m8", "e1m5", "e1m6", "e1m7", "start"};
	int		i;

	for (i = 0; i < 9; i++)
		if (!strcmp (sv.name, maps[i]))
			break;
	Cbuf_AddText (va ("changelevel %s\n", i < 9 ? maps[i + 1] : "start"));
}
