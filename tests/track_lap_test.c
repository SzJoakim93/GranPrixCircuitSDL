#include "../src/gpc_render.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int test_road_markings(void)
{
    GpcTrack track;
    GpcCanvas canvas;
    GpcCamera camera;
    gpc_u8 pixels[GPC_SCREEN_W * GPC_SCREEN_H];
    int i;

    if (gpc_track_init(&track) != GPC_OK) return 1;
    for (i = 0; i < 16; i++) {
        if (gpc_track_add_exact(&track, 0.0, 0.0, 0, 0) != GPC_OK) {
            gpc_track_free(&track);
            return 1;
        }
    }
    camera = gpc_camera_on_track(&track, 1.0);
    for (i = 4; i <= 11; i++) {
        double point[3], sx, sy, depth;
        int x, y, expected = (i & 4) ? GPC_C_DKGRAY : GPC_C_WHITE;
        point[0] = 0.0;
        point[1] = 0.0;
        point[2] = (track.seg[i - 1].z + track.seg[i].z) * 0.5;
        memset(pixels, 0, sizeof(pixels));
        gpc_canvas_init(&canvas, pixels, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H);
        gpc_draw_road_range(&canvas, &track, &camera, i, i);
        if (!gpc_project_point(&camera, point, &sx, &sy, &depth)) {
            gpc_track_free(&track);
            return 1;
        }
        x = (int)floor(sx);
        y = (int)floor(sy);
        if (x < 0 || x >= GPC_SCREEN_W || y < 0 || y >= GPC_VIEW_H ||
            pixels[y * GPC_SCREEN_W + x] != expected) {
            fprintf(stderr, "incorrect road marking at segment %d\n", i);
            gpc_track_free(&track);
            return 1;
        }
    }
    gpc_track_free(&track);
    return 0;
}

int main(void)
{
    GpcExeData data;
    GpcTrack track;
    gpc_u8 indices[24];

    memset(&data, 0, sizeof(data));
    memset(indices, 0, sizeof(indices));
    data.race[0].length = sizeof(indices);
    data.race[0].index = indices;
    data.piece[1].curve = 2;
    data.piece[2].curve = -1;
    indices[0] = 1;
    indices[GPC_TRACK_START] = 2;

    if (gpc_track_net_turn(&data, 0) != 1) {
        fprintf(stderr, "net turn did not include the entire lap\n");
        return 1;
    }
    if (gpc_track_from_race(&track, &data, 0) != GPC_OK) {
        fprintf(stderr, "could not build track\n");
        return 1;
    }
    if (track.count != (int)sizeof(indices) + 1 ||
        fabs(track.seg[1].heading + GPC_CURVE_UNIT_RAD) > 1e-10 ||
        fabs(track.seg[track.count - 1].heading - GPC_CURVE_UNIT_RAD) > 1e-10) {
        fprintf(stderr, "track did not wrap from the start through a complete lap\n");
        gpc_track_free(&track);
        return 1;
    }
    gpc_track_free(&track);
    return test_road_markings();
}
