#include "../src/gpc_render.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static unsigned word(const gpc_u8 *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static int close_to(double a, double b)
{
    return fabs(a - b) < 1e-8;
}

static int test_curve(int segment)
{
    if (segment >= 9 && segment < 21) return 4;
    if (segment >= 25 && segment < 33) return -8;
    return 0;
}

static int signed_product(int value, int factor, int shift)
{
    long product = (long)(value < 0 ? -value : value) * factor;
    product >>= shift;
    return value < 0 ? -(int)product : (int)product;
}

/* Emulates 1000:FFF3 and 1000:1003E for one drawn slot. */
static double original_center_x(const gpc_u8 *ds, int lateral, int heading,
                                int first_segment, int slot)
{
    int x = lateral, angle = heading, s;
    for (s = 1; s <= slot; s++) {
        int degree, sine;
        angle += test_curve(first_segment + s) * 64;
        if (angle > 0x5800) angle = 0x5800;
        if (angle < -0x5800) angle = -0x5800;
        degree = (int)floor(angle / 256.0);
        sine = degree > 0 ? ds[0x5d52 + degree] : -(int)ds[0x5d52 - degree];
        x += signed_product(sine, (int)word(ds + 0x0500 + 2 * s), 8);
    }
    return 160.0 + signed_product(x, (int)word(ds + 0x0560 +
                                  2 * word(ds + 0x742c + 2 * (slot + 1))), 16);
}

static int build_test_track(GpcTrack *track, int curved)
{
    double heading = 0.0;
    int i;
    if (gpc_track_init(track) != GPC_OK) return 0;
    for (i = 1; i <= 60; i++) {
        if (curved) heading += test_curve(i) * GPC_CURVE_UNIT_RAD;
        if (gpc_track_add_exact(track, heading, 0, 0, 0) != GPC_OK) {
            gpc_track_free(track);
            return 0;
        }
    }
    return 1;
}

static int project_slot(const GpcCamera *cam, const GpcTrack *track, int segment,
                        double *x, double *y)
{
    double p[3], depth;
    p[0] = track->seg[segment].x;
    p[1] = track->seg[segment].y;
    p[2] = track->seg[segment].z;
    return gpc_project_point(cam, p, x, y, &depth);
}

static int test_road_view(const gpc_u8 *ds)
{
    static const int slots[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13,
                                 15, 17, 20, 23, 27, 32 };
    static const int laterals[] = { -300, 0, 450 };
    static const int headings[] = { -0x0800, 0, 0x0a00 };
    GpcTrack track;
    GpcCamera cam;
    double x[3], y[3], cross;
    int i, j, curved;

    for (curved = 0; curved <= 1; curved++) {
        if (!build_test_track(&track, curved)) {
            fprintf(stderr, "cannot build road-view track\n");
            return 1;
        }
        for (j = 0; j < 3; j++) {
            cam = gpc_camera_on_road(&track, 5.0, laterals[j], headings[j]);
            for (i = 0; i < (int)(sizeof(slots) / sizeof(slots[0])); i++) {
                double expected;
                if (!project_slot(&cam, &track, 5 + slots[i], &x[0], &y[0])) {
                    fprintf(stderr, "road point at slot %d was clipped\n", slots[i]);
                    gpc_track_free(&track);
                    return 1;
                }
                expected = curved ? original_center_x(ds, laterals[j], headings[j], 5, slots[i])
                                  : original_center_x(ds, laterals[j], headings[j], -100,
                                                      slots[i]);
                if (fabs(x[0] - expected) > 2.0 ||
                    fabs(y[0] - word(ds + 0x742c + 2 * (slots[i] + 1))) > 0.5) {
                    fprintf(stderr, "road view differs from original at slot %d: %.2f,%.2f vs %.2f\n",
                            slots[i], x[0], y[0], expected);
                    gpc_track_free(&track);
                    return 1;
                }
            }
        }
        gpc_track_free(&track);
    }

    if (!build_test_track(&track, 0)) return 1;
    cam = gpc_camera_on_road(&track, 5.0, 0, 0x0a00);
    if (!project_slot(&cam, &track, 7, &x[0], &y[0]) ||
        !project_slot(&cam, &track, 15, &x[1], &y[1]) ||
        !project_slot(&cam, &track, 35, &x[2], &y[2])) {
        fprintf(stderr, "steered road point was clipped\n");
        gpc_track_free(&track);
        return 1;
    }
    cross = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
    if (fabs(cross) / hypot(x[2] - x[0], y[2] - y[0]) > 0.25 || x[2] < 190.0) {
        fprintf(stderr, "steering bent the straight road instead of moving the horizon\n");
        gpc_track_free(&track);
        return 1;
    }
    gpc_track_free(&track);

    if (!build_test_track(&track, 1)) return 1;
    for (i = 6; i <= 35; i++) {
        int ahead;
        GpcCamera before = gpc_camera_on_road(&track, i - 1e-6, 100, 0x0a00);
        GpcCamera after = gpc_camera_on_road(&track, i + 1e-6, 100, 0x0a00);
        for (ahead = 2; ahead <= 20; ahead += 6) {
            if (!project_slot(&before, &track, i + ahead, &x[0], &y[0]) ||
                !project_slot(&after, &track, i + ahead, &x[1], &y[1]) ||
                fabs(x[1] - x[0]) > 0.001 || fabs(y[1] - y[0]) > 0.001) {
                fprintf(stderr, "curve projection jumps at piece %d: %.3f pixels\n",
                        i, x[1] - x[0]);
                gpc_track_free(&track);
                return 1;
            }
        }
    }
    for (i = 6; i <= 35; i++) {
        /* Fixed absolute heading: the departing piece's direction must not
         * rotate while the car crosses it, however many steps a tick takes. */
        double w = 0x0a00 - gpc_road_turn(&track, i);
        GpcCamera a = gpc_camera_on_road(&track, i + 0.1, 100,
                                         w + gpc_road_turn(&track, i + 0.1));
        GpcCamera b = gpc_camera_on_road(&track, i + 0.9, 100,
                                         w + gpc_road_turn(&track, i + 0.9));
        if (fabs(a.road_sin[1] - b.road_sin[1]) > 1e-9) {
            fprintf(stderr, "road view rotates within piece %d\n", i);
            gpc_track_free(&track);
            return 1;
        }
    }
    gpc_track_free(&track);
    return 0;
}

