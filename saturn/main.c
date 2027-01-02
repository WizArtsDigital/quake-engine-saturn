/*
Quake Engine - Sega Saturn port
main.c: the Saturn side. Starts the machine with Jo Engine, finds the
4 MB RAM cartridge, and gives id's engine (in the q folder) what it needs
from the hardware: text on the screen and files from the disc.

What you should see when it works:
  - the Start map loading from PAK0.PAK (text)
  - then the level in 3D, first person, on the whole 704 x 480 screen
  - walk through one of the three halls to pick a skill, then into the
    portal of the first episode: E1M1 loads

30 pictures a second; the game logic runs at 15.

Pad: D-pad turn and walk, L / R sidestep, B or C jump, A fire, Y next weapon,
X / Z look up / down, Start pause. While paused, X shows or hides the numbers
at the top of the screen, Y skips to the next level, A starts the speed test.

Speed test (also: hold L and R together for 2 seconds). The camera then turns once
around at every monster's place in the level, first with textures, then flat,
and shows the results. Any button stops it.

New file, written for this port. GPL v2 or later, like the code it links to.
*/

#include <jo/jo.h>
#include "q/sat_cart.h"
#include "q/sat_pack.h"

/* id's engine, Quake side (q/sat_sys.c) */
void                        QSat_Init(void *heap, int heapbytes);
void                        QSat_Frame(void);
void                        QSat_FrameRest(void);
void                        QSat_Stats(int *active, int *edicts, int *monsters, int *heapused, int *gametime10);
extern int                  sat_spots[40][3];
extern int                  sat_numspots;

/* the player (q/sat_player.c) */
void                        QSat_Input(int buttons, int ticks);
int                         QSat_View(int part, int *x, int *y, int *z, int *yaw, int *pitch);
void                        QSat_PlayerInfo(char *map, int *skill, int *health, int *x, int *y, int *z);

/* the renderer (q/sat_render.c) */
void                        R_Sat_GetPalette(unsigned char *rgb768);
int                         R_Sat_Begin(void);
int                         R_Sat_End(void);
void                        R_Sat_SetView(int x, int y, int z, int yaw, int pitch);
void                        R_Sat_Emit(void);
void                        R_Sat_SetCamera(float x, float y, float z, float yaw, float pitch);
extern int                  r_stat_faces;
extern int                  r_stat_quads;

extern int                  r_textured;
extern int                  r_stat_cut;
extern int                  r_stat_missing;
extern int                  r_stat_coarse;
extern int                  r_stat_ents;
extern int                  r_hud_tint;
int                         QSat_LowUsed(void);
void                        QSat_NextMap(void);

/* 1: poses the game for screenshots by itself (q/sat_photo.c). 0: the normal game */
#define PHOTO               (0)
int                         QSat_Photo(int hold);
/* 1: the game plays E1M1 by itself (q/sat_demo.c). 0: the normal game */
#define DEMO                (0)
#define DEMO_SEED           (34)    /* which row of chances; some are deadly */
int                         QSat_Demo(int half);
void                        QSat_DemoStart(int seed);
extern int                  q_intermission;
extern int                  photo_shot;
extern int                  r_tex_budget;
extern unsigned int         r_stat_cutticks;

unsigned char               *sat_vram = (unsigned char *)JO_VDP1_VRAM;
unsigned char               *sat_lowram = (unsigned char *)0x00200000;     /* 1 MB, free: Jo leaves it to the game */

static jo_palette           screen_palette;
static bool                 con_visible = true;

#define CART_ADDRESS        ((unsigned char *)0x22400000)
#define CART_BYTES          (4 * 1024 * 1024)

/* ---------------------------------------------------------------------
   Screen console: the last CON_ROWS lines of text, 40 characters wide
   --------------------------------------------------------------------- */
#define CON_COLS            (40)
#define CON_ROWS            (21)
#define CON_TOP             (1)

static char                 con_line[CON_ROWS][CON_COLS + 1];
static int                  con_col;

static void                 con_redraw(void)
{
    int                     r;
    int                     c;
    char                    out[CON_COLS + 1];

    for (r = 0; r < CON_ROWS; ++r)
    {
        for (c = 0; c < CON_COLS && con_line[r][c]; ++c)
            out[c] = con_line[r][c];
        for (; c < CON_COLS; ++c)
            out[c] = ' ';
        out[CON_COLS] = 0;
        jo_print(0, CON_TOP + r, out);
    }
}

static void                 con_newline(void)
{
    int                     r;
    int                     c;

    for (r = 0; r < CON_ROWS - 1; ++r)
        for (c = 0; c <= CON_COLS; ++c)
            con_line[r][c] = con_line[r + 1][c];
    con_line[CON_ROWS - 1][0] = 0;
    con_col = 0;
}

void                        sat_print(char *text)
{
    static unsigned int     shown;
    bool                    scrolled;

    scrolled = false;
    for (; *text; ++text)
    {
        unsigned char       ch = (unsigned char)*text & 0x7f;

        if (ch == '\n')
        {
            con_newline();
            scrolled = true;
            continue;
        }
        if (ch < 32)
            continue;
        if (con_col >= CON_COLS)
        {
            con_newline();
            scrolled = true;
        }
        con_line[CON_ROWS - 1][con_col++] = (char)ch;
        con_line[CON_ROWS - 1][con_col] = 0;
    }
    if (!con_visible)
        return;
    con_redraw();
    if (scrolled && jo_core_get_vblank_count() - shown >= 15)
    {
        jo_core_run_frame();    /* let the picture catch up while loading, 4 times a second */
        shown = jo_core_get_vblank_count();
    }
}

/* ---------------------------------------------------------------------
   Messages from the game, on top of the picture
   --------------------------------------------------------------------- */
#define MSG_COLS            (40)
#define MSG_ROWS            (20)
#define MSG_NOTE            (2)     /* "You got the shells" */

static char                 msg_line[MSG_ROWS][MSG_COLS + 1];
static int                  msg_top, msg_rows;      /* where the message on the screen is */
static char                 msg_note[MSG_COLS + 1];
static int                  msg_time, note_time;    /* pictures left on the screen */
static bool                 msg_new, note_new;
static bool                 loading_up;             /* the loading screen is showing */
static unsigned int         load_start;
static int                  load_time;              /* seconds the last map took */

