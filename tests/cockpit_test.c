#include "../src/gpc_cockpit.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static gpc_u8 frame[GPC_SCREEN_W * GPC_SCREEN_H];
static gpc_u8 other[sizeof(frame)];
static gpc_u8 rear[GPC_SCREEN_W * GPC_VIEW_H];

static int fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    return 1;
}

int main(int argc, char **argv)
{
    GpcCockpit cockpit;
    GpcCanvas canvas;
    GpcCar car;
    GpcPhysTables tables;
    GpcExeData exe;
    GpcTrack track, reversed;
    int i, x, y;

    if (argc != 4) return fail("usage: cockpit_test CAR1.PES XTRACKA.PES GPEGA.EXE");
    if (gpc_exe_load(argv[3], &exe) != GPC_OK) return fail("cannot load original graphics tables");
    if (gpc_cockpit_load(&cockpit, argv[1], argv[2]) != GPC_OK) return 1;
    memset(&tables, 0, sizeof(tables));
    tables.health_max = 960;
    tables.rpm_max = 12000;
    gpc_car_reset(&car, &tables, 3, 1);
    gpc_canvas_init(&canvas, frame, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H);
    for (i = 0; i < 8; i++) {
        int width = 0, j;
        gpc_cockpit_background(&cockpit, &canvas, i, 0);
        memcpy(other, frame, sizeof(frame));
        gpc_cockpit_background(&cockpit, &canvas, i, 360.0 * 256.0);
        if (memcmp(frame, other, sizeof(frame))) return fail("scenery does not wrap at 360 degrees");
        for (j = 0; j < 4; j++)
            width += (int)GPC_SHAPE_WIDTH(&cockpit.scenery[i][j].shape);
        gpc_cockpit_background(&cockpit, &canvas, i, 360.0 * 256 * 8.5 / width);
        for (y = 0; y < GPC_HORIZON_Y; y++)
            for (x = 8; x < GPC_SCREEN_W; x++)
                if (frame[y * GPC_SCREEN_W + x] != other[y * GPC_SCREEN_W + x - 8])
                    return fail("scenery pans in the wrong direction or at the wrong scale");
        gpc_cockpit_background(&cockpit, &canvas, i, 90.0 * 256.0);
        if (!memcmp(frame, other, GPC_SCREEN_W * GPC_HORIZON_Y))
            return fail("steering does not pan scenery");
        for (x = 0; x < GPC_SCREEN_W; x++)
            if (frame[GPC_HORIZON_Y * GPC_SCREEN_W + x] != GPC_C_GREEN)
                return fail("scenery extends below horizon");
    }
    for (y = 0; y < GPC_VIEW_H; y++)
        for (x = 0; x < GPC_SCREEN_W; x++)
            rear[y * GPC_SCREEN_W + x] = y < GPC_HORIZON_Y ?
                GPC_C_CYAN_LT : (x < 160 ? GPC_C_RED : GPC_C_GREEN);
    gpc_cockpit_draw(&cockpit, frame, rear, &car, &tables, &exe);
    memcpy(other, frame, sizeof(frame));
    for (i = 0; i < 2; i++) {
        GpcMirror *m = &cockpit.mirror[i];
        for (y = 0; y < 32; y++)
            for (x = 0; x < GPC_SCREEN_W; x++) {
                int sy = 40 + (y + cockpit.dash.shape.y - m->y) *
                               (GPC_VIEW_H - 40) / m->h;
                if (m->aperture[y * GPC_SCREEN_W + x] &&
                    frame[(y + cockpit.dash.shape.y) * GPC_SCREEN_W + x] !=
                    (sy < GPC_HORIZON_Y ? GPC_C_CYAN_LT : (i ? GPC_C_RED : GPC_C_GREEN)))
                    return fail("mirror does not reflect the rear view");
            }
    }
    if (frame[GPC_VIEW_H * GPC_SCREEN_W] != cockpit.dash.pixels[0])
        return fail("mirror overwrote its frame");
    car.speed = 100 * 256;
    gpc_cockpit_draw(&cockpit, frame, rear, &car, &tables, &exe);
    if (!memcmp(frame + 115 * GPC_SCREEN_W + 104,
                other + 115 * GPC_SCREEN_W + 104, 3))
        return fail("speedometer did not change");
    car.lap_number = 2;
    car.lap_ticks = 12;
    car.last_lap_ticks = 658;
    gpc_cockpit_draw(&cockpit, frame, rear, &car, &tables, &exe);
    if (!memcmp(frame + 10 * GPC_SCREEN_W + 34, other + 10 * GPC_SCREEN_W + 34, 24) ||
        !memcmp(frame + 18 * GPC_SCREEN_W + 34, other + 18 * GPC_SCREEN_W + 34, 28) ||
        !memcmp(frame + 26 * GPC_SCREEN_W + 34, other + 26 * GPC_SCREEN_W + 34, 28))
        return fail("lap number, current time or previous time was not drawn");
    memcpy(other, frame, sizeof(frame));
    car.health = 0;
    car.state = GPC_ST_CRASH;
    gpc_cockpit_draw(&cockpit, frame, rear, &car, &tables, &exe);
    if (!memcmp(frame + 114 * GPC_SCREEN_W + 136,
                other + 114 * GPC_SCREEN_W + 136, 80))
        return fail("damage indicator did not change");
    if (frame[24 * GPC_SCREEN_W + 130] != GPC_C_RED_LT ||
        frame[66 * GPC_SCREEN_W + 283] != GPC_C_WHITE ||
        (other[24 * GPC_SCREEN_W + 130] == GPC_C_RED_LT &&
         other[66 * GPC_SCREEN_W + 283] == GPC_C_WHITE))
        return fail("totaled car did not show the damage graphic");
    car.wheel = 0xE80;
    gpc_cockpit_tick(&cockpit, &car);
    if (cockpit.wheel_frame != 1) return fail("wheel skipped its intermediate frame");
    gpc_cockpit_tick(&cockpit, &car);
    if (cockpit.wheel_frame != 2) return fail("wheel failed to reach left frame");
    car.wheel = -0xE80;
    for (i = 0; i < 4; i++) gpc_cockpit_tick(&cockpit, &car);
    if (cockpit.wheel_frame != -2) return fail("wheel failed to animate right");

    if (gpc_track_init(&track) != GPC_OK) return fail("cannot allocate track");
    for (i = 0; i < 80; i++)
        if (gpc_track_add_exact(&track, (i < 40 ? i : 80 - i) * GPC_CURVE_UNIT_RAD,
                                0, i % 2, 0) != GPC_OK)
            return fail("cannot build test track");
    if (gpc_track_reverse(&reversed, &track) != GPC_OK) return fail("cannot reverse track");
    for (i = 0; i < 80; i++) {
        double forward = track.seg[80 - i].heading - track.seg[79 - i].heading;
        double back = reversed.seg[i + 1].heading - reversed.seg[i].heading;
        if (fabs(forward + back) > 1e-9 ||
            reversed.seg[i + 1].shakers != track.seg[80 - i].shakers)
            return fail("rear track does not follow pieces behind the camera");
    }
    gpc_track_free(&track);
    gpc_track_free(&reversed);
    gpc_cockpit_free(&cockpit);
    gpc_exe_free(&exe);
    puts("scenery, cockpit animation, instruments and rear-view regressions verified");
    return 0;
}
