/*
Quake Engine - Sega Saturn port
sat_sys.c: the Saturn system layer, Quake side.

This file replaces the PC system layer (sys_*.c) and the PC console
(console.c). It is compiled with the same flags as id's code. Everything
that touches the Saturn hardware lives in main.c and is reached through
the small sat_* functions declared below, so id's headers and the Jo
Engine headers never meet in one file.

New file, written for this port. GPL v2 or later, like the code it links to.
*/
#include "quakedef.h"
#include <stdarg.h>

/* ---- supplied by main.c (hardware side) ---- */
extern void	sat_print (char *text);			/* text to the screen console */
extern int	sat_cd_open (char *name);		/* size in bytes, or -1 */
extern int	sat_cd_read (char *name, int offset, void *dest, int count);
extern void	sat_halt (void);			/* never returns */

qboolean	isDedicated = true;

/* ===================================================================
   Files. Everything is read from one file on the disc (PAK0.PAK), so
   each Quake handle is just a name and a position.
   =================================================================== */
#define	SAT_MAX_HANDLES	8

typedef struct
{
	qboolean	used;
	char		name[16];
	int		size;
	int		pos;
} sat_handle_t;

static sat_handle_t	sat_handles[SAT_MAX_HANDLES];

/* "./game/maps/e1m1.bsp" -> "E1M1.BSP" */
static qboolean Sat_DiscName (char *path, char *out)
{
	char	*base, *p;
	int	n;

	base = path;
	for (p = path; *p; p++)
		if (*p == '/' || *p == '\\')
			base = p + 1;
	n = strlen (base);
	if (n < 1 || n > 12)
		return false;
	for (p = base; *p; p++)
	{
		char c = *p;
		if (c >= 'a' && c <= 'z')
			c -= 'a' - 'A';
		*out++ = c;
	}
	*out = 0;
	return true;
}

int Sys_FileOpenRead (char *path, int *hndl)
{
	char	name[16];
	int	i, size;

	*hndl = -1;
	if (!Sat_DiscName (path, name))
		return -1;
	size = sat_cd_open (name);
	if (size < 0)
		return -1;
	for (i = 1; i < SAT_MAX_HANDLES; i++)
		if (!sat_handles[i].used)
			break;
	if (i == SAT_MAX_HANDLES)
		Sys_Error ("Sys_FileOpenRead: out of handles");
	sat_handles[i].used = true;
	strcpy (sat_handles[i].name, name);
	sat_handles[i].size = size;
	sat_handles[i].pos = 0;
	*hndl = i;
	return size;
}

int Sys_FileOpenWrite (char *path)
{
	return -1;	/* the disc is read only */
}

void Sys_FileClose (int handle)
{
	if (handle > 0 && handle < SAT_MAX_HANDLES)
		sat_handles[handle].used = false;
}

void Sys_FileSeek (int handle, int position)
{
	if (handle > 0 && handle < SAT_MAX_HANDLES)
		sat_handles[handle].pos = position;
}

int Sys_FileRead (int handle, void *dest, int count)
{
	sat_handle_t	*h;
	int		got;

	if (handle < 1 || handle >= SAT_MAX_HANDLES || !sat_handles[handle].used)
		return 0;
	h = &sat_handles[handle];
	if (count > h->size - h->pos)
		count = h->size - h->pos;
	if (count <= 0)
		return 0;
	got = sat_cd_read (h->name, h->pos, dest, count);
	if (got != count)
		Sys_Error ("Disc read failed: %s at %i (%i of %i bytes)", h->name, h->pos, got, count);
	h->pos += got;
	return got;
}

int Sys_FileWrite (int handle, void *data, int count)
{
	return 0;
}

int Sys_FileTime (char *path)
{
	char	name[16];

	if (!Sat_DiscName (path, name))
		return -1;
	return sat_cd_open (name) < 0 ? -1 : 1;
}

void Sys_mkdir (char *path)
{
}

/* ===================================================================
   Text out. One shared buffer: the Saturn stack is only 16 KB and id's
   console code keeps 4 KB of text on the stack per call.
   =================================================================== */
static char	sat_text[2048];

void Sys_Printf (char *fmt, ...)
{
	va_list	argptr;

	va_start (argptr, fmt);
	vsprintf (sat_text, fmt, argptr);
	va_end (argptr);
	sat_print (sat_text);
}

void Sys_Error (char *error, ...)
{
	va_list	argptr;

	sat_print ("\nERROR: ");
	va_start (argptr, error);
	vsprintf (sat_text, error, argptr);
	va_end (argptr);
	sat_print (sat_text);
	sat_print ("\n");
	sat_halt ();
}

