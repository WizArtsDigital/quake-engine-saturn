/*
Quake Engine - Sega Saturn port
sat_math.c: the six math functions the game side of Quake calls.
The Saturn toolchain has no math library, so they are written here.

New file, written for this port. GPL v2 or later.
*/
#define SAT_PI		3.14159265358979323846
#define SAT_HALFPI	1.57079632679489661923
#define SAT_TWOPI	6.28318530717958647692

double floor (double x)
{
	double	t;

	if (x >= 2147483647.0 || x <= -2147483647.0 || x != x)
		return x;
	t = (double)(int)x;
	if (t > x)
		t -= 1.0;
	return t;
}

double ceil (double x)
{
	double	t;

	if (x >= 2147483647.0 || x <= -2147483647.0 || x != x)
		return x;
	t = (double)(int)x;
	if (t < x)
		t += 1.0;
	return t;
}

double sqrt (double x)
{
	double	g, scale;
	int	i;

	if (x <= 0)
		return 0;
	/* bring x into [0.25, 4) and remember the scale */
	scale = 1.0;
	while (x >= 4.0) { x *= 0.25; scale *= 2.0; }
	while (x < 0.25) { x *= 4.0; scale *= 0.5; }
	g = (x + 1.0) * 0.5;
	for (i = 0; i < 6; i++)
		g = 0.5 * (g + x / g);
	return g * scale;
}

/* sine for |x| <= pi/2 */
static double sat_sin_core (double x)
{
	double	x2 = x * x;

	return x * (1.0 + x2 * (-1.0/6.0 + x2 * (1.0/120.0 + x2 * (-1.0/5040.0
		+ x2 * (1.0/362880.0 + x2 * (-1.0/39916800.0 + x2 * (1.0/6227020800.0)))))));
}

double sin (double x)
{
	double	k;

	if (x != x || x > 1e9 || x < -1e9)
		return 0;
	k = floor (x / SAT_TWOPI + 0.5);
	x -= k * SAT_TWOPI;			/* now in [-pi, pi] */
	if (x > SAT_HALFPI)
		x = SAT_PI - x;
	else if (x < -SAT_HALFPI)
		x = -SAT_PI - x;
	return sat_sin_core (x);
}

double cos (double x)
{
	return sin (x + SAT_HALFPI);
}

/* arctangent for 0 <= x <= 1 */
static double sat_atan_core (double x)
{
	double	x2, r, add;

	add = 0;
	if (x > 0.41421356237309504880)		/* tan(pi/8) */
	{
		x = (x - 1.0) / (x + 1.0);
		add = SAT_PI / 4.0;
	}
	x2 = x * x;
	r = x * (1.0 + x2 * (-1.0/3.0 + x2 * (1.0/5.0 + x2 * (-1.0/7.0 + x2 * (1.0/9.0
		+ x2 * (-1.0/11.0 + x2 * (1.0/13.0 + x2 * (-1.0/15.0 + x2 * (1.0/17.0)))))))));
	return r + add;
}

double atan2 (double y, double x)
{
	double	ax, ay, r;

	ax = x < 0 ? -x : x;
	ay = y < 0 ? -y : y;
	if (ax == 0 && ay == 0)
		return 0;
	if (ay <= ax)
		r = sat_atan_core (ay / ax);
	else
		r = SAT_HALFPI - sat_atan_core (ax / ay);
	if (x < 0)
		r = SAT_PI - r;
	if (y < 0)
		r = -r;
	return r;
}

double fabs (double x)
{
	return x < 0 ? -x : x;
}
