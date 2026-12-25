/*
Quake Engine - Sega Saturn port
main.c: the Saturn side. Starts the machine with Jo Engine, finds the
4 MB RAM cartridge, and gives id's engine (in the q folder) what it needs
from the hardware: text on the screen and files from the disc.

What you should see when it works:
  - the Start map loading from PAK0.PAK (text)
  - then the level in 3D, first person, 704 x 480 with a letterboxed
    704 x 360 picture
  - walk through one of the three halls to pick a skill, then into the
    portal of the first episode: E1M1 loads
  - status text in the black bars

30 pictures a second; the game logic runs at 15.

Pad: D-pad turn and walk, L / R sidestep, B or C jump, A fire,
X / Z look up / down, Start textures on / off.

Speed test: hold L and R together for 2 seconds. The camera then turns once
around at every monster's place in the level, first with textures, then flat,
and shows the results. Any button stops it.

New file, written for this port. GPL v2 or later, like the code it links to.
*/

#include <jo/jo.h>

/* id's engine, Quake side (q/sat_sys.c) */
void                        QSat_Init(void *heap, int heapbytes);
void                        QSat_Frame(void);
void                        QSat_FrameRest(void);
void                        QSat_Stats(int *active, int *edicts, int *monsters, int *heapused, int *gametime10);
extern int                  sat_spots[40][3];
extern int                  sat_numspots;

/* the player (q/sat_player.c) */
void                        QSat_Input(int buttons);
int                         QSat_View(int half, int *x, int *y, int *z, int *yaw, int *pitch);
void                        QSat_PlayerInfo(char *map, int *skill, int *health, int *x, int *y, int *z);

/* the renderer (q/sat_render.c) */
void                        R_Sat_GetPalette(unsigned char *rgb768);
int                         R_Sat_Frame(void);
void                        R_Sat_SetView(int x, int y, int z, int yaw, int pitch);
void                        R_Sat_Emit(void);
void                        R_Sat_SetCamera(float x, float y, float z, float yaw, float pitch);
extern int                  r_stat_faces;
extern int                  r_stat_quads;

extern int                  r_textured;
extern int                  r_stat_cut;
extern int                  r_stat_missing;
extern int                  r_stat_coarse;
extern int                  r_tex_budget;
extern unsigned int         r_stat_cutticks;

unsigned char               *sat_vram = (unsigned char *)JO_VDP1_VRAM;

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
    if (scrolled)
        jo_core_run_frame();    /* let the picture catch up while loading */
}

/* ---------------------------------------------------------------------
   Messages from the game, on top of the picture
   --------------------------------------------------------------------- */
#define MSG_COLS            (40)
#define MSG_ROWS            (6)
#define MSG_TOP             (12)
#define MSG_NOTE            (27)    /* "You got the shells" goes in the lower black bar */

static char                 msg_line[MSG_ROWS][MSG_COLS + 1];
static char                 msg_note[MSG_COLS + 1];
static int                  msg_time, note_time;    /* pictures left on the screen */
static bool                 msg_new, note_new;
static bool                 loading_up;             /* the loading screen is showing */
static unsigned int         load_start;
static int                  load_time;              /* seconds the last map took */

void                        sat_message(char *text, int center)
{
    static char             part[MSG_COLS + 1];
    static int              part_len;
    int                     r, c, i, n;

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
    for (r = 0; r < MSG_ROWS; ++r)
    {
        for (c = 0; c < MSG_COLS; ++c)
            msg_line[r][c] = ' ';
        for (n = 0; text[n] && text[n] != '\n' && n < MSG_COLS; ++n)
            ;
        for (i = 0; i < n; ++i)
            msg_line[r][(MSG_COLS - n) / 2 + i] = (char)(text[i] & 0x7f);
        text += n;
        if (*text == '\n')
            ++text;
    }
    msg_time = 75;
    msg_new = true;
}

static void                 show_messages(void)
{
    int                     r;

    if (msg_new)
        for (r = 0; r < MSG_ROWS; ++r)
            jo_print(2, MSG_TOP + r, msg_line[r]);
    if (note_new)
        jo_print(2, MSG_NOTE, msg_note);
    msg_new = note_new = false;
    if (msg_time && --msg_time == 0)
        for (r = 0; r < MSG_ROWS; ++r)
            jo_print(2, MSG_TOP + r, "                                        ");
    if (note_time && --note_time == 0)
        jo_print(2, MSG_NOTE, "                                        ");
}

