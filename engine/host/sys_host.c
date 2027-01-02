/*
Quake Engine - Sega Saturn port
Host (PC) system layer for the headless test build.

This file is part of a port of the Quake engine, released by id Software
under the GNU General Public License. This file is licensed under the
GNU General Public License, version 2 or (at your option) any later version.

Purpose: run the engine core on a PC with no video, sound or input, inside
the same memory budget the Saturn will have. If it works here, the Saturn
build only has to swap this file for a Saturn system layer.
*/

#include "quakedef.h"
#include "errno.h"
#include <sys/stat.h>
#include <sys/time.h>
#include <stdarg.h>

/* Heap the engine is allowed to use. The Saturn has 2 MB built in plus the
   4 MB RAM cart. Code, stack and the boot layer take their share first, so
   the engine heap is set lower than 6 MB. Change it on the build line with
   -DSATURN_HEAP_BYTES=... */
#ifndef SATURN_HEAP_BYTES
#define SATURN_HEAP_BYTES (4608 * 1024)
#endif

qboolean isDedicated;

static int host_max_frames = 0;

/* ---------------------------------------------------------------------- */
/* File IO                                                                */
/* ---------------------------------------------------------------------- */

#define MAX_HANDLES 10
static FILE *sys_handles[MAX_HANDLES];

static int findhandle (void)
{
	int i;

	for (i = 1; i < MAX_HANDLES; i++)
		if (!sys_handles[i])
			return i;
	Sys_Error ("out of handles");
	return -1;
}

static int filelength (FILE *f)
{
	int pos, end;

	pos = ftell (f);
	fseek (f, 0, SEEK_END);
	end = ftell (f);
	fseek (f, pos, SEEK_SET);
	return end;
}

int Sys_FileOpenRead (char *path, int *hndl)
{
	FILE *f;
	int i;

	i = findhandle ();
	f = fopen (path, "rb");
	if (!f)
	{
		*hndl = -1;
		return -1;
	}
	sys_handles[i] = f;
	*hndl = i;
	return filelength (f);
}

int Sys_FileOpenWrite (char *path)
{
	FILE *f;
	int i;

	i = findhandle ();
	f = fopen (path, "wb");
	if (!f)
		Sys_Error ("Error opening %s: %s", path, strerror (errno));
	sys_handles[i] = f;
	return i;
}

void Sys_FileClose (int handle)
{
	if (handle < 1 || handle >= MAX_HANDLES || !sys_handles[handle])
		return;
	fclose (sys_handles[handle]);
	sys_handles[handle] = NULL;
}

void Sys_FileSeek (int handle, int position)
{
	fseek (sys_handles[handle], position, SEEK_SET);
}

int Sys_FileRead (int handle, void *dest, int count)
{
	return (int) fread (dest, 1, count, sys_handles[handle]);
}

int Sys_FileWrite (int handle, void *data, int count)
{
	return (int) fwrite (data, 1, count, sys_handles[handle]);
}

int Sys_FileTime (char *path)
{
	FILE *f;

	f = fopen (path, "rb");
	if (f)
	{
		fclose (f);
		return 1;
	}
	return -1;
}

void Sys_mkdir (char *path)
{
	mkdir (path, 0777);
}

/* ---------------------------------------------------------------------- */
/* System                                                                 */
/* ---------------------------------------------------------------------- */

void Sys_MakeCodeWriteable (unsigned long startaddr, unsigned long length)
{
}

void Sys_DebugLog (char *file, char *fmt, ...)
{
}

void Sys_Error (char *error, ...)
{
	va_list argptr;

	printf ("Sys_Error: ");
	va_start (argptr, error);
	vprintf (error, argptr);
	va_end (argptr);
	printf ("\n");
	exit (1);
}

void Sys_Printf (char *fmt, ...)
{
	va_list argptr;

	va_start (argptr, fmt);
	vprintf (fmt, argptr);
	va_end (argptr);
}

void Sys_Quit (void)
{
	exit (0);
}

double Sys_FloatTime (void)
{
	/* Fixed 24 steps per second, matching the frame rate target. A fixed
	   clock keeps every test run identical, which is what we want when
	   comparing float and fixed-point results later. */
	static double t = 0.0;

	t += 1.0 / 24.0;
	return t;
}

char *Sys_ConsoleInput (void)
{
	return NULL;
}

void Sys_Sleep (void)
{
}

void Sys_SendKeyEvents (void)
{
}

void Sys_HighFPPrecision (void)
{
}

void Sys_LowFPPrecision (void)
{
}

#ifdef SATURN_TRACE_COMPARE
/* Compare mode only. Fires random lines through the loaded level, half as a
   single point and half as a person-sized box, so the float and fixed
   collision code can be compared on far more cases than the game frames
   produce. The numbers come from a fixed sequence, so every run is the same. */
