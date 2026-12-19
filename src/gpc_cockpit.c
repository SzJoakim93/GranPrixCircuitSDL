#include "gpc_cockpit.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int sprite_load(GpcCockpitSprite *s, const GpcArchive *a, const char *name)
{
    int i = gpc_archive_find(a, name), rc;
    const gpc_u8 *data;
    gpc_u32 size;

    if (i < 0) return i;
    data = gpc_archive_entry_data(a, i);
    size = gpc_archive_entry_size(a, i);
    rc = gpc_shape_parse(&s->shape, data, size, 0);
    if (rc != GPC_OK) return rc;
    if (GPC_SHAPE_WIDTH(&s->shape) == 0 || GPC_SHAPE_HEIGHT(&s->shape) == 0)
        return GPC_ERR_BADFORMAT;
    s->pixels = (gpc_u8 *)malloc(GPC_SHAPE_WIDTH(&s->shape) *
                                GPC_SHAPE_HEIGHT(&s->shape));
    if (!s->pixels) return GPC_ERR_NOMEM;
    return gpc_shape_to_indexed(&s->shape, data, size, s->pixels);
}

static int archive_load(GpcBuffer *b, GpcArchive *a, const char *path)
{
    int rc = gpc_load_packed(path, b);
    if (rc == GPC_OK) rc = gpc_archive_open(a, b->data, b->size);
    return rc;
}

static int pair_matches(const GpcCockpitSprite *s, const GpcCockpitSprite *mask)
{
    return GPC_SHAPE_WIDTH(&s->shape) == GPC_SHAPE_WIDTH(&mask->shape) &&
           GPC_SHAPE_HEIGHT(&s->shape) == GPC_SHAPE_HEIGHT(&mask->shape);
}

static int mirror_init(GpcMirror *m, const GpcCockpitSprite *dash, int seed_x)
{
    int queue[GPC_SCREEN_W * 32], head = 0, tail = 0, x, y;
    int width = (int)GPC_SHAPE_WIDTH(&dash->shape);
    int height = (int)GPC_SHAPE_HEIGHT(&dash->shape);
    int min_x = seed_x, max_x = seed_x, min_y = 12, max_y = 12;

    if (width != GPC_SCREEN_W || height < 32 ||
        dash->pixels[12 * width + seed_x] != GPC_C_BLACK)
        return GPC_ERR_BADFORMAT;
    queue[tail++] = 12 * width + seed_x;
    m->aperture[queue[0]] = 1;
    while (head < tail) {
        int p = queue[head++], d;
        static const int dx[4] = { -1, 1, 0, 0 };
        static const int dy[4] = { 0, 0, -1, 1 };
        x = p % width;
        y = p / width;
        if (x < min_x) min_x = x;
        if (x > max_x) max_x = x;
        if (y < min_y) min_y = y;
        if (y > max_y) max_y = y;
        for (d = 0; d < 4; d++) {
            int nx = x + dx[d], ny = y + dy[d], next = ny * width + nx;
            if (nx < 0 || nx >= width || ny < 0 || ny >= 32) continue;
            if (!m->aperture[next] && dash->pixels[next] == GPC_C_BLACK) {
                m->aperture[next] = 1;
                queue[tail++] = next;
            }
        }
    }
    /* A missing/changed mirror border must not overwrite the dashboard. */
    if (min_x == 0 || max_x == width - 1 || min_y == 0 || max_y == 31 ||
        max_x - min_x < 16 || max_x - min_x > 112)
        return GPC_ERR_BADFORMAT;
    m->x = min_x + dash->shape.x;
    m->y = min_y + dash->shape.y;
    m->w = max_x - min_x + 1;
    m->h = max_y - min_y + 1;
    return GPC_OK;
}

void gpc_cockpit_free(GpcCockpit *c)
{
    int i, j;
    free(c->dash.pixels);
    free(c->inst.pixels);
    free(c->bend.pixels);
    free(c->bend_mask.pixels);
    free(c->dot.pixels);
    free(c->dot_mask.pixels);
    free(c->damage.pixels);
    free(c->damage_mask.pixels);
    for (i = 0; i < 4; i++) {
        free(c->wheel[i].pixels);
        free(c->hands[i].pixels);
        free(c->hand_mask[i].pixels);
    }
    for (i = 0; i < 8; i++)
        for (j = 0; j < 4; j++) free(c->scenery[i][j].pixels);
    memset(c, 0, sizeof(*c));
}