/* Called when the engine starts to load a map. */
void                        sat_loading(char *map)
{
    int                     i;

    if (con_visible)
        return;                     /* the first map: the text console shows what is going on */
    jo_clear_screen();
    msg_time = note_time = 0;
    msg_new = note_new = false;
    loading_up = true;
    load_start = jo_core_get_vblank_count();
    jo_printf(17, 14, "LOADING %s", map);
    for (i = 0; i < 3; ++i)
        jo_core_run_frame();        /* nothing drawn: a black picture, on both sides of the frame buffer */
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

int                         sat_cd_open(char *name)
{
    if (!cd_select(name))
        return (-1);
    return (cd_file.size);
}

int                         sat_cd_read(char *name, int offset, void *dest, int count)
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

/* Jo's list of VDP1 commands (vdp1_command_pipeline.c; it is in none of its headers) */
jo_vdp1_command             *__jo_vdp1_add_command(const jo_fixed z);

/* A textured piece: 16 color image with a color table, written straight into Jo's list of VDP1 commands */
void                        sat_textured(short *xy, int image, int w, int h, int table, int order)
{
    jo_vdp1_command         *c;

    c = __jo_vdp1_add_command(jo_int2fixed(1000 + order));
    if (c == JO_NULL)
        return;
    c->ctrl = JO_VDP1_CMD_DISTORTED_SPRITE;
    c->pmod = JO_VDP1_COLOR_MODE_16_LOOKUP | JO_VDP1_END_CODE_DISABLE | JO_VDP1_TRANSPARENT_PIXEL_DISABLE | JO_VDP1_WINDOW_IN;
    c->colr = (unsigned short)table;
    c->srca = (unsigned short)image;
    c->size = (unsigned short)((w << 5) | h);
    ((unsigned int *)&c->xa)[0] = ((unsigned int *)xy)[0];
    ((unsigned int *)&c->xa)[1] = ((unsigned int *)xy)[1];
    ((unsigned int *)&c->xa)[2] = ((unsigned int *)xy)[2];
    ((unsigned int *)&c->xa)[3] = ((unsigned int *)xy)[3];
}

/* A flat piece, cut off at the edges of the picture like the textured ones */
void                        sat_flat(short *xy, int color, int order)
{
    jo_vdp1_command         *c;

    c = __jo_vdp1_add_command(jo_int2fixed(1000 + order));
    if (c == JO_NULL)
        return;
    c->ctrl = JO_VDP1_CMD_POLYGON;
    c->pmod = JO_VDP1_END_CODE_DISABLE | JO_VDP1_TRANSPARENT_PIXEL_DISABLE | JO_VDP1_WINDOW_IN;
    c->colr = (unsigned short)(screen_palette.id * 256 + color);
    ((unsigned int *)&c->xa)[0] = ((unsigned int *)xy)[0];
    ((unsigned int *)&c->xa)[1] = ((unsigned int *)xy)[1];
    ((unsigned int *)&c->xa)[2] = ((unsigned int *)xy)[2];
    ((unsigned int *)&c->xa)[3] = ((unsigned int *)xy)[3];
}

unsigned int                sat_ticks(void)
{
    return (jo_get_ticks());
}

static void                 load_screen_palette(void)
{
    static unsigned char    rgb[768];
    int                     i;

    R_Sat_GetPalette(rgb);
    jo_create_palette(&screen_palette);
    for (i = 1; i < 256; ++i)
        jo_palette_set_color_24_bits(&screen_palette, i, rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]);
    jo_core_set_screen_palette(screen_palette.id);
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
    return (b);
}

/* ---------------------------------------------------------------------
   The 4 MB RAM cartridge: the engine's whole heap lives there
   --------------------------------------------------------------------- */
