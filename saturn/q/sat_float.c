/*
Quake Engine - Sega Saturn port
sat_float.c: faster software floats.

The SH-2 has no floating-point hardware. For every float operation the
compiler calls a routine of its support library, which is written to be
general and small. These take their place (the linker prefers ours), and give
the same results bit for bit for every ordinary number. Left out: numbers
smaller than 1e-38 count as zero, and "not a number" is not looked after.

New file, written for this port. GPL v2 or later.
*/
#ifdef __sh__
#define	NAME(x)	__##x
#else
#define	NAME(x)	sat_##x			/* on a PC: only to test them */
#endif

typedef union { float f; int i; unsigned int u; } fb_t;
typedef unsigned int u32;
#define	SIGN	0x80000000u
#define	INF	0x7f800000u

static inline float Bits (u32 u) { fb_t b; b.u = u; return b.f; }

static inline __attribute__((always_inline)) float Add (u32 a, u32 b)
{
	u32	sign, t, lost;
	int	e, d, ma, mb;

	if ((a & ~SIGN) < (b & ~SIGN)) { t = a; a = b; b = t; }
	if ((b & ~SIGN) < 0x00800000)
		return (a & ~SIGN) < 0x00800000 ? Bits (a & b & SIGN) : Bits (a);
	sign = a & SIGN;
	e = (a & ~SIGN) >> 23;
	d = e - (int)((b & ~SIGN) >> 23);
	if (d > 25 || e == 255)
		return Bits (a);
	ma = ((a & 0x7fffff) | 0x800000) << 3;
	mb = ((b & 0x7fffff) | 0x800000) << 3;
	if (d)
	{
		lost = mb;
		mb = (u32)mb >> d;
		if (((u32)mb << d) != lost)
			mb |= 1;
	}
	if ((int)(a ^ b) >= 0)
	{
		ma += mb;
		if (ma >= 1 << 27)
		{
			ma = (ma >> 1) | (ma & 1);
			e++;
		}
	}
	else
	{
		ma -= mb;
		if (!ma)
			return Bits (0);
		while (ma < 1 << 18) { ma <<= 8; e -= 8; }
		while (ma < 1 << 24) { ma <<= 2; e -= 2; }
		while (ma < 1 << 26) { ma <<= 1; e--; }
		if (e <= 0)
			return Bits (sign);
	}
	t = ma & 7;
	ma >>= 3;
	if (t > 4 || (t == 4 && (ma & 1)))
		ma++;
	t = ((u32)(e - 1) << 23) + ma;		/* a carry out of the fraction raises the exponent, as it should */
	if (t >= INF)
		t = INF;
	return Bits (sign | t);
}

float NAME(addsf3) (float fa, float fb) { fb_t a, b; a.f = fa; b.f = fb; return Add (a.u, b.u); }
float NAME(subsf3) (float fa, float fb) { fb_t a, b; a.f = fa; b.f = fb; return Add (a.u, b.u ^ SIGN); }

float NAME(mulsf3) (float fa, float fb)
{
	fb_t			a, b;
	u32			sign, hi, lo, t;
	int			e;
	unsigned long long	p;

	a.f = fa; b.f = fb;
	sign = (a.u ^ b.u) & SIGN;
	a.u &= ~SIGN; b.u &= ~SIGN;
	if (a.u < 0x00800000 || b.u < 0x00800000)
		return Bits (sign);
	if (a.u >= INF || b.u >= INF)
		return Bits (sign | INF);
	e = (int)(a.u >> 23) + (int)(b.u >> 23) - 127;
	p = (unsigned long long)(((a.u & 0x7fffff) | 0x800000) << 8) * ((b.u & 0x7fffff) | 0x800000);
	hi = p >> 32;				/* 2^22 .. 2^24 */
	lo = (u32)p;
	if (hi < 0x800000)
	{
		hi = (hi << 1) | (lo >> 31);
		lo <<= 1;
	}
	else
		e++;
	if (lo > SIGN || (lo == SIGN && (hi & 1)))
		hi++;
	if (e <= 0)
		return Bits (sign);
	t = ((u32)(e - 1) << 23) + hi;
	if (t >= INF)
		t = INF;
	return Bits (sign | t);
}

/* Floats sort like whole numbers, once the negative ones are turned around. */
static inline int Order (float f)
{
	fb_t	b;

	b.f = f;
	return b.i >= 0 ? b.i : -(int)(b.u & ~SIGN);
}
#define	COMPARE(name) int NAME(name) (float a, float b) { int x = Order (a), y = Order (b); return x > y ? 1 : x < y ? -1 : 0; }
COMPARE(ltsf2)
COMPARE(lesf2)
COMPARE(gtsf2)
COMPARE(gesf2)
int NAME(eqsf2) (float a, float b) { return Order (a) != Order (b); }
int NAME(nesf2) (float a, float b) { return Order (a) != Order (b); }
