/*
Quake Engine - Sega Saturn port
Fixed-point math.

This file is part of a port of the Quake engine, released by id Software
under the GNU General Public License. This file is licensed under the
GNU General Public License, version 2 or (at your option) any later version.

Why this exists
  The Saturn's SH-2 processors have no floating-point hardware. Every float
  operation becomes a call to a slow software routine. Fixed point stores a
  number as a plain integer with the bottom 16 bits holding the fraction, so
  add, subtract and compare are single instructions and multiply is one
  32x32 hardware multiply.

Format
  16.16: 16 bits of whole number, 16 bits of fraction.
  Range      -32768 to +32767 world units
  Precision  1/65536 of a unit
  Quake levels sit inside +/-4096 units, so the range has room to spare.
*/

#ifndef FIXED_H
#define FIXED_H

typedef int			fixed_t;		// 16.16
typedef long long	fixed64_t;		// 48.16, for sums that can pass 32767

#define	FIXED_SHIFT		16
#define	FIXED_ONE		(1 << FIXED_SHIFT)
#define	FIXED_MAX		0x7fffffff
#define	FIXED_MIN		(-0x7fffffff - 1)

#define	IntToFixed(i)		((fixed_t)(i) << FIXED_SHIFT)
#define	FixedToInt(f)		((f) >> FIXED_SHIFT)

// a * b. One 32x32 -> 64 multiply and a shift.
#define	FixedMul(a,b)		((fixed_t)(((fixed64_t)(a) * (b)) >> FIXED_SHIFT))

// a * b kept at full width, for adding several products together
#define	FixedMul64(a,b)		(((fixed64_t)(a) * (b)) >> FIXED_SHIFT)

// Fractions: values between -1 and 1, such as the parts of a surface normal
// or how far along a line something was hit. These get 30 bits of fraction
// (2.30 format), which costs nothing extra on the SH-2 and keeps long traces
// accurate to a few millionths of a unit.
typedef int			frac_t;			// 2.30
#define	FRAC_SHIFT		30
#define	FRAC_ONE		(1 << FRAC_SHIFT)

// fraction * 16.16 value, result in 16.16 at full width
#define	FracMul64(f,v)		(((fixed64_t)(f) * (v)) >> FRAC_SHIFT)

// ---------------------------------------------------------------------------
// Moving between float and fixed point
//
// Entity fields are still stored as floats, because the script interpreter
// works in floats. The routines below move a value across that border by
// reading and writing the bits of the float directly. No float math is done,
// so on the SH-2 they compile to a handful of integer instructions instead of
// calls into the software float library.
//
// A float is laid out as: 1 sign bit, 8 exponent bits, 23 fraction bits.
// ---------------------------------------------------------------------------

typedef union
{
	float			f;
	int				i;
	unsigned int	u;
} floatbits_t;

// the raw bits of a float
static int FloatBits (float f)
{
	floatbits_t	b;

	b.f = f;
	return b.i;
}

// true when the float is 0 (either +0 or -0)
#define	FloatIsZero(f)		((FloatBits (f) & 0x7fffffff) == 0)

// true when the float is exactly 1.0
#define	FloatIsOne(f)		(FloatBits (f) == 0x3f800000)

// true when the float is greater than 0
#define	FloatIsPositive(f)	(FloatBits (f) > 0)

// the same float with its sign flipped
static float FloatNegate (float f)
{
	floatbits_t	b;

	b.f = f;
	b.u ^= 0x80000000u;
	return b.f;
}

// Shared worker: float to a signed integer scaled by 2^shift, rounded toward
// zero. Values too large for the result are clamped to limit / -limit.
static int FloatToScaled (float f, int shift, int limit_exp, int limit)
{
	floatbits_t		b;
	int				exp, move;
	unsigned int	mant;
	int				result;

	b.f = f;
	exp = (b.i >> 23) & 0xff;
	if (exp == 0)
		return 0;						// zero, or too small to matter
	exp -= 127;							// the float is mant * 2^(exp - 23)
	if (exp >= limit_exp)
		return (b.i < 0) ? -limit : limit;

	mant = (b.u & 0x7fffff) | 0x800000;
	move = exp - 23 + shift;
	if (move >= 0)
		result = (int)(mant << move);
	else if (move > -32)
		result = (int)(mant >> -move);
	else
		result = 0;

	return (b.i < 0) ? -result : result;
}

// Shared worker: a signed integer scaled by 2^shift to float, rounded to the
// nearest float (ties to even), the same as a cast does.
static float ScaledToFloat (int v, int shift)
{
	floatbits_t		b;
	unsigned int	mag, sign, rest, half;
	int				top, drop;

	if (v == 0)
		return 0.0f;

	sign = 0;
	mag = (unsigned int)v;
	if (v < 0)
	{
		sign = 0x80000000u;
		mag = 0u - mag;
	}

	top = 31 - __builtin_clz (mag);		// position of the highest set bit
	if (top > 23)
	{
		drop = top - 23;
		rest = mag & ((1u << drop) - 1);
		half = 1u << (drop - 1);
		mag >>= drop;
		if (rest > half || (rest == half && (mag & 1)))
		{
			mag++;
			if (mag == 0x1000000)		// rounding carried into a new bit
			{
				mag >>= 1;
				top++;
			}
		}
	}
	else
		mag <<= (23 - top);

	b.u = sign | ((unsigned int)(top - shift + 127) << 23) | (mag & 0x7fffff);
	return b.f;
}

// float -> 16.16. Clamped at +/-32768 units.
#define	FloatToFixed(f)		FloatToScaled ((f), FIXED_SHIFT, 15, FIXED_MAX)

// 16.16 -> float
#define	FixedToFloat(x)		ScaledToFloat ((x), FIXED_SHIFT)

// float -> 2.30 fraction. Clamped at +/-1.
#define	FloatToFrac(f)		FloatToScaled ((f), FRAC_SHIFT, 0, FRAC_ONE)

// 2.30 fraction -> float
#define	FracToFloat(x)		ScaledToFloat ((x), FRAC_SHIFT)

// float -> whole number, rounded toward zero, the same as a cast does
#define	FloatToInt(f)		FloatToScaled ((f), 0, 31, FIXED_MAX)

// whole number -> float
#define	IntToFloat(i)		ScaledToFloat ((i), 0)

#endif
