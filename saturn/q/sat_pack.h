/* sat_pack.h -- one file on the disc for everything a map loads (sat_pack.c) */
void	sat_pack_map (const char *map);
int	sat_cd_open (char *name);			/* size in bytes, or -1 */
int	sat_cd_read (char *name, int offset, void *dest, int count);
extern int	sat_pack_hits, sat_pack_misses;

/* the disc itself (main.c) */
int	disc_size (char *name);
int	disc_read (char *name, int offset, void *dest, int count);
