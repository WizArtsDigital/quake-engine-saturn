/*
Quake Engine - Sega Saturn port
sat_stubs.c: stand-ins for the parts of Quake this build leaves out
(the PC software renderer, sound, input, menus and the network client).
The game side of the engine still names a few of their variables.

New file, written for this port. GPL v2 or later.
*/
#include "quakedef.h"

client_static_t	cls;
client_state_t	cl;
keydest_t	key_dest;
cvar_t		cl_name = {"_cl_name", "player", true};
cvar_t		cl_color = {"_cl_color", "0", true};

int		r_pixbytes = 1;
texture_t	*r_notexture_mip;
unsigned short	d_8to16table[256];
vec3_t		vup, vright, vpn, r_origin;
qboolean	scr_disabled_for_loading;
float		scr_centertime_off;

void R_InitTextures (void)
{
	r_notexture_mip = Hunk_AllocName (sizeof(texture_t), "notexture");
}

float V_CalcRoll (vec3_t angles, vec3_t velocity)
{
	return 0;
}