static void                 clear_message(void)
{
    int                     r;

    for (r = 0; r < msg_rows; ++r)
        jo_print(2, msg_top + r, "                                        ");
    msg_rows = 0;
}

/* center 0: a note at the top left, 1: in the middle for a while, 2: in the middle to stay */
void                        sat_message(char *text, int center)
{
    static char             part[MSG_COLS + 1];
    static int              part_len;
    int                     c, i, n, rows;

    if (!center)
    {
        /* the game sends one line in several pieces */
        for (; *text; ++text)
        {
            if (*text != '\n' && part_len < MSG_COLS)
                part[part_len++] = (char)(*text & 0x7f);
            if (*text == '\n' && part_len)
            {
                for (i = 0; i < MSG_COLS; ++i)
                    msg_note[i] = i < part_len ? part[i] : ' ';
                part_len = 0;
                note_time = 75;
                note_new = true;
            }
        }
        return;
    }
    if (msg_time < 0 && center == 1)
        return;                     /* do not wipe the end of level screen */
    clear_message();
    for (rows = 0; rows < MSG_ROWS && *text; ++rows)
    {
        for (c = 0; c < MSG_COLS; ++c)
            msg_line[rows][c] = ' ';
        for (n = 0; text[n] && text[n] != '\n' && n < MSG_COLS; ++n)
            ;
        for (i = 0; i < n; ++i)
            msg_line[rows][(MSG_COLS - n) / 2 + i] = (char)((text[i] & 0x7f) < 32 ? ' ' : text[i] & 0x7f);
        text += n;
        if (*text == '\n')
            ++text;
    }
    msg_rows = rows;
    msg_top = 13 - rows / 2;
    msg_time = center == 2 ? -1 : 75;
    msg_new = true;
}

static void                 show_messages(int half)
{
    int                     r;

    if (msg_new)
        for (r = 0; r < msg_rows; ++r)
            jo_print(2, msg_top + r, msg_line[r]);
    if (note_new)
        jo_print(2, MSG_NOTE, msg_note);
    msg_new = note_new = false;
    if (msg_time > 0 && (msg_time -= half) <= 0)
    {
        msg_time = 0;
        clear_message();
    }
    if (note_time > 0 && (note_time -= half) <= 0)
        jo_print(2, MSG_NOTE, "                                        ");
}

extern volatile int         __jo_vdp1_no_clear;    /* see sat_second_cpu() */

/* Called when the engine starts to load a map. */
void                        sat_loading(char *map)
{
    int                     i;

    if (con_visible)
        return;                     /* the first map: the text console shows what is going on */
    jo_clear_screen();
    msg_time = note_time = msg_rows = 0;
    msg_new = note_new = false;
    loading_up = true;
    load_start = jo_core_get_vblank_count();
    jo_printf(17, 14, "LOADING %s", map);
    sat_pack_map(map);
    __jo_vdp1_no_clear = 0;
    for (i = 0; i < 3; ++i)
        jo_core_run_frame();        /* nothing drawn: a black picture, on both sides of the frame buffer */
}

/* An empty screen for a report about the cartridge, and a stop that leaves it there */
static void                 report_clear(void)
{
    int                     r;

    for (r = 1; r < 28; ++r)
        jo_print(0, r, "                                        ");
}

static void                 report_halt(void)
{
    for (;;)
        jo_core_run_frame();
}

void                        sat_halt(void)
{
    con_visible = true;         /* an error must be readable, even over the 3D picture */
    con_redraw();
    for (;;)
        jo_core_run_frame();
}

/* ---------------------------------------------------------------------
   Disc: one file open at a time, read at any position
   --------------------------------------------------------------------- */
static jo_file              cd_file;
static bool                 cd_is_open;
static char                 cd_name[16];
static int                  cd_pos;

static bool                 same_name(const char *a, const char *b)
{
    while (*a && *a == *b)
    {
        ++a;
        ++b;
    }
    return (*a == *b);
}

#define DISC_SECTOR         (2048)

/* wrong sectors the drive gave and the reader threw away (jo_engine/fs.c, our change) */
extern unsigned int         __jo_cd_wrong_sector_total;

/* Jo has this in fs.c, but in none of its headers */
bool                        __jo_fs_seek_sector(void *handle, const int sector);

static bool                 cd_select(const char *name)
{
    int                     i;

    if (cd_is_open && same_name(name, cd_name))
        return (true);
    if (!jo_fs_file_exists(name))
        return (false);
    if (cd_is_open)
    {
        jo_fs_close(&cd_file);
        cd_is_open = false;
    }
    if (!jo_fs_open(&cd_file, name))
        return (false);
    for (i = 0; i < 15 && name[i]; ++i)
        cd_name[i] = name[i];
    cd_name[i] = 0;
    cd_is_open = true;
    cd_pos = 0;
    return (true);
}

int                         disc_size(char *name)
{
    if (!cd_select(name))
        return (-1);
    return (cd_file.size);
}

/* What came from the disc must be in the cartridge now. If not, say so and stop: going on
   only gives a picture of random dots, or a crash somewhere else. */
static void                 cart_check(volatile unsigned char *at, const unsigned char *from, int bytes, const char *name)
{
    int                     i, bad = 0, first = 0, got = 0;

    if (!(((unsigned int)at | (unsigned int)from) & 3))
    {
        for (i = bytes >> 2; i > 0; --i)
            if (((volatile unsigned int *)at)[i - 1] != ((unsigned int *)from)[i - 1])
                break;
        if (!i && !(bytes & 3))
            return;
    }
    for (i = 0; i < bytes; ++i)
    {
        int                 c = at[i];

        if (c == from[i])
            continue;
        if (!bad++)
        {
            first = i;
            got = c;
        }
    }
    if (!bad)
        return;
    report_clear();
    jo_print(0, 10, "THE RAM CARTRIDGE LOST DATA          ");
    jo_printf(0, 12, "file %s, %d bad of %d bytes      ", name, bad, bytes);
    jo_printf(0, 13, "at %x wrote %x read %x     ", (int)at + first, from[first], got);
    jo_printf(0, 14, "second read %x     ", at[first]);
    jo_print(0, 16, "Take a photo of this screen.         ");
    report_halt();
}