void Sys_Quit (void)
{
	sat_print ("\nQuake quit.\n");
	sat_halt ();
}

void Sys_DebugLog (char *file, char *fmt, ...)
{
}

/* The clock: advanced by a fixed step each game frame (15 per second). */
static double	sat_clock;

double Sys_FloatTime (void)
{
	sat_clock += 0.0001;
	return sat_clock;
}

char *Sys_ConsoleInput (void)
{
	return NULL;
}

void Sys_Sleep (void) {}
void Sys_SendKeyEvents (void) {}
void Sys_LowFPPrecision (void) {}
void Sys_HighFPPrecision (void) {}
void Sys_SetFPCW (void) {}
void Sys_MakeCodeWriteable (unsigned long startaddr, unsigned long length) {}

/* ===================================================================
   Console (replaces console.c, which draws with the old PC screen code)
   =================================================================== */
qboolean	con_initialized;

void Con_Init (void)
{
	con_initialized = true;
}

void Con_Printf (char *fmt, ...)
{
	va_list	argptr;

	va_start (argptr, fmt);
	vsprintf (sat_text, fmt, argptr);
	va_end (argptr);
	sat_print (sat_text);
}

void Con_DPrintf (char *fmt, ...)
{
	va_list	argptr;

	if (!developer.value)
		return;
	va_start (argptr, fmt);
	vsprintf (sat_text, fmt, argptr);
	va_end (argptr);
	sat_print (sat_text);
}

void Con_SafePrintf (char *fmt, ...)
{
	va_list	argptr;

	va_start (argptr, fmt);
	vsprintf (sat_text, fmt, argptr);
	va_end (argptr);
	sat_print (sat_text);
}

/* ===================================================================
   Entry points called from main.c
   =================================================================== */
extern int	hunk_size, hunk_low_used, hunk_high_used;

static quakeparms_t	sat_parms;
static char		*sat_argv[] = { "quake", "-dedicated", "1", "+map", "start" };

void QSat_Init (void *heap, int heapbytes)
{
	sat_parms.basedir = ".";
	sat_parms.cachedir = NULL;
	sat_parms.membase = heap;
	sat_parms.memsize = heapbytes;

	COM_InitArgv (sizeof(sat_argv) / sizeof(sat_argv[0]), sat_argv);
	sat_parms.argc = com_argc;
	sat_parms.argv = com_argv;

	Host_Init (&sat_parms);
	R_Sat_Init ();		/* palette and light table, before the first map loads */
}

extern void Host_FrameRest (void);

/* The other half of the last step: called for the pictures in between. */
void QSat_FrameRest (void)
{
	Host_FrameRest ();
}

void QSat_Frame (void)
{
	/* called 15 times a second (every other picture at 30 per second) */
	sat_clock += 1.0 / 15.0;
	Host_FrameRest ();		/* only if a half was left over */
	Host_Frame (1.0 / 15.0);
}

/* Numbers for the status lines at the bottom of the screen. */
void QSat_Stats (int *active, int *edicts, int *monsters, int *heapused, int *gametime10)
{
	int	i, n;
	edict_t	*e;

	*active = sv.active;
	*edicts = 0;
	*monsters = 0;
	*gametime10 = 0;
	*heapused = hunk_low_used + hunk_high_used;
	if (!sv.active)
		return;
	*gametime10 = (int)(sv.time * 10);
	n = 0;
	for (i = 0; i < sv.num_edicts; i++)
	{
		e = EDICT_NUM (i);
		if (e->free)
			continue;
		n++;
		if (!strncmp (pr_strings + e->v.classname, "monster_", 8))
			(*monsters)++;
	}
	*edicts = n;
}

/* Where one monster is standing, so movement shows on screen. */
int QSat_MonsterPos (int which, int *x, int *y, int *z, char *name, int namelen)
{
	int	i, n;
	edict_t	*e;

	if (!sv.active)
		return 0;
	n = 0;
	for (i = 0; i < sv.num_edicts; i++)
	{
		e = EDICT_NUM (i);
		if (e->free || strncmp (pr_strings + e->v.classname, "monster_", 8))
			continue;
		if (n++ != which)
			continue;
		*x = (int)e->v.origin[0];
		*y = (int)e->v.origin[1];
		*z = (int)e->v.origin[2];
		strncpy (name, pr_strings + e->v.classname, namelen - 1);
		name[namelen - 1] = 0;
		return 1;
	}
	return 0;
}