static bool                 cart_ready(void)
{
    volatile unsigned int   *first = (volatile unsigned int *)CART_ADDRESS;
    volatile unsigned int   *last = (volatile unsigned int *)(CART_ADDRESS + CART_BYTES - 4);

    JO_SCU_ASR0 = 0x23301FF0;
    JO_SCU_AREF = 0x00000013;
    JO_RAM_CARTRIDGE_ENABLE = 1;

    *first = 0x51554B45;    /* "QUKE" */
    *last = 0x53415452;     /* "SATR" */
    return (*first == 0x51554B45 && *last == 0x53415452);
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

void                        jo_main(void)
{
    int                     buttons, hold = 0, last_work = 33;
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
    unsigned int            t_cut = 0, n_cut = 0, n_missing = 0;
    int                     active;
    int                     edicts;
    int                     monsters;
    int                     heapused;
    int                     gametime10;

    jo_core_init(JO_COLOR_Black);
    /* 24 bit colors: dark scenes need the fine steps the default 15 bit colors lose */
    jo_vdp2_set_color_ram_mode(JO_VDP2_COLOR_RAM_1024_24_BITS);
    jo_print(0, 0, "QUAKE ENGINE - SEGA SATURN PORT");
    jo_core_run_frame();

    if (!cart_ready())
    {
        jo_print(0, 3, "No 4 MB RAM cartridge found.");
        jo_print(0, 5, "In the emulator, set the cartridge");
        jo_print(0, 6, "to 4 MB (32 Mbit) RAM, then restart.");
        jo_printf(0, 8, "Cartridge ID read: %x", (int)JO_RAM_CARTRIDGE_ID);
        sat_halt();
    }

    jo_fs_set_read_sector_count(16);
    QSat_Init(CART_ADDRESS, CART_BYTES);
    load_screen_palette();

    frames = 0;
    t_game = t_build = t_emit = t_jo = 0;
    for (;;)
    {
        t0 = jo_get_ticks();
        /* the game (monsters, physics, scripts) thinks 15 times a second; the picture is drawn 30 times */
        if (!(frames & 1))
            QSat_Frame();
        else
            QSat_FrameRest();       /* the second half of that step */
        t1 = jo_get_ticks();
        ++frames;
        if (con_visible || (frames & 31) == 0)
            QSat_Stats(&active, &edicts, &monsters, &heapused, &gametime10);
        if (active && con_visible)
        {
            /* the map is up: the loading text makes room for the picture */
            con_visible = false;
            jo_clear_screen();
            /* from here the VDP1 gets whole frames to draw, and shows only finished pictures */
            jo_core_set_framerate(2);
            /* the VDP1 cuts the textured pieces off at the edges of the letterboxed picture */
            __jo_vdp1_set_window(0, 60, 703, 419, 32767, 352, 240);
            vb_mark = jo_core_get_vblank_count();
        }
        t2 = t3 = t1;
        if (active)
        {
            /* Start: textures on and off, to compare the speed */
            start = jo_is_pad1_available() && jo_is_pad1_key_pressed(JO_KEY_START);
            if (start && !start_was)
                r_textured = !r_textured;
            start_was = start;
            buttons = read_buttons();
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
            if (tour_wait && !buttons)
            {
                /* starts when the buttons are let go */
                tour_wait = false;
                tour_start();
                tour_done = tour_step >= 0;
            }
            if (tour_step < 0)
                QSat_Input(buttons);
            if (tour_step >= 0)
                tour_camera();
            else if (QSat_View((frames & 1), &px, &py, &pz, &yaw, &pitch))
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
            R_Sat_Frame();
            show_messages();
            t_cut += r_stat_cutticks;
            n_cut += r_stat_cut;
            n_missing += r_stat_missing;
            t2 = jo_get_ticks();
            R_Sat_Emit();
            t3 = jo_get_ticks();
            last_work = (int)(t3 - t0) - (int)r_stat_cutticks;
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
            vb_frame = vb_now;
        }

        /* where the time of a frame goes, averaged over 32 frames (milliseconds) */
        t_game += t1 - t0;
        t_build += t2 - t1;
        t_emit += t3 - t2;
        t_jo += t4 - t3;
        if (active && (frames & 31) == 0 && (tour_step >= 0 || !tour_done))
        {
            vb = jo_core_get_vblank_count();
            fps10 = (vb != vb_mark) ? (32 * 600) / (int)(vb - vb_mark) : 0;
            vb_mark = vb;
            jo_printf(0, 0, "%s  faces %d quads %d  fps %d.%d    ", r_textured ? "TEXTURED" : "FLAT", r_stat_faces, r_stat_quads, fps10 / 10, fps10 % 10);
            jo_printf(0, 1, "ms: game %d build %d cut %d emit %d jo %d    ", t_game / 32, t_build / 32, t_cut / 32, t_emit / 32, t_jo / 32);
            QSat_PlayerInfo(map, &skill, &health, &px, &py, &pz);
            jo_printf(0, 28, "%s skill %d health %d at %d %d %d      ", map, skill, health, px, py, pz);
            jo_printf(0, 29, "heap %d KB cut %d miss %d load %d s   ", heapused / 1024, n_cut / 32, n_missing / 32, load_time);
            t_cut = n_cut = n_missing = 0;
            t_game = t_build = t_emit = t_jo = 0;
        }
    }
}

/*
** END OF FILE
*/