int                         disc_read(char *name, int offset, void *dest, int count)
{
    int                     got;

    if (!cd_select(name))
        return (-1);
    if (offset > cd_pos && offset - cd_pos <= cd_file.read_buffer_size - cd_file.read_index)
    {
        /* a little further on: those bytes are in memory already */
        if (!jo_fs_seek_forward(&cd_file, (unsigned int)(offset - cd_pos)))
            return (-1);
    }
    else if (offset != cd_pos)
    {
        /* anywhere else, forward or back: go straight to that sector of the disc */
        if (!__jo_fs_seek_sector(cd_file.handle, offset / DISC_SECTOR))
            return (-1);
        cd_file.read = offset - offset % DISC_SECTOR;
        cd_file.read_index = cd_file.read_buffer_size;
        if ((offset % DISC_SECTOR) && !jo_fs_seek_forward(&cd_file, (unsigned int)(offset % DISC_SECTOR)))
            return (-1);
    }
    cd_pos = offset;
    if (((unsigned int)dest & 0x0FF00000) == 0x00200000 ||
        ((unsigned int)dest & 0x0FC00000) == ((unsigned int)CART_ADDRESS & 0x0FC00000))
    {
        /* low RAM: the Saturn's DMA cannot reach it, so go through a buffer.
           The RAM cartridge: the same, and each piece is checked once it is there */
        static unsigned int bounce[4096];
        int                 n, total = 0;
        bool                cart = ((unsigned int)dest & 0x0FF00000) != 0x00200000;

        while (total < count)
        {
            n = count - total > (int)sizeof(bounce) ? (int)sizeof(bounce) : count - total;
            got = jo_fs_read_next_bytes(&cd_file, (char *)bounce, (unsigned int)n);
            if (got <= 0)
                break;
            jo_memcpy((char *)dest + total, bounce, (unsigned int)got);
            if (cart)
                cart_check((volatile unsigned char *)dest + total, (unsigned char *)bounce, got, name);
            total += got;
            cd_pos += got;
        }
        return (total);
    }
    got = jo_fs_read_next_bytes(&cd_file, (char *)dest, (unsigned int)count);
    if (got > 0)
        cd_pos += got;
    return (got);
}

/* ---------------------------------------------------------------------
   The picture: flat quads to the VDP1, far ones first
   --------------------------------------------------------------------- */
void                        sat_quad(int *xy, int color, int order)
{
    jo_pos2D_fixed          points[4];
    int                     i;

    for (i = 0; i < 4; ++i)
    {
        points[i].x = jo_int2fixed(xy[i * 2]);
        points[i].y = jo_int2fixed(xy[i * 2 + 1]);
    }
    /* order 0 is the nearest quad: a smaller depth is drawn later, on top */
    jo_sprite_draw_color_4p_fixed(points, (jo_color)(screen_palette.id * 256 + color),
                                  jo_int2fixed(1000 + order), false);
}

/* DIAG 1: does the VDP1 finish its picture in time? Counted at every VBLANK, printed at the top. */
#define DIAG                (0)
static int                  dg_cost, dg_cost1, dg_cost2, dg_q1, dg_q2;
static volatile int         dg_fields, dg_late, dg_latemin = 9999, dg_okmax, dg_latecmd, dg_lateq, dg_latecost, dg_qmin = 9999, dg_qmax;

static void                 dg_add(short *xy, int w)
{
    int                     rw, rh, a, i, q[8];

    for (i = 0; i < 8; ++i)
    {
        a = (i & 1) ? 479 : 703;
        q[i] = xy[i] < 0 ? 0 : xy[i] > a ? a : xy[i];
    }
    rw = (JO_ABS(q[2] - q[0]) + JO_ABS(q[4] - q[6])) >> 2;
    if (rw < (w >> 2)) rw = w >> 2;
    a = JO_ABS(q[1] - q[7]); rh = JO_ABS(q[5] - q[3]);
    if (a > rh) rh = a;
    dg_cost += 86 + (rw ? rw : 1) * (rh ? rh : 1);
}

static void                 dg_vblank(void)
{
    int                     k = dg_cost2 / 1000, copr;

    if (dg_q2 < 50)
        return;
    ++dg_fields;
    if (JO_VDP1_EDSR & 2)
    {
        if (k > dg_okmax) dg_okmax = k;
        if (dg_q2 > dg_qmax) dg_qmax = dg_q2;
        return;
    }
    copr = JO_VDP1_COPR;
    ++dg_late;
    dg_latecmd = ((copr << 3) & 0x7fff) >> 5;
    dg_lateq = dg_q2;
    dg_latecost = k;
    if (k < dg_latemin) dg_latemin = k;
    if (dg_q2 < dg_qmin) dg_qmin = dg_q2;
}

/* Jo's list of VDP1 commands (vdp1_command_pipeline.c; it is in none of its headers) */
jo_vdp1_command             *__jo_vdp1_add_command(const jo_fixed z);

/* ---------------------------------------------------------------------
   The picture modes. The engine always works in 704 x 480 and the corners are scaled here.

   480 lines are two fields of 240, and the VDP1 has to draw each one from nothing in 1/60 s:
   what it has not reached by then is missing. A real Saturn needs several times that for a room
   of Quake. With 240 lines a picture stays on the screen until the next one is finished,
   however long that takes: nothing is ever missing.
   --------------------------------------------------------------------- */
typedef struct
{
    short                   width, height, xs, ys;
    const char              *name;
}                           picture_mode_t;

static const picture_mode_t picture_modes[] =
{
    {704, 240, 0, 1, "704x240"},
    {352, 240, 1, 1, "352x240"},
    {704, 480, 0, 0, "704x480"}
};
#define PICTURE_MODES       ((int)(sizeof(picture_modes) / sizeof(picture_modes[0])))
static int                  picture_mode, pic_xs, pic_ys;