static unsigned int stress_seed = 12345;

static float Sys_StressRandom (float lo, float hi)
{
	stress_seed = stress_seed * 1103515245 + 12345;
	return lo + (hi - lo) * (float)((stress_seed >> 8) & 0xffff) / 65535.0f;
}

static void Sys_TraceStress (int count)
{
	vec3_t	start, end, mins, maxs;
	int		i, j;

	for (i = 0; i < count; i++)
	{
		for (j = 0; j < 2; j++)
		{
			start[j] = Sys_StressRandom (-300, 300);
			end[j] = Sys_StressRandom (-300, 300);
		}
		start[2] = Sys_StressRandom (-40, 230);
		end[2] = Sys_StressRandom (-40, 230);

		if (i & 1)
		{
			mins[0] = -16; mins[1] = -16; mins[2] = -24;
			maxs[0] = 16; maxs[1] = 16; maxs[2] = 32;
		}
		else
		{
			mins[0] = mins[1] = mins[2] = 0;
			maxs[0] = maxs[1] = maxs[2] = 0;
		}
		SV_Move (start, mins, maxs, end, MOVE_NORMAL, sv.edicts);
	}
}
#endif

/* ---------------------------------------------------------------------- */
/* Entry point                                                            */
/* ---------------------------------------------------------------------- */

/* The heap is a fixed block inside the program, not a malloc. Two reasons:
   the Saturn has no malloc to lean on, and the script interpreter stores
   text as 32-bit offsets, which only works on a 64-bit PC when the heap
   sits close to the rest of the program. */
static char sys_heap[SATURN_HEAP_BYTES] __attribute__ ((aligned (16)));

#define MAX_HOST_ARGS 64

/* The Saturn's renderer finishes its picture before the map goes away. There is none here. */
void R_Sat_Stop (void)
{
}

int main (int argc, char **argv)
{
	static quakeparms_t parms;
	static char *args[MAX_HOST_ARGS];
	int i, frames, nargs, has_dedicated;

	/* This build has no screen, so it always runs as a dedicated server:
	   game logic, physics and scripts only. */
	nargs = 0;
	has_dedicated = 0;
	for (i = 0; i < argc && nargs < MAX_HOST_ARGS - 1; i++)
	{
		if (!strcmp (argv[i], "-dedicated"))
			has_dedicated = 1;
		args[nargs++] = argv[i];
	}
	if (!has_dedicated)
		args[nargs++] = "-dedicated";
	argc = nargs;
	argv = args;
	isDedicated = true;

	parms.memsize = SATURN_HEAP_BYTES;
	parms.membase = sys_heap;
	parms.basedir = ".";

	COM_InitArgv (argc, argv);

	parms.argc = com_argc;
	parms.argv = com_argv;

	i = COM_CheckParm ("-frames");
	if (i && i < com_argc - 1)
		host_max_frames = atoi (com_argv[i + 1]);

	printf ("Saturn port host build: heap %d bytes (%.2f MB), pointer size %d bytes\n",
		parms.memsize, parms.memsize / (1024.0 * 1024.0), (int) sizeof (void *));

	Host_Init (&parms);

	printf ("Host_Init complete\n");

	frames = 0;
	while (!host_max_frames || frames < host_max_frames)
	{
		Host_Frame (1.0 / 24.0);
		frames++;
	}

	/* -dump: print where every object ended up, to three decimals. Two
	   builds can then be compared number by number. */
	if (COM_CheckParm ("-dump") && sv.active)
	{
		edict_t	*ent;
		int		e;

		for (e = 1; e < sv.num_edicts; e++)
		{
			ent = EDICT_NUM (e);
			if (ent->free || !ent->v.classname)
				continue;
			printf ("final %d %s %.3f %.3f %.3f vel %.3f %.3f %.3f flags %d\n", e,
				pr_strings + ent->v.classname,
				ent->v.origin[0], ent->v.origin[1], ent->v.origin[2],
				ent->v.velocity[0], ent->v.velocity[1], ent->v.velocity[2],
				(int)ent->v.flags);
		}
	}

#ifdef SATURN_TRACE_COMPARE
	{
		extern void SV_TraceCompareReport (void);

		printf ("after the game frames:\n");
		SV_TraceCompareReport ();
		if (sv.active)
		{
			Sys_TraceStress (20000);
			printf ("after 20000 extra random traces through the level:\n");
			SV_TraceCompareReport ();
		}
	}
#endif

	if (COM_CheckParm ("-hunk")) Hunk_Print (false);
	printf ("Ran %d frames, exiting cleanly\n", frames);
	return 0;
}