int gpc_cockpit_load(GpcCockpit *c, const char *car_path, const char *shared_path)
{
    static const char *wheel[] = { "whr2", "whr1", "whl1", "whl2" };
    static const char *hands[] = { "inr2", "inr1", "inl1", "inl2" };
    static const char *masks[] = { "INR2", "INR1", "INL1", "INL2" };
    static const char *circuits[] = { "BRAZILIA", "MONACO", "CANADIAN", "DETROIT",
                                      "BRITISH", "GERMAN", "ITALIAN", "JAPANESE" };
    static const char *scenes[] = { "scen", "sce2", "sce3", "sce4" };
    GpcBuffer b = { 0 };
    GpcArchive a;
    char path[1024];
    const char *sep = strrchr(car_path, '\\'), *slash = strrchr(car_path, '/');
    size_t prefix;
    int rc, i, j;
    const char *source = car_path, *entry = "archive";

    if (slash && (!sep || slash > sep)) sep = slash;
    prefix = sep ? (size_t)(sep - car_path + 1) : 0;
    memset(c, 0, sizeof(*c));
#define LOAD(dst, name) do { entry = (name); rc = sprite_load(&(dst), &a, entry); \
                            if (rc != GPC_OK) goto fail; } while (0)
    rc = archive_load(&b, &a, source);
    if (rc != GPC_OK) goto fail;
    LOAD(c->dash, "dash");
    LOAD(c->inst, "inst");
    LOAD(c->bend, "bend");
    LOAD(c->bend_mask, "BEND");
    if (!pair_matches(&c->bend, &c->bend_mask) ||
        c->dash.shape.x != 0 || c->dash.shape.y != GPC_VIEW_H ||
        GPC_SHAPE_HEIGHT(&c->dash.shape) != GPC_SCREEN_H - GPC_VIEW_H) {
        rc = GPC_ERR_BADFORMAT;
        goto fail;
    }
    rc = mirror_init(&c->mirror[0], &c->dash, 32);
    if (rc == GPC_OK) rc = mirror_init(&c->mirror[1], &c->dash, 288);
    entry = "mirror apertures";
    if (rc != GPC_OK) goto fail;
    gpc_buffer_free(&b);
    source = shared_path;
    entry = "archive";
    rc = archive_load(&b, &a, source);
    if (rc != GPC_OK) goto fail;
    for (i = 0; i < 4; i++) {
        LOAD(c->wheel[i], wheel[i]);
        LOAD(c->hands[i], hands[i]);
        LOAD(c->hand_mask[i], masks[i]);
        if (!pair_matches(&c->hands[i], &c->hand_mask[i])) {
            rc = GPC_ERR_BADFORMAT;
            goto fail;
        }
    }
    LOAD(c->dot, "dot");
    LOAD(c->dot_mask, "dota");
    LOAD(c->damage, "dam_");
    LOAD(c->damage_mask, "damM");
    if (!pair_matches(&c->dot, &c->dot_mask) ||
        !pair_matches(&c->damage, &c->damage_mask) ||
        GPC_SHAPE_WIDTH(&c->damage.shape) != 80 ||
        GPC_SHAPE_HEIGHT(&c->damage.shape) != 7) {
        rc = GPC_ERR_BADFORMAT;
        goto fail;
    }
    gpc_buffer_free(&b);
    for (i = 0; i < 8; i++) {
        int n = snprintf(path, sizeof(path), "%.*s%s.PES", (int)prefix,
                          car_path, circuits[i]);
        source = path;
        entry = "archive";
        if (n < 0 || (size_t)n >= sizeof(path)) { rc = GPC_ERR_BADFORMAT; goto fail; }
        rc = archive_load(&b, &a, source);
        if (rc != GPC_OK) goto fail;
        for (j = 0; j < 4; j++) LOAD(c->scenery[i][j], scenes[j]);
        gpc_buffer_free(&b);
    }
#undef LOAD
    return GPC_OK;
fail:
    fprintf(stderr, "cannot load cockpit sprite %s from %s (error %d)\n",
            entry, source, rc);
    gpc_buffer_free(&b);
    gpc_cockpit_free(c);
    return rc;
}

void gpc_cockpit_tick(GpcCockpit *c, const GpcCar *car)
{
    int target;
    /* 585B: wheel state is -2..2, animated one frame toward its target. */
    if (car->wheel < -0x700) target = -2;
    else if (car->wheel < -0x200) target = -1;
    else if (car->wheel >= 0x800) target = 2;
    else if (car->wheel >= 0x300) target = 1;
    else target = 0;
    if (c->wheel_frame < target) c->wheel_frame++;
    if (c->wheel_frame > target) c->wheel_frame--;
}