static void                 set_picture_mode(int mode)
{
    const picture_mode_t    *m = &picture_modes[mode];

    picture_mode = mode;
    jo_core_run_frame();
    jo_core_set_framerate(1);
    jo_core_set_screen_resolution(m->width, m->height);
    jo_core_set_framerate(2);
    pic_xs = m->xs;
    pic_ys = m->ys;
    /* the VDP1 cuts pieces off at the edges of the picture */
    __jo_vdp1_set_window(0, 0, m->width - 1, m->height - 1, 32767, m->width / 2, m->height / 2);
}

static __jo_force_inline void put_corners(jo_vdp1_command *c, const short *xy)
{
    if (!pic_ys)
    {
        ((unsigned int *)&c->xa)[0] = ((unsigned int *)xy)[0];
        ((unsigned int *)&c->xa)[1] = ((unsigned int *)xy)[1];
        ((unsigned int *)&c->xa)[2] = ((unsigned int *)xy)[2];
        ((unsigned int *)&c->xa)[3] = ((unsigned int *)xy)[3];
        return;
    }
    c->xa = (short)(xy[0] >> pic_xs); c->ya = (short)(xy[1] >> 1);
    c->xb = (short)(xy[2] >> pic_xs); c->yb = (short)(xy[3] >> 1);
    c->xc = (short)(xy[4] >> pic_xs); c->yc = (short)(xy[5] >> 1);
    c->xd = (short)(xy[6] >> pic_xs); c->yd = (short)(xy[7] >> 1);
}

/* How long the VDP1 really draws: from the VBLANK that gives it a new list (the jump at the start
   of its memory changes) to its "finished" interrupt */
static volatile unsigned int vd_start, vd_ms, vd_done, vd_fields, vd_cut, vd_at;
static unsigned short       vd_link;
void                        __jo_core_set_interrupt_handler(const unsigned int vector, void (*handler)(void));
void                        __jo_core_enable_scu_interrupts(const unsigned int mask);
void                        __jo_core_restore_scu_mask(void);

static void                 vd_vblank(void)
{
    unsigned short          link = ((volatile unsigned short *)JO_VDP1_VRAM)[1];

    ++vd_fields;
    if (picture_modes[picture_mode].height == 480)
    {
        /* a new drawing every field: was the last one finished? */
        if (!(JO_VDP1_EDSR & 2))
        {
            ++vd_cut;
            vd_at = ((JO_VDP1_COPR << 3) & 0x7fff) >> 5;
        }
        vd_start = jo_get_ticks();
    }
    else if (link != vd_link)
        vd_start = jo_get_ticks();
    vd_link = link;
}

static void __attribute__((interrupt_handler)) vd_end(void)
{
    vd_ms = jo_get_ticks() - vd_start;
    ++vd_done;
    __jo_core_restore_scu_mask();
}

/* An image drawn smaller than it is: the VDP1 skips every second dot of it instead of reading them all */
#define SHRINK_FAST         (1 << 12)

/* A textured piece: 16 color image with a color table, written straight into Jo's list of VDP1 commands */
void                        sat_textured(short *xy, int image, int w, int h, int table, int order)
{
    jo_vdp1_command         *c;

    c = __jo_vdp1_add_command(jo_int2fixed(1000 + order));
    if (c == JO_NULL)
        return;
    if (DIAG)
        dg_add(xy, w);
    c->ctrl = JO_VDP1_CMD_DISTORTED_SPRITE;
    c->pmod = JO_VDP1_COLOR_MODE_16_LOOKUP | JO_VDP1_END_CODE_DISABLE | JO_VDP1_TRANSPARENT_PIXEL_DISABLE | JO_VDP1_WINDOW_IN | SHRINK_FAST;
    c->colr = (unsigned short)table;
    c->srca = (unsigned short)image;
    c->size = (unsigned short)((w << 5) | h);
    put_corners(c, xy);
}

/* The same with the size ready made: width << 5 | height */
void                        sat_piece(short *xy, int image, int size, int table, int order)
{
    sat_textured(xy, image, size >> 5 & ~7, size & 255, table, order);
}

/* The same, but color 0 of the image is see-through (explosions, bubbles) */
void                        sat_seethrough(short *xy, int image, int w, int h, int table, int order)
{
    jo_vdp1_command         *c;

    c = __jo_vdp1_add_command(jo_int2fixed(1000 + order));
    if (c == JO_NULL)
        return;
    if (DIAG)
        dg_add(xy, w);
    c->ctrl = JO_VDP1_CMD_DISTORTED_SPRITE;
    c->pmod = JO_VDP1_COLOR_MODE_16_LOOKUP | JO_VDP1_END_CODE_DISABLE | JO_VDP1_WINDOW_IN;
    c->colr = (unsigned short)table;
    c->srca = (unsigned short)image;
    c->size = (unsigned short)((w << 5) | h);
    put_corners(c, xy);
}

/* A flat piece, cut off at the edges of the picture like the textured ones */
void                        sat_flat(short *xy, int color, int order)
{
    jo_vdp1_command         *c;

    c = __jo_vdp1_add_command(jo_int2fixed(1000 + order));
    if (c == JO_NULL)
        return;
    if (DIAG)
        dg_add(xy, 0);
    c->ctrl = JO_VDP1_CMD_POLYGON;
    c->pmod = JO_VDP1_END_CODE_DISABLE | JO_VDP1_TRANSPARENT_PIXEL_DISABLE | JO_VDP1_WINDOW_IN;
    if (color == 254)
        color = 255;            /* white: 254 means shadow to the VDP2 */
    c->colr = (unsigned short)(screen_palette.id * 256 + color);
    put_corners(c, xy);
}

unsigned int                sat_ticks(void)
{
    return (jo_get_ticks());
}

/* ---------------------------------------------------------------------
   Sound: the chip plays 32 sounds by itself, told directly by this CPU.
   The sound CPU stays off. (Jo Engine's audio module is not used.)
   --------------------------------------------------------------------- */
#define SOUND_RAM           ((volatile unsigned short *)0x25A00000)

int                         sat_snd_ready;

