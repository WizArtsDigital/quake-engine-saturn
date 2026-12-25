/*
Quake Engine - Sega Saturn port
sat_libc.c: the few C library pieces that have to be ours on the Saturn.

  - sprintf / vsprintf: the toolchain's small printf cannot print
    decimal numbers (%f), and Quake stores settings as text that way.
  - atof: kept off the big library version, which wants its own heap.
  - the low-level hooks (file, heap) of the C library: the stock ones
    call a debugger that does not exist on a Saturn. Ours do nothing.

New file, written for this port. GPL v2 or later.
*/
#include <stdarg.h>

extern float Q_atof (char *str);

double atof (const char *s)
{
	return Q_atof ((char *)s);
}

/* ------------------------------------------------------------------ */

static char *sat_out;

static void sat_putc (int c)
{
	*sat_out++ = (char)c;
}

static void sat_pad (int n, int c)
{
	while (n-- > 0)
		sat_putc (c);
}

/* unsigned to text, returns length; buf is filled backwards from end */
static int sat_utoa (unsigned int v, unsigned int base, int upper, char *end)
{
	char	*p = end;
	char	*digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";

	do
	{
		*--p = digits[v % base];
		v /= base;
	} while (v);
	return (int)(end - p);
}

static void sat_emit (char *text, int len, int width, int left, int zero, int neg)
{
	int	total = len + (neg ? 1 : 0);

	if (!left && !zero)
		sat_pad (width - total, ' ');
	if (neg)
		sat_putc ('-');
	if (!left && zero)
		sat_pad (width - total, '0');
	while (len-- > 0)
		sat_putc (*text++);
	if (left)
		sat_pad (width - total, ' ');
}

static void sat_float (double v, int width, int prec, int left, int zero)
{
	char		buf[64];
	char		*end = buf + sizeof(buf);
	char		*p = end;
	int		neg = 0, i, len;
	unsigned int	ip, fp, scale;
	double		frac;

	if (v != v)
	{
		sat_emit ("nan", 3, width, left, 0, 0);
		return;
	}
	if (v < 0)
	{
		neg = 1;
		v = -v;
	}
	if (v >= 4294967040.0)
	{
		sat_emit ("big", 3, width, left, 0, neg);
		return;
	}
	if (prec < 0)
		prec = 6;
	if (prec > 9)
		prec = 9;
	scale = 1;
	for (i = 0; i < prec; i++)
		scale *= 10;
	ip = (unsigned int)v;
	frac = (v - (double)ip) * (double)scale + 0.5;
	fp = (unsigned int)frac;
	if (fp >= scale)
	{
		fp -= scale;
		ip++;
	}
	if (prec > 0)
	{
		for (i = 0; i < prec; i++)
		{
			*--p = (char)('0' + fp % 10);
			fp /= 10;
		}
		*--p = '.';
	}
	len = sat_utoa (ip, 10, 0, p);
	p -= len;
	sat_emit (p, (int)(end - p), width, left, zero, neg);
}

int vsprintf (char *dest, const char *fmt, va_list ap)
{
	char	num[16];

	sat_out = dest;
	for (; *fmt; fmt++)
	{
		int	left = 0, zero = 0, width = 0, prec = -1, len, neg;

		if (*fmt != '%')
		{
			sat_putc (*fmt);
			continue;
		}
		fmt++;
		for (;; fmt++)
		{
			if (*fmt == '-') left = 1;
			else if (*fmt == '0') zero = 1;
			else if (*fmt == '+' || *fmt == ' ' || *fmt == '#') ;
			else break;
		}
		if (*fmt == '*')
		{
			width = va_arg (ap, int);
			fmt++;
		}
		else
			while (*fmt >= '0' && *fmt <= '9')
				width = width * 10 + (*fmt++ - '0');
		if (*fmt == '.')
		{
			fmt++;
			prec = 0;
			if (*fmt == '*')
			{
				prec = va_arg (ap, int);
				fmt++;
			}
			else
				while (*fmt >= '0' && *fmt <= '9')
					prec = prec * 10 + (*fmt++ - '0');
		}
		while (*fmt == 'l' || *fmt == 'h')
			fmt++;

		switch (*fmt)
		{
		case 'd':
		case 'i':
			{
				int		v = va_arg (ap, int);
				unsigned int	u;

				neg = v < 0;
				u = neg ? (unsigned int)0 - (unsigned int)v : (unsigned int)v;
				len = sat_utoa (u, 10, 0, num + sizeof(num));
				sat_emit (num + sizeof(num) - len, len, width, left, zero, neg);
			}
			break;
		case 'u':
			len = sat_utoa (va_arg (ap, unsigned int), 10, 0, num + sizeof(num));
			sat_emit (num + sizeof(num) - len, len, width, left, zero, 0);
			break;
		case 'x':
		case 'X':
		case 'p':
			len = sat_utoa (va_arg (ap, unsigned int), 16, *fmt == 'X', num + sizeof(num));
			sat_emit (num + sizeof(num) - len, len, width, left, zero, 0);
			break;
		case 'c':
			num[0] = (char)va_arg (ap, int);
			sat_emit (num, 1, width, left, 0, 0);
			break;
		case 's':
			{
				char	*s = va_arg (ap, char *);

				if (!s)
					s = "(null)";
				for (len = 0; s[len] && (prec < 0 || len < prec); len++)
					;
				sat_emit (s, len, width, left, 0, 0);
			}
			break;
		case 'f':
		case 'g':
		case 'e':
		case 'F':
		case 'G':
		case 'E':
			sat_float (va_arg (ap, double), width, prec, left, zero);
			break;
		case '%':
			sat_putc ('%');
			break;
		case 0:
			fmt--;
			break;
		default:
			sat_putc ('%');
			sat_putc (*fmt);
			break;
		}
	}
	*sat_out = 0;
	return (int)(sat_out - dest);
}

int sprintf (char *dest, const char *fmt, ...)
{
	va_list	ap;
	int	n;

	va_start (ap, fmt);
	n = vsprintf (dest, fmt, ap);
	va_end (ap);
	return n;
}

/* ------------------------------------------------------------------
   Low-level hooks of the C library. Nothing on a Saturn answers them.
   ------------------------------------------------------------------ */
int	errno;

void *_sbrk (int incr)			{ return (void *)-1; }
int _write (int fd, char *p, int n)	{ return n; }
int _read (int fd, char *p, int n)	{ return 0; }
int _close (int fd)			{ return -1; }
int _lseek (int fd, int off, int how)	{ return -1; }
int _fstat (int fd, void *st)		{ return -1; }
int _stat (const char *p, void *st)	{ return -1; }
int _open (const char *p, int f, ...)	{ return -1; }
int _isatty (int fd)			{ return 0; }
int isatty (int fd)			{ return 0; }
int _unlink (const char *p)		{ return -1; }
int _link (const char *a, const char *b)	{ return -1; }
int _getpid (void)			{ return 1; }
int _kill (int pid, int sig)		{ return -1; }
int _times (void *t)			{ return -1; }
int _gettimeofday (void *tv, void *tz)	{ return -1; }
void _exit (int code)			{ for (;;) ; }