int main(int argc, char **argv)
{
    GpcExeData exe;
    GpcBuffer file, image;
    GpcCamera cam;
    const gpc_u8 *ds;
    double p[3] = { 0, 0, 0 }, x, y, depth;
    int i, failed = 0;

    memset(&cam, 0, sizeof(cam));
    cam.y = 50;
    if (argc != 2 || gpc_exe_load(argv[1], &exe) != GPC_OK) {
        fprintf(stderr, "expected a readable original GPEGA.EXE\n");
        return 1;
    }
    if (gpc_read_file(argv[1], &file) != GPC_OK) {
        fprintf(stderr, "cannot read original executable\n");
        gpc_exe_free(&exe);
        return 1;
    }
    if (gpc_exepack_unpack(file.data, file.size, &image) != GPC_OK) {
        fprintf(stderr, "cannot unpack original executable\n");
        gpc_buffer_free(&file);
        gpc_exe_free(&exe);
        return 1;
    }
    gpc_buffer_free(&file);
    if ((gpc_u32)exe.ds_paragraph * 16u + 0x747eu > image.size) {
        fprintf(stderr, "projection tables are outside the executable image\n");
        gpc_buffer_free(&image);
        gpc_exe_free(&exe);
        return 1;
    }
    ds = image.data + exe.ds_paragraph * 16;
    for (i = 1; i < 40; i++) {
        unsigned row = word(ds + 0x742c + 2 * (i + 1));
        unsigned width = word(ds + 0x04c0 + 2 * row);
        p[0] = 330;
        p[2] = 120.0 * i;
        if (!gpc_project_point(&cam, p, &x, &y, &depth) ||
            !close_to(x, 160.0 + width) || !close_to(y, row) ||
            !close_to(depth, p[2])) {
            fprintf(stderr, "original projection mismatch at piece %d\n", i);
            failed = 1;
            break;
        }
    }

    p[0] = 0;
    p[2] = 180;
    if (!gpc_project_point(&cam, p, &x, &y, &depth) ||
        !close_to(y, (word(ds + 0x7430) + word(ds + 0x7432)) * 0.5)) {
        fprintf(stderr, "fractional depth interpolation mismatch\n");
        failed = 1;
    }
    p[0] = 330;
    p[2] = 5;
    {
        double near_row = word(ds + 0x742e);
        double next_row = word(ds + 0x7430);
        double expected_row = near_row + (next_row - near_row) * 5.0 / 120.0;
        if (!gpc_project_point(&cam, p, &x, &y, &depth) ||
            !close_to(y, expected_row) ||
            !close_to(x, 160 + 6 * (expected_row - 70))) {
            fprintf(stderr, "near-plane interpolation mismatch\n");
            failed = 1;
        }
    }
    p[0] = 0;
    p[1] = 130;
    p[2] = 240;
    if (!gpc_project_point(&cam, p, &x, &y, &depth) ||
        !close_to(y, word(ds + 0x7432) -
                        130.0 * word(ds + 0x04c0 + 2 * word(ds + 0x7432)) / 330.0)) {
        fprintf(stderr, "object height projection mismatch\n");
        failed = 1;
    }
    p[1] = 0;
    p[2] = 4;
    if (gpc_project_point(&cam, p, &x, &y, &depth)) {
        fprintf(stderr, "point before near plane was not clipped\n");
        failed = 1;
    }
    p[2] = 4681;
    if (gpc_project_point(&cam, p, &x, &y, &depth)) {
        fprintf(stderr, "point beyond far plane was not clipped\n");
        failed = 1;
    }
    cam.x = 80;
    cam.z = 40;
    cam.rot_y = 0.1;
    p[0] = cam.x - 240 * sin(cam.rot_y);
    p[2] = cam.z + 240 * cos(cam.rot_y);
    if (!gpc_project_point(&cam, p, &x, &y, &depth) ||
        !close_to(x, 160) || !close_to(y, word(ds + 0x7432))) {
        fprintf(stderr, "steered camera projection mismatch\n");
        failed = 1;
    }
    {
        GpcTrack track;
        if (gpc_track_init(&track) != GPC_OK) {
            fprintf(stderr, "cannot initialize test track\n");
            failed = 1;
        } else {
            for (i = 0; i < 4; i++) {
                if (gpc_track_add_exact(&track, 0, 0, 0, 0) != GPC_OK) {
                    fprintf(stderr, "cannot extend test track\n");
                    failed = 1;
                    break;
                }
            }
            if (i == 4) {
                cam = gpc_camera_on_track(&track, 1.5);
                p[0] = track.seg[3].x;
                p[1] = track.seg[3].y;
                p[2] = track.seg[3].z;
                if (!gpc_project_point(&cam, p, &x, &y, &depth) ||
                    !close_to(x, 160) ||
                    !close_to(y, (word(ds + 0x7430) + word(ds + 0x7432)) * 0.5)) {
                    fprintf(stderr, "track camera projection mismatch\n");
                    failed = 1;
                }
            }
            gpc_track_free(&track);
        }
    }
    {
        gpc_u8 pixels[GPC_SCREEN_W * GPC_SCREEN_H];
        GpcCanvas canvas;
        GpcCamera straight;
        double a[3] = { -100, 0, 0 }, b[3] = { 100, 0, 0 };
        double c[3] = { 100, 0, 240 }, d[3] = { -100, 0, 240 };

        memset(&straight, 0, sizeof(straight));
        straight.y = 50;
        memset(pixels, 0, sizeof(pixels));
        gpc_canvas_init(&canvas, pixels, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H);
        gpc_draw_world_quad(&canvas, &straight, a, b, c, d, GPC_C_WHITE);
        if (pixels[107 * GPC_SCREEN_W + 160] != GPC_C_WHITE) {
            fprintf(stderr, "near-clipped road quad was not rendered\n");
            failed = 1;
        }
        memset(pixels, 0, sizeof(pixels));
        a[2] = b[2] = 4560;
        c[2] = d[2] = 4800;
        gpc_draw_world_quad(&canvas, &straight, a, b, c, d, GPC_C_WHITE);
        if (pixels[72 * GPC_SCREEN_W + 160] != GPC_C_WHITE) {
            fprintf(stderr, "far-clipped road quad was not rendered\n");
            failed = 1;
        }
        memset(pixels, 0, sizeof(pixels));
        a[2] = b[2] = 4800;
        c[2] = d[2] = 4920;
        gpc_draw_world_quad(&canvas, &straight, a, b, c, d, GPC_C_WHITE);
        for (i = 0; i < (int)sizeof(pixels); i++) {
            if (pixels[i]) {
                fprintf(stderr, "quad beyond far plane was not clipped\n");
                failed = 1;
                break;
            }
        }
    }
    if (failed == 0) failed = test_road_view(ds);
    gpc_buffer_free(&image);
    gpc_exe_free(&exe);
    if (!failed) puts("original road projection, steering, curves and clipping verified");
    return failed;
}