static void                 sound_start(void)
{
    int                     i, r;

    __jo_smpc_command(DisableSoundCPU);
    JO_SCSP_COMMON(0) = 0x020F;                     /* 512 KB of memory, full volume */
    for (i = 0; i < 32; ++i)
        for (r = 2; r < 0x18; r += 2)
            JO_SCSP_SLOT(i, r) = 0;
    for (i = 0; i < 32; ++i)
        JO_SCSP_SLOT(i, JO_SCSP_SLOT_CONTROL) = i == 31 ? JO_SCSP_KEY_ON_EXECUTE : 0;
    sat_snd_ready = 1;
}

void                        sat_snd_put(int at, void *data, int bytes)
{
    volatile unsigned short *out = SOUND_RAM + at / 2;
    unsigned short          *in = (unsigned short *)data;

    for (bytes = (bytes + 1) / 2; bytes > 0; --bytes)
        *out++ = *in++;
}

/* 0-255 to the chip's attenuation: 16 steps are half as loud */
static int                  sound_attenuation(int volume)
{
    int                     a = 0;

    if (volume <= 0)
        return (255);
    while (volume < 128)
    {
        volume <<= 1;
        a += 16;
    }
    a += (255 - volume) / 8;
    return (a > 255 ? 255 : a);
}

void                        sat_snd_level(int slot, int volume, int pan)
{
    int                     p;

    if (!sat_snd_ready)
        return;
    p = pan < 0 ? (0x10 | -pan) : pan;
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_TOTAL_LEVEL) = (unsigned short)sound_attenuation(volume);
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_MIXER) = (unsigned short)(JO_SCSP_DIRECT_LEVEL(6) | JO_SCSP_DIRECT_PAN(p));
}

void                        sat_snd_stop(int slot)
{
    if (!sat_snd_ready)
        return;
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_CONTROL) = JO_SCSP_KEY_ON_EXECUTE;
}

void                        sat_snd_play(int slot, int at, int samples, int loop, int half, int volume, int pan)
{
    if (!sat_snd_ready || samples < 2)
        return;
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_CONTROL) = JO_SCSP_KEY_ON_EXECUTE;     /* off first */
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_START_ADDRESS) = JO_SCSP_START_ADDRESS_LOW(at);
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_LOOP_START) = (unsigned short)(loop > 0 ? loop : 0);
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_LOOP_END) = (unsigned short)(samples - 1);
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_ENVELOPE_ATTACK) = JO_SCSP_ENVELOPE_ATTACK(31, 0, 0);
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_ENVELOPE_RELEASE) = JO_SCSP_ENVELOPE_RELEASE(31);
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_MODULATION) = 0;
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_PITCH) = JO_SCSP_PITCH(half ? -3 : -2, 0);   /* 44.1 kHz / 4 or / 8 */
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_LFO) = 0;
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_DSP_INPUT) = 0;
    sat_snd_level(slot, volume, pan);
    JO_SCSP_SLOT(slot, JO_SCSP_SLOT_CONTROL) = (unsigned short)(JO_SCSP_KEY_ON_EXECUTE | JO_SCSP_KEY_ON |
        (loop >= 0 ? JO_SCSP_LOOP_NORMAL : 0) | JO_SCSP_PCM_8BITS | JO_SCSP_START_ADDRESS_HIGH(at));
}

void                        sat_cdtrack(int track, int loop)
{
    (void)track;                /* music: later */
    (void)loop;
}

/* brightness 0: id's own colors, untouched (the default). Each step up gives every color the same
   15% more light, so the colors keep their tint and their balance, as if the lamp of the television
   were turned up. Only a color that would go past the brightest possible gets less. */
#define BRIGHTNESS_MAX      (8)
static int                  brightness = 0;

static void                 brighter(unsigned char *c)
{
    int                     i, more = 256 + brightness * 38, top = c[0] > c[1] ? c[0] : c[1];

    if (c[2] > top)
        top = c[2];
    if (top * more > 255 * 256)
        more = 255 * 256 / top;
    for (i = 0; i < 3 && brightness; ++i)
        c[i] = (unsigned char)(c[i] * more >> 8);
}

static void                 load_screen_palette(void)
{
    static unsigned char    rgb[768];
    static bool             made;
    int                     i;

    R_Sat_GetPalette(rgb);
    for (i = 0; i < 768; i += 3)
        brighter(rgb + i);
    if (!made)
        jo_create_palette(&screen_palette);
    made = true;
    for (i = 1; i < 256; ++i)
        jo_palette_set_color_24_bits(&screen_palette, i, rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]);
    jo_core_set_screen_palette(screen_palette.id);
}

/* The whole picture turns red when the player is hurt, gold when he picks something up */
static void                 tint_screen(int tint)
{
    static int              shown;

    if (tint == shown)
        return;
    shown = tint;
    if (!tint)
        jo_disable_screen_color_filter(JO_SPRITE_SCREEN);
    else if (tint > 0)
        jo_set_screen_color_filter_a(JO_SPRITE_SCREEN, (short)(tint * 3), (short)-tint, (short)-tint);
    else
        jo_set_screen_color_filter_a(JO_SPRITE_SCREEN, (short)(-tint * 2), (short)(-tint * 2), 0);
}

static int                  read_buttons(void)
{
    int                     b;

    b = 0;
    if (!jo_is_pad1_available())
        return (0);
    if (jo_is_pad1_key_pressed(JO_KEY_LEFT))  b |= 1;
    if (jo_is_pad1_key_pressed(JO_KEY_RIGHT)) b |= 2;
    if (jo_is_pad1_key_pressed(JO_KEY_UP))    b |= 4;
    if (jo_is_pad1_key_pressed(JO_KEY_DOWN))  b |= 8;
    if (jo_is_pad1_key_pressed(JO_KEY_L))     b |= 16;
    if (jo_is_pad1_key_pressed(JO_KEY_R))     b |= 32;
    if (jo_is_pad1_key_pressed(JO_KEY_X))     b |= 64;
    if (jo_is_pad1_key_pressed(JO_KEY_Z))     b |= 128;
    if (jo_is_pad1_key_pressed(JO_KEY_A))     b |= 256;
    if (jo_is_pad1_key_pressed(JO_KEY_C))     b |= 512;
    if (jo_is_pad1_key_pressed(JO_KEY_B))     b |= 512;
    if (jo_is_pad1_key_pressed(JO_KEY_Y))     b |= 1024;
    return (b);
}

