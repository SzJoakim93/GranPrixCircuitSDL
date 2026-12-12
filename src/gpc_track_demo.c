/*
 * gpc_track_demo.c - drive along the REAL circuits decoded from GPEGA.EXE.
 *
 *   gpc_track_demo GPEGA.EXE CAR1.PES outdir
 *
 * Writes PPM frames for several circuits/positions plus a top-down plan view
 * of every circuit (the segment centre lines the renderer uses).
 */
#include "gpc_render.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WINDOW 44                   /* segments drawn ahead: ~ the original's 39 strips */

static void write_ppm(const char *path, const gpc_u8 *pix, int w, int h)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (i = 0; i < w * h; i++) fwrite(gpc_ega_palette[pix[i] & 15], 1, 3, f);
    fclose(f);
}

static void plan_view(const GpcTrack *t, const char *path)
{
    enum { W = 300, H = 300 };
    static gpc_u8 pix[W * H];
    double minx = 1e30, maxx = -1e30, minz = 1e30, maxz = -1e30, s;
    int i;

    memset(pix, 0, sizeof(pix));
    for (i = 1; i < t->count; i++) {
        if (t->seg[i].x < minx) minx = t->seg[i].x;
        if (t->seg[i].x > maxx) maxx = t->seg[i].x;
        if (t->seg[i].z < minz) minz = t->seg[i].z;
        if (t->seg[i].z > maxz) maxz = t->seg[i].z;
    }
    s = (W - 20) / ((maxx - minx) > (maxz - minz) ? (maxx - minx) : (maxz - minz));
    for (i = 1; i < t->count; i++) {
        int px = 10 + (int)((t->seg[i].x - minx) * s);
        int py = H - 10 - (int)((t->seg[i].z - minz) * s);
        pix[py * W + px] = (t->seg[i].shakers) ? GPC_C_RED_LT : GPC_C_WHITE;
    }
    write_ppm(path, pix, W, H);
}

int main(int argc, char **argv)
{
    GpcExeData exe;
    GpcBuffer buf;
    GpcArchive arc;
    GpcShapeHeader sh;
    static gpc_u8 screen[GPC_SCREEN_W * GPC_SCREEN_H];
    gpc_u8 *dash_px;
    int dash_i, dw, dh, race;
    static const int races[3] = { 0, 6, 7 };           /* Brazilian, Italian, Japanese */
    static const int where[3] = { 120, 700, 1100 };      /* segment positions */
    int n;

    if (argc != 4) { fprintf(stderr, "usage: %s GPEGA.EXE CAR1.PES outdir\n", argv[0]); return 2; }

    if (gpc_exe_load(argv[1], &exe) != GPC_OK) { fprintf(stderr, "cannot decode %s\n", argv[1]); return 1; }
    if (gpc_load_packed(argv[2], &buf) != GPC_OK || gpc_archive_open(&arc, buf.data, buf.size) != GPC_OK ||
        (dash_i = gpc_archive_find(&arc, "dash")) < 0 ||
        gpc_shape_parse(&sh, gpc_archive_entry_data(&arc, dash_i), gpc_archive_entry_size(&arc, dash_i), 0) != GPC_OK) {
        fprintf(stderr, "cannot load dash from %s\n", argv[2]);
        return 1;
    }
    dw = (int)GPC_SHAPE_WIDTH(&sh);
    dh = (int)GPC_SHAPE_HEIGHT(&sh);
    dash_px = (gpc_u8 *)malloc((size_t)(dw * dh));
    if (!dash_px || gpc_shape_to_indexed(&sh, gpc_archive_entry_data(&arc, dash_i),
                                         gpc_archive_entry_size(&arc, dash_i), dash_px) != GPC_OK) return 1;

    /* plan view of all circuits */
    for (race = 0; race < GPC_RACES; race++) {
        GpcTrack t;
        char path[512];
        if (gpc_track_from_race(&t, &exe, race) != GPC_OK) return 1;
        sprintf(path, "%s/plan_%d_%s.ppm", argv[3], race, exe.race[race].name);
        plan_view(&t, path);
        gpc_track_free(&t);
    }

    /* driving frames */
    for (n = 0; n < 3; n++) {
        int pos;
        for (pos = 0; pos < 3; pos++) {
            GpcTrack t;
            GpcCamera cam;
            GpcCanvas cv;
            char path[512];
            double p = where[n] + pos * 9;

            if (gpc_track_from_race(&t, &exe, races[n]) != GPC_OK) return 1;
            cam = gpc_camera_on_track(&t, p);
            memset(screen, 0, sizeof(screen));
            gpc_canvas_init(&cv, screen, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H);
            gpc_draw_background(&cv, GPC_C_CYAN_LT, GPC_C_GREEN);
            gpc_draw_road_range(&cv, &t, &cam, (int)p - 2, (int)p + WINDOW);
            gpc_blit_indexed(screen, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H,
                             sh.x, sh.y, dw, dh, NULL, dash_px);
            sprintf(path, "%s/drive_%s_%d.ppm", argv[3], exe.race[races[n]].name, (int)p);
            write_ppm(path, screen, GPC_SCREEN_W, GPC_SCREEN_H);
            printf("wrote %s\n", path);
            gpc_track_free(&t);
        }
    }

    free(dash_px);
    gpc_buffer_free(&buf);
    gpc_exe_free(&exe);
    return 0;
}