void gpc_cockpit_background(const GpcCockpit *c, GpcCanvas *canvas, int race,
                            double heading)
{
    int width = 0, i, x, y, offset;
    gpc_draw_background(canvas, GPC_C_CYAN_LT, GPC_C_GREEN);
    for (i = 0; i < 4; i++) width += (int)GPC_SHAPE_WIDTH(&c->scenery[race][i].shape);
    offset = (int)floor(fmod(heading / (256.0 * 360.0), 1.0) * width);
    for (x = canvas->clip_x0; x < canvas->clip_x1; x++) {
        int u = ((x - offset) % width + width) % width;
        const GpcCockpitSprite *s = &c->scenery[race][0];
        for (i = 0; i < 4; i++) {
            s = &c->scenery[race][i];
            if (u < (int)GPC_SHAPE_WIDTH(&s->shape)) break;
            u -= (int)GPC_SHAPE_WIDTH(&s->shape);
        }
        for (y = 0; y < (int)GPC_SHAPE_HEIGHT(&s->shape); y++) {
            int row = GPC_HORIZON_Y - (int)GPC_SHAPE_HEIGHT(&s->shape) + y;
            if (row >= canvas->clip_y0 && row < canvas->clip_y1)
                canvas->pix[row * canvas->pitch + x] =
                    s->pixels[y * GPC_SHAPE_WIDTH(&s->shape) + u];
        }
    }
}

static void sprite_draw(gpc_u8 *frame, const GpcCockpitSprite *s,
                         const GpcCockpitSprite *mask, int x, int y)
{
    gpc_blit_indexed(frame, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H, x, y,
                     (int)GPC_SHAPE_WIDTH(&s->shape), (int)GPC_SHAPE_HEIGHT(&s->shape),
                     mask ? mask->pixels : NULL, s->pixels);
}

static void text(gpc_u8 *frame, int x, int y, const char *label, gpc_u8 color)
{
    static const char characters[] = "0123456789:/.-ADEFHILMNOPRST";
    static const gpc_u8 font[][5] = {
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
        {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1}, {7,5,7,5,7}, {7,5,7,1,7},
        {0,2,0,2,0}, {1,1,2,4,4}, {0,0,0,0,2}, {0,0,7,0,0},
        {2,5,7,5,5}, {6,5,5,5,6}, {7,4,6,4,7}, {7,4,6,4,4}, {5,5,7,5,5},
        {7,2,2,2,7}, {4,4,4,4,7}, {5,7,7,5,5}, {5,7,7,7,5}, {7,5,5,5,7},
        {6,5,6,4,4}, {6,5,6,5,5}, {7,4,7,1,7}, {7,2,2,2,2}
    };
    for (; *label; label++, x += 4) {
        const char *glyph = strchr(characters, *label);
        int row, col;
        if (!glyph) continue;
        for (row = 0; row < 5; row++)
            for (col = 0; col < 3; col++)
                if (font[glyph - characters][row] & (4 >> col))
                    frame[(y + row) * GPC_SCREEN_W + x + col] = color;
    }
}

static void line(gpc_u8 *frame, int x0, int y0, int x1, int y1, gpc_u8 color)
{
    int dx = abs(x1 - x0), dy = -abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
    for (;;) {
        int e;
        if (x0 >= 0 && x0 < GPC_SCREEN_W && y0 >= 0 && y0 < GPC_SCREEN_H)
            frame[y0 * GPC_SCREEN_W + x0] = color;
        if (x0 == x1 && y0 == y1) break;
        e = 2 * err;
        if (e >= dy) { err += dy; x0 += sx; }
        if (e <= dx) { err += dx; y0 += sy; }
    }
}

static void panel(gpc_u8 *frame, int x, int y, int w, int h, gpc_u8 accent)
{
    int row;
    memset(frame + y * GPC_SCREEN_W + x, accent, w);
    for (row = y + 1; row < y + h; row++)
        memset(frame + row * GPC_SCREEN_W + x, GPC_C_BLACK, w);
}

static void lap_time(char time[16], unsigned ticks)
{
    unsigned seconds = ticks / GPC_PHYS_HZ;
    unsigned tenths = ticks % GPC_PHYS_HZ * 10 / GPC_PHYS_HZ;
    snprintf(time, 16, "%02u:%02u.%u", seconds / 60, seconds % 60, tenths);
}

static void draw_lap_panel(gpc_u8 *frame, const GpcCar *car)
{
    char value[24];
    int lap = car->state == GPC_ST_FINISHED ? car->laps_total : car->lap_number;
    panel(frame, 8, 6, 86, 27, GPC_C_CYAN_LT);
    text(frame, 12, 10, "LAP", GPC_C_CYAN_LT);
    snprintf(value, sizeof(value), "%d/%d", lap, car->laps_total);
    text(frame, 34, 10, value, GPC_C_WHITE);

    text(frame, 12, 18, "TIME", GPC_C_CYAN_LT);
    lap_time(value, car->lap_ticks);
    text(frame, 34, 18, value, GPC_C_WHITE);

    if (car->state == GPC_ST_FINISHED) {
        text(frame, 12, 26, "FINISHED", GPC_C_CYAN_LT);
    } else {
        text(frame, 12, 26, "LAST", GPC_C_CYAN_LT);
        if (car->last_lap_ticks) lap_time(value, car->last_lap_ticks);
        else strcpy(value, "--:--.-");
        text(frame, 34, 26, value, GPC_C_WHITE);
    }
}