/* ---------------------------------------------------------------------
   The 4 MB RAM cartridge: the engine's whole heap lives there
   --------------------------------------------------------------------- */
/* A-bus timings to try, fastest first. The first one is Sega's (Technical Bulletin 47): three
   waits, and the cartridge cannot ask for more. Some cartridges need the others. */
static const unsigned int   cart_timing[] =
{
    0x23301FF0,     /* Sega's */
    0x33301FF0,     /* the same, but the cartridge may ask the Saturn to wait */
    0x38801FF0,     /* eight waits */
    0x7FF01FF0      /* as slow as it goes */
};
#define CART_TIMINGS        ((int)(sizeof(cart_timing) / sizeof(cart_timing[0])))

static void                 cart_setup(unsigned int timing)
{
    JO_RAM_CARTRIDGE_ENABLE = 1;        /* first the cartridge, then the bus */
    JO_SCU_ASR0 = timing;
    JO_SCU_AREF = 0x00000013;
    (void)*(volatile unsigned int *)CART_ADDRESS;
}

/* Finds a timing the cartridge works with. Returns its number (from 1), or 0. */
static int                  cart_ready(void)
{
    satcart_t               t;
    int                     i, row = 8, id = JO_RAM_CARTRIDGE_ID;

    jo_printf(0, 3, "Testing the RAM cartridge (ID %x)...", id);
    for (i = 0; i < CART_TIMINGS; ++i)
    {
        jo_printf(0, 5, "timing %d of %d   ", i + 1, CART_TIMINGS);
        jo_core_run_frame();
        cart_setup(cart_timing[i]);
        SatCart_Test((volatile unsigned int *)CART_ADDRESS, CART_BYTES, &t);
        if (!t.errors)
        {
            jo_printf(0, row, "timing %d: 4 MB OK                     ", i + 1);
            return (i + 1);
        }
        jo_printf(0, row++, "timing %d: BAD, test %d, %d errors       ", i + 1, t.step, t.errors);
        jo_printf(0, row++, " at %x wrote %x read %x     ", (int)t.at, (int)t.want, (int)t.got);
    }
    return (0);
}

/* ---------------------------------------------------------------------
   Speed test: the same walk through the level every time
   --------------------------------------------------------------------- */
#define TOUR_HOLD           (60)    /* pictures L and R are held before it starts */
#define TOUR_MAX            (40)
#define TOUR_TURN           (90)    /* pictures per place: 4 degrees each */

typedef struct
{
    int                     frames, slow, work, worst, quads, maxquads, soft, missing, fields;
}                           tour_result;

static int                  tour_pos[TOUR_MAX][3];
static int                  tour_count;
static int                  tour_step = -1;     /* -1: not running */
static int                  tour_pass;          /* 0 textured, 1 flat */
static tour_result          tour_res[2];

static void                 tour_start(void)
{
    unsigned int            i;

    for (tour_count = 0; tour_count < TOUR_MAX && tour_count < sat_numspots; ++tour_count)
        for (i = 0; i < 3; ++i)
            tour_pos[tour_count][i] = sat_spots[tour_count][i];
    if (!tour_count)
        return;
    for (i = 0; i < sizeof(tour_res); ++i)
        ((char *)tour_res)[i] = 0;
    tour_step = tour_pass = 0;
    r_textured = 1;
}

static void                 tour_camera(void)
{
    int                     *p = tour_pos[tour_step / TOUR_TURN];

    R_Sat_SetCamera((float)p[0], (float)p[1], (float)(p[2] + 30), (float)((tour_step % TOUR_TURN) * 4), 0.0f);
}

static void                 tour_show(int pass, int row)
{
    tour_result             *t = &tour_res[pass];

    if (!t->frames)
        return;
    jo_printf(0, row, "%s work %d ms, worst %d, late %d of %d      ", pass ? "FLAT" : "TEX ",
              t->work / t->frames, t->worst, t->slow, t->frames);
    jo_printf(0, row + 1, "  fps %d  quads %d max %d miss %d soft %d      ", t->frames * 60 / t->fields,
              t->quads / t->frames, t->maxquads, t->missing / t->frames, t->soft / t->frames);
}

/* one picture is done: its time in milliseconds, and how many fields of the screen it took */
static void                 tour_count_frame(int work, int fields)
{
    tour_result             *t = &tour_res[tour_pass];

    ++t->frames;
    t->fields += fields;
    t->work += work;
    if (work > t->worst)
        t->worst = work;
    if (fields > 2)
        ++t->slow;
    t->quads += r_stat_quads;
    if (r_stat_quads > t->maxquads)
        t->maxquads = r_stat_quads;
    t->soft += r_textured ? r_stat_coarse : 0;
    t->missing += r_textured ? r_stat_missing : 0;
    if (++tour_step < tour_count * TOUR_TURN)
        return;
    tour_step = 0;
    r_textured = 0;
    if (++tour_pass == 2)
    {
        tour_step = -1;
        r_textured = 1;
        tour_show(0, 0);
        tour_show(1, 2);
        jo_printf(0, 28, "SPEED TEST DONE, %d places              ", tour_count);
    }
}

/* Each text color is color 1 of its own group of 16 */
static void                 text_colors(void)
{
    static const unsigned char  rgb[7][3] =
    {
        {255, 255, 255}, {0, 0, 0}, {255, 0, 0}, {0, 255, 0}, {255, 255, 0}, {0, 0, 255}, {255, 0, 255}
    };
    jo_palette              text;
    int                     i;

    text.id = 0;
    for (i = 0; i < 7; ++i)
        jo_palette_set_color_24_bits(&text, i * 16 + 1, rgb[i][0], rgb[i][1], rgb[i][2]);
}

/* 1: the picture covers the whole screen, the VDP1 need not clear it first (jo_engine/vdp1_command_pipeline.c, our change) */

/* The second CPU works on the picture (sat_render.c) while this one runs the game */
typedef void                (*slave_job)(void *argument);
void                        __jo_core_add_slave_job(const slave_job function, void *argument);

