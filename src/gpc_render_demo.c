/*
 * gpc_render_demo.c - renders test frames to PPM files (no SDL needed).
 *
 *   gpc_render_demo CAR1.PES outdir
 *
 * Builds the same track as index.html, draws several camera poses with the
 * road renderer and puts the real dashboard shape ("dash" from CAR1.PES, at
 * the x/y stored in its header) on top.
 */
#include "gpc_render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void write_ppm(const char *path, const gpc_u8 *pix, int w, int h)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (i = 0; i < w * h; i++) fwrite(gpc_ega_palette[pix[i] & 15], 1, 3, f);
    fclose(f);
}

static void build_js_track(GpcTrack *t)
{
    int i;
    gpc_track_init(t);
    for (i = 0; i < 10; i++) gpc_track_add(t, 0.0, 0.0, 0, 0);
    for (i = 0; i < 20; i++) gpc_track_add(t, 0.1 * i, 0.0, 1, 0);
    for (i = 0; i < 20; i++) gpc_track_add(t, 2.0, 0.0, 0, 1);
}

/* camera standing on segment k, looking along its heading */
static GpcCamera cam_on(const GpcTrack *t, int k)
{
    GpcCamera c;
    c.x = t->seg[k].x;
    c.y = 50.0;
    c.z = t->seg[k].z;
    c.rot_y = -t->seg[k].heading;
    c.rot_x = 0.0;
    c.road = NULL;
    return c;
}

int main(int argc, char **argv)
{
    GpcBuffer buf;
    GpcArchive arc;
    GpcShapeHeader sh;
    GpcTrack track;
    static gpc_u8 screen[GPC_SCREEN_W * GPC_SCREEN_H];
    gpc_u8 *dash_px = NULL;
    int dash_i, w = 0, h = 0, dx = 0, dy = 0;
    unsigned f;
    GpcCamera cams[5];
    const char *names[5] = { "start", "straight", "curve", "before_tunnel", "in_tunnel" };

    if (argc != 3) { fprintf(stderr, "usage: %s CAR1.PES outdir\n", argv[0]); return 2; }

    /* real dashboard from the game data */
    if (gpc_load_packed(argv[1], &buf) != GPC_OK ||
        gpc_archive_open(&arc, buf.data, buf.size) != GPC_OK ||
        (dash_i = gpc_archive_find(&arc, "dash")) < 0) {
        fprintf(stderr, "cannot load 'dash' from %s\n", argv[1]);
        return 1;
    }
    if (gpc_shape_parse(&sh, gpc_archive_entry_data(&arc, dash_i),
                        gpc_archive_entry_size(&arc, dash_i), 0) != GPC_OK) {
        fprintf(stderr, "bad dash shape\n");
        return 1;
    }
    w = (int)GPC_SHAPE_WIDTH(&sh);
    h = (int)GPC_SHAPE_HEIGHT(&sh);
    dx = sh.x;
    dy = sh.y;
    dash_px = (gpc_u8 *)malloc((size_t)(w * h));
    if (!dash_px || gpc_shape_to_indexed(&sh, gpc_archive_entry_data(&arc, dash_i),
                                         gpc_archive_entry_size(&arc, dash_i), dash_px) != GPC_OK)
        return 1;

    build_js_track(&track);

    memset(cams, 0, sizeof(cams));
    cams[0].x = 0;   cams[0].y = 50; cams[0].z = -200; cams[0].rot_y = 0; cams[0].rot_x = 0;
    cams[1].x = 0;   cams[1].y = 50; cams[1].z = 400;  cams[1].rot_y = 0; cams[1].rot_x = 0;
    cams[2] = cam_on(&track, 14);
    cams[3] = cam_on(&track, 27);
    cams[4] = cam_on(&track, 36);

    for (f = 0; f < 5; f++) {
        GpcCanvas cv;
        char path[512];

        memset(screen, 0, sizeof(screen));
        gpc_canvas_init(&cv, screen, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H);
        gpc_draw_background(&cv, GPC_C_CYAN_LT, GPC_C_GREEN);
        gpc_draw_road(&cv, &track, &cams[f]);
        gpc_draw_tunnel(&cv, &track, &cams[f]);          /* clipped to the 3D view */
        gpc_blit_indexed(screen, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H,
                         dx, dy, w, h, NULL, dash_px);
        sprintf(path, "%s/frame_%u_%s.ppm", argv[2], f, names[f]);
        write_ppm(path, screen, GPC_SCREEN_W, GPC_SCREEN_H);
        printf("wrote %s\n", path);
    }

    gpc_track_free(&track);
    free(dash_px);
    gpc_buffer_free(&buf);
    return 0;
}