void gpc_cockpit_draw(const GpcCockpit *c, gpc_u8 *frame, const gpc_u8 *rear,
                      const GpcCar *car, const GpcPhysTables *tables,
                      const GpcExeData *exe)
{
    int i, x, y, speed = gpc_car_speed_display(car), damage, rpm = car->rpm;
    int dot_index = abs(car->wheel) / 64, needle;
    char speed_text[4];
    sprite_draw(frame, &c->dash, NULL, c->dash.shape.x, c->dash.shape.y);
    for (i = 0; i < 2; i++) {
        const GpcMirror *m = &c->mirror[i];
        for (y = 0; y < m->h; y++)
            for (x = 0; x < m->w; x++) {
                int dx = m->x + x, dy = m->y + y;
                int p = (dy - c->dash.shape.y) * GPC_SCREEN_W + dx - c->dash.shape.x;
                int sx = 319 - (i * 160 + x * 160 / m->w);
                int sy = 40 + y * (GPC_VIEW_H - 40) / m->h;
                if (c->mirror[i].aperture[p])
                    frame[dy * GPC_SCREEN_W + dx] = rear[sy * GPC_SCREEN_W + sx];
            }
    }
    snprintf(speed_text, sizeof(speed_text), "%03u", (unsigned)speed & 255u);
    text(frame, 104, 115, speed_text, GPC_C_RED_LT);
    if (c->wheel_frame) {
        int w = c->wheel_frame < 0 ? c->wheel_frame + 2 : c->wheel_frame + 1;
        const GpcCockpitSprite *s = &c->wheel[w];
        sprite_draw(frame, s, NULL, s->shape.x, s->shape.y);
    }
    /* 5983: restore the dial over the wheel frame, then draw needle/hands. */
    sprite_draw(frame, &c->inst, NULL, c->inst.shape.x, c->inst.shape.y);
    if (rpm > tables->rpm_max) rpm = tables->rpm_max;
    if (rpm < 0) rpm = 0;
    i = rpm / 64;
    if (i >= GPC_RPM_NEEDLE_POINTS) i = GPC_RPM_NEEDLE_POINTS - 1;
    needle = exe->rpm_needle[i];
    line(frame, 160, 161, needle & 255, needle >> 8, GPC_C_WHITE);
    if (c->wheel_frame) {
        int w = c->wheel_frame < 0 ? c->wheel_frame + 2 : c->wheel_frame + 1;
        const GpcCockpitSprite *s = &c->hands[w];
        /* Hand frames are positioned relative to the 64x51 instrument sprite. */
        sprite_draw(frame, s, &c->hand_mask[w],
                     c->inst.shape.x + s->shape.x, c->inst.shape.y + s->shape.y);
    }
    if (dot_index >= GPC_WHEEL_DOT_POINTS) dot_index = GPC_WHEEL_DOT_POINTS - 1;
    sprite_draw(frame, &c->dot, &c->dot_mask,
                 exe->wheel_center_x + (car->wheel < 0 ? 1 : -1) *
                    exe->wheel_dot_x[dot_index] - c->dot.shape.unk4,
                 exe->wheel_center_y - exe->wheel_dot_y[dot_index] - c->dot.shape.unk6);
    damage = tables->health_max > 0 ?
        (tables->health_max - car->health) * 80 / tables->health_max : 80;
    if (damage < 0) damage = 0;
    if (damage > 80) damage = 80;
    /* 5A3A: damage bar at (136,114), cropped to the lost-health portion. */
    for (y = 0; y < (int)GPC_SHAPE_HEIGHT(&c->damage.shape); y++)
        for (x = 0; x < damage; x++) {
            int p = y * (int)GPC_SHAPE_WIDTH(&c->damage.shape) + x;
            int dst = (114 + y) * GPC_SCREEN_W + 136 + x;
            frame[dst] = (frame[dst] & c->damage_mask.pixels[p]) | c->damage.pixels[p];
        }
    draw_lap_panel(frame, car);
    if (gpc_car_totaled(car))
    {
        sprite_draw(frame, &c->bend, &c->bend_mask, c->bend.shape.x, c->bend.shape.y);
    }
}