void                        sat_second_cpu(void (*job)(void *))
{
    jo_cpu_cache_purge();       /* what the other one writes now must be read from the memory */
    __jo_core_add_slave_job(job, JO_NULL);
}

/* The game moves in half steps of 1/30 s, by the clock: at a low picture rate several of them
   for one picture, so the game itself never runs slower */
static int                  game_ticks, game_half;

static void                 run_game(int ticks)
{
    int                     n;

    game_ticks += ticks;
    for (n = 0; game_ticks >= 2 && n < 4; ++n)
    {
        game_ticks -= 2;
        if (!game_half)
            QSat_Frame();
        else
            QSat_FrameRest();
        game_half = !game_half;
    }
    if (game_ticks >= 2)
        game_ticks = 0;
}

void                        jo_main(void)
{
    int                     buttons, hold = 0, last_work = 33, cart;
    bool                    tour_done = false, tour_wait = false;
    char                    map[64];
    int                     skill = 0, health = 0, px = 0, py = 0, pz = 0, yaw, pitch;
    unsigned int            vb_now;
    unsigned int            frames;
    unsigned int            t0, t1, t2, t3, t4;
    unsigned int            t_game, t_build, t_emit, t_jo;
    unsigned int            vb, vb_mark = 0, vb_frame = 0;
    int                     fps10;
    bool                    start, start_was = false;
    bool                    lr_was = false, ud_was = false;
    bool                    paused = false, x_was = false, let_go = false, show_numbers = true;
    unsigned int            pictures = 0;
    int                     photo_buttons = 0;
    bool                    demo_on = false;
    unsigned int            demo_from = 0, demo_time = 0;
    int                     active = 0, ticks = 2;
    unsigned int            tg;
    int                     edicts;
    int                     monsters;
    int                     heapused;
    int                     gametime10;

    jo_core_init(JO_COLOR_Black);
    /* 24 bit colors: dark scenes need the fine steps the default 15 bit colors lose */
    jo_vdp2_set_color_ram_mode(JO_VDP2_COLOR_RAM_1024_24_BITS);
    /* On a real Saturn that change damages the colors of the text (the two halves of the color
       memory are one until the new mode starts), and it came out black. Set them again, as 24 bit
       colors: jo_set_printf_palette_color() does not know this mode. */
    jo_core_run_frame();
    jo_core_run_frame();
    text_colors();
    jo_print(0, 0, "QUAKE ENGINE - SEGA SATURN PORT");
    jo_core_run_frame();

    cart = cart_ready();
    if (!cart)
    {
        jo_print(0, 18, "The 4 MB RAM cartridge is missing,");
        jo_print(0, 19, "or does not keep what is written to it.");
        jo_print(0, 21, "Take a photo of this screen.");
        report_halt();
    }
    /* long enough to read, or to take a photo */
    for (hold = 0; hold < (cart > 1 ? 600 : 60); ++hold)
        jo_core_run_frame();
    hold = 0;
    for (frames = 3; frames < 22; ++frames)
        jo_print(0, (int)frames, "                                        ");

    jo_fs_set_read_sector_count(16);
    sound_start();
    load_start = jo_core_get_vblank_count();
    sat_pack_map("start");
    if (DIAG)
        jo_core_add_vblank_callback(dg_vblank);
    QSat_Init(CART_ADDRESS, CART_BYTES);
    load_screen_palette();

    frames = 0;
    t_game = t_build = t_emit = t_jo = 0;
    for (;;)
    {
        t0 = jo_get_ticks();
        if (PHOTO)
        {
            photo_buttons = QSat_Photo(600);
            paused = photo_shot != 0;
        }
        if (DEMO && active && !demo_on && !(frames & 1))
        {
            demo_on = true;
            QSat_DemoStart(DEMO_SEED);
        }
        if (!active || con_visible)
            run_game(2);            /* still loading */
        ++pictures;
        t1 = jo_get_ticks();
        ++frames;
        if (con_visible || (pictures & 31) == 0)
            QSat_Stats(&active, &edicts, &monsters, &heapused, &gametime10);
        if (active && con_visible)
        {
            /* the map is up: the loading text makes room for the picture */
            con_visible = false;
            jo_clear_screen();
            /* from here the VDP1 gets whole frames to draw, and shows only finished pictures */
            set_picture_mode(0);
            load_time = (int)(jo_core_get_vblank_count() - load_start) / 60;
            jo_core_add_vblank_callback(vd_vblank);
            __jo_core_set_interrupt_handler(JO_VECTOR_SPRITE_END, vd_end);
            __jo_core_enable_scu_interrupts(JO_SCU_INT_SPRITE_END);
            vb_mark = jo_core_get_vblank_count();
        }
        t2 = t3 = t1;
        if (active)
        {
            start = jo_is_pad1_available() && jo_is_pad1_key_pressed(JO_KEY_START);
            if (start && !start_was)
            {
                paused = !paused;
                jo_print(19, 13, paused ? "PAUSED" : "      ");
                jo_printf(17, 15, "%s ", paused ? picture_modes[picture_mode].name : "       ");
                if (paused)
                    jo_printf(14, 17, "BRIGHTNESS %d ", brightness);
                else
                    jo_print(14, 17, "              ");
            }
            start_was = start;
            buttons = read_buttons();
            if (paused)
            {
                if ((buttons & 64) && !x_was)
                {
                    show_numbers = !show_numbers;
                    jo_print(0, 0, "                                            ");
                    jo_print(0, 1, "                                            ");
                    jo_print(0, 2, "                                            ");
                }
                x_was = (buttons & 64) != 0;
                /* L and R: the other picture modes */
                if ((buttons & 48) && !lr_was)
                {
                    set_picture_mode((picture_mode + ((buttons & 32) ? 1 : PICTURE_MODES - 1)) % PICTURE_MODES);
                    jo_printf(17, 15, "%s ", picture_modes[picture_mode].name);
                }
                lr_was = (buttons & 48) != 0;
                /* up and down: brightness */
                if ((buttons & 12) && !ud_was)
                {
                    brightness += (buttons & 4) ? 1 : -1;
                    brightness = brightness < 0 ? 0 : brightness > BRIGHTNESS_MAX ? BRIGHTNESS_MAX : brightness;
                    load_screen_palette();
                    jo_printf(14, 17, "BRIGHTNESS %d ", brightness);
                }
                ud_was = (buttons & 12) != 0;
                if (buttons & (1024 | 256))
                {
                    paused = false;
                    jo_print(19, 13, "      ");
                    jo_print(17, 15, "        ");
                    jo_print(14, 17, "              ");
                    if (buttons & 1024)
                        QSat_NextMap();
                    else
                        tour_wait = true;
                    let_go = true;
                }
                buttons = 0;
            }
            if (let_go)
            {
                /* what was pressed in the pause menu is not for the game */
                if (read_buttons())
                    buttons = 0;
                else
                    let_go = false;
            }
            if (buttons || start)
            {
                if (tour_step >= 0)
                    r_textured = 1;
                if (tour_step >= 0 || tour_done)
                    jo_clear_screen();
                tour_step = -1;
                tour_done = false;
            }
            hold = (buttons & 48) == 48 ? hold + 1 : 0;
            if (hold == TOUR_HOLD)
                tour_wait = true;
            if (tour_wait && !buttons && !let_go)
            {
                /* starts when the buttons are let go */
                tour_wait = false;
                tour_start();
                tour_done = tour_step >= 0;
            }
            if (PHOTO)
            {
                buttons = photo_buttons;
                show_numbers = false;
            }
            if (DEMO)
            {
                buttons = QSat_Demo(frames & 1);
                show_numbers = false;
                if (demo_on && !demo_from && buttons)
                    demo_from = sat_ticks();
                if (q_intermission && !demo_time)
                {
                    demo_time = (sat_ticks() - demo_from) / 100;
                    if (DIAG)
                        jo_printf(12, 27, "played in %d.%d seconds", demo_time / 10, demo_time % 10);
                }
            }
            if (tour_step < 0 && !paused)
                QSat_Input(buttons, ticks);
            if (tour_step >= 0)
                tour_camera();
            else if (QSat_View((game_half ? 1 : 3) + game_ticks, &px, &py, &pz, &yaw, &pitch))
            {
                if (loading_up)
                {
                    loading_up = false;
                    jo_clear_screen();
                    load_time = (int)(jo_core_get_vblank_count() - load_start) / 60;
                }
                R_Sat_SetView(px, py, pz, yaw, pitch);
            }
            /* sharpen textures with the time the last picture had left */
            r_tex_budget = last_work < 18 ? 12288 : last_work < 24 ? 6144 : 3072;
            R_Sat_Begin();
            tg = jo_get_ticks();
            if (!paused)
                run_game(ticks);
            tg = jo_get_ticks() - tg;
            t_game += tg;
            t_build -= tg;
            __jo_vdp1_no_clear = R_Sat_End() > 20 && picture_modes[picture_mode].height == 240;
            if (!paused && !PHOTO)
                show_messages(ticks > 2 ? ticks >> 1 : 1);
            tint_screen(PHOTO ? 0 : r_hud_tint);
            t2 = jo_get_ticks();
            R_Sat_Emit();
            t3 = jo_get_ticks();
            last_work = (int)(t3 - t0) - (int)r_stat_cutticks;
        }
        if (DIAG)
        {
            dg_cost2 = dg_cost1; dg_q2 = dg_q1;
            dg_cost1 = dg_cost; dg_q1 = r_stat_quads;
            dg_cost = 0;
            if (active && !(pictures & 15))
            {
                jo_printf(0, 2, "fields %d late %d  ", dg_fields, dg_late);
                jo_printf(0, 3, "cost: ok up to %d, late from %d  ", dg_okmax, dg_latemin);
                jo_printf(0, 4, "quads: ok up to %d, late from %d  ", dg_qmax, dg_qmin);
                jo_printf(0, 5, "last late: at %d of %d cost %d  ", dg_latecmd, dg_lateq, dg_latecost);
            }
        }
        jo_core_run_frame();
        t4 = jo_get_ticks();
        if (active)
        {
            /* 30 pictures a second: every frame lasts exactly 2 fields of the 60 Hz screen */
            while ((unsigned int)(jo_core_get_vblank_count() - vb_frame) < 2)
                ;
            vb_now = jo_core_get_vblank_count();
            if (tour_step >= 0)
                tour_count_frame((int)(t3 - t0), (int)(vb_now - vb_frame));
            ticks = (int)(vb_now - vb_frame);
            if (ticks > 8)
                ticks = 8;
            vb_frame = vb_now;
        }

        /* where the time of a frame goes, averaged over 32 frames (milliseconds) */
        t_game += t1 - t0;
        t_build += t2 - t1;
        t_emit += t3 - t2;
        t_jo += t4 - t3;
        if (active && (pictures & 31) == 0 && (tour_step >= 0 || !tour_done))
        {
            vb = jo_core_get_vblank_count();
            fps10 = (vb != vb_mark) ? (32 * 600) / (int)(vb - vb_mark) : 0;
            vb_mark = vb;
            QSat_PlayerInfo(map, &skill, &health, &px, &py, &pz);
            if (show_numbers)
            {
                jo_printf(0, 0, "%d.%d FPS  game %d draw %d jo %d  q %d m %d ", fps10 / 10, fps10 % 10, t_game / 32, t_build / 32, t_jo / 32, r_stat_quads, r_stat_ents);
                jo_printf(0, 1, "%s %d %d %d  load %ds mem %d %d  ", map, px, py, pz, load_time, heapused / 1024, QSat_LowUsed() / 1024);
                if (picture_modes[picture_mode].height == 480)
                    jo_printf(0, 2, "%s chip: cut %d of %d, at %d    ", picture_modes[picture_mode].name, (int)vd_cut, (int)vd_fields, (int)vd_at);
                else
                    jo_printf(0, 2, "%s chip %d ms  disc %d/%d/%d       ", picture_modes[picture_mode].name, (int)vd_ms, sat_pack_hits, sat_pack_misses, (int)__jo_cd_wrong_sector_total);
                vd_cut = vd_fields = 0;
            }
            t_game = t_build = t_emit = t_jo = 0;
        }
    }
}

/*
** END OF FILE
*/
