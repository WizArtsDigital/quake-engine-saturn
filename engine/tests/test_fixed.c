/*
Quake Engine - Sega Saturn port
Test for the float/fixed conversions in saturn/q/fixed.h.

Licensed under the GNU General Public License, version 2 or later.

The conversions read and write the bits of a float directly. This program
checks them against ordinary float math, which is slow on the Saturn but
known to be right. Build and run on a PC:

    gcc -O2 -I../saturn/q tests/test_fixed.c -o build/test_fixed -lm
    build/test_fixed
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "fixed.h"

static unsigned int seed = 2463534242u;

static unsigned int Next (void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static int RefToScaled (float f, int shift, double limit_value, int limit)
{
	double	v;

	if (f != f)
		return (FloatBits (f) < 0) ? -limit : limit;		// NaN clamps
	v = (double)f;
	if (v >= limit_value)
		return limit;
	if (v <= -limit_value)
		return -limit;
	return (int)(v * (double)(1u << shift));				// rounds toward zero
}

static long failures;

static void CheckToFixed (float f)
{
	int	got, want;

	got = FloatToFixed (f);
	want = RefToScaled (f, FIXED_SHIFT, 32768.0, FIXED_MAX);
	if (got != want && failures++ < 10)
		printf ("FloatToFixed(%.9g): got %d, want %d\n", f, got, want);

	got = FloatToFrac (f);
	want = RefToScaled (f, FRAC_SHIFT, 1.0, FRAC_ONE);
	if (got != want && failures++ < 10)
		printf ("FloatToFrac(%.9g): got %d, want %d\n", f, got, want);

	got = FloatToInt (f);
	want = RefToScaled (f, 0, 2147483648.0, FIXED_MAX);
	if (got != want && failures++ < 10)
		printf ("FloatToInt(%.9g): got %d, want %d\n", f, got, want);

	if ((f == 0.0f) != (FloatIsZero (f) != 0) && failures++ < 10)
		printf ("FloatIsZero(%.9g) wrong\n", f);
	if ((f == 1.0f) != (FloatIsOne (f) != 0) && failures++ < 10)
		printf ("FloatIsOne(%.9g) wrong\n", f);
	if (f == f && (f > 0.0f) != (FloatIsPositive (f) != 0) && failures++ < 10)
		printf ("FloatIsPositive(%.9g) wrong\n", f);
}

static void CheckToFloat (int x)
{
	float	got, want;

	got = FixedToFloat (x);
	want = (float)((double)x / 65536.0);
	if (memcmp (&got, &want, 4) && failures++ < 10)
		printf ("FixedToFloat(%d): got %.9g, want %.9g\n", x, got, want);

	got = FracToFloat (x);
	want = (float)((double)x / 1073741824.0);
	if (memcmp (&got, &want, 4) && failures++ < 10)
		printf ("FracToFloat(%d): got %.9g, want %.9g\n", x, got, want);

	got = IntToFloat (x);
	want = (float)x;
	if (memcmp (&got, &want, 4) && failures++ < 10)
		printf ("IntToFloat(%d): got %.9g, want %.9g\n", x, got, want);
}

int main (void)
{
	static const float edge[] = {
		0.0f, -0.0f, 1.0f, -1.0f, 0.5f, -0.5f, 0.1f, 0.7f, 0.03125f,
		32767.0f, 32767.5f, 32768.0f, -32767.5f, -32768.0f, 40000.0f, -40000.0f,
		1e-10f, -1e-10f, 1e-30f, 1e30f, -1e30f, 0.99999994f, 1.0000001f,
		2147483520.0f, 2147483648.0f, -2147483648.0f, 16777216.0f, 16777217.0f
	};
	static const int edgei[] = {
		0, 1, -1, 65536, -65536, 0x7fffffff, -0x7fffffff, 0x1000000, 0x1000001,
		0x1ffffff, 0x2000001, 0x7fffff80, 0x7fffffc0, 12345678, -87654321
	};
	long		i, count;
	floatbits_t	b;

	count = 0;
	for (i = 0; i < (long)(sizeof (edge) / sizeof (edge[0])); i++, count++)
		CheckToFixed (edge[i]);
	for (i = 0; i < (long)(sizeof (edgei) / sizeof (edgei[0])); i++, count++)
		CheckToFloat (edgei[i]);

	// every bit pattern is a float, so random bits cover the whole range,
	// including infinities, not-a-numbers and the tiniest values
	for (i = 0; i < 20000000; i++, count++)
	{
		b.u = Next ();
		CheckToFixed (b.f);
	}
	// values in the range the game actually uses
	for (i = 0; i < 20000000; i++, count++)
		CheckToFixed ((float)((int)(Next () >> 4) - (1 << 27)) / 32768.0f);
	for (i = 0; i < 20000000; i++, count++)
		CheckToFixed ((float)((int)(Next () >> 8) - (1 << 23)) / 8388608.0f);

	for (i = 0; i < 40000000; i++, count++)
		CheckToFloat ((int)Next ());

	printf ("%ld checks, %ld failures\n", count, failures);
	return failures ? 1 : 0;
}
