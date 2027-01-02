/* sat_cart.h -- does the RAM cartridge really hold what is written to it? */
typedef struct
{
	int				errors;		/* stops counting at SATCART_MAXERR */
	unsigned int	at, want, got;	/* the first bad one */
	int				step;		/* which test found it: 1 to 5 */
} satcart_t;

#define SATCART_MAXERR	32

void SatCart_Test (volatile unsigned int *base, int bytes, satcart_t *t);
