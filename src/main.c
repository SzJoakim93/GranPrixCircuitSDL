/*
 * Grand Prix Circuit SDL action base.
 *
 * The car is driven by the physics recovered from GPEGA.EXE (gpc_physics.c):
 * a fixed 10 Hz game tick, automatic gearbox by default.
 *
 * Controls: Up/W accelerate, Down/S brake, Left/Right (A/D) steer,
 * Space/X shift up, Enter/Z shift down (manual gearbox), G toggles the
 * automatic gearbox, B moves the distance boards to the other side of the
 * road, R restarts, 1-8 select a circuit, Esc quits.
 *
 * Track objects (gpc_objects.c): the 150/100/50 distance boards, the FINISH
 * gantry at the timing line and the chequered band after it.  The board
 * sprites come from XTRACKA.PES; without it the game runs without boards.
 */
#include "gpc_render.h"
#include "gpc_physics.h"
#include "gpc_objects.h"

#include <SDL/SDL.h>

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DRAW_AHEAD 46
#define RACE_LAPS 3
#define WINDOW_SCALE 2

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static const char *choose_path(const char *arg, const char *from_root,
                              const char *from_bin, const char *bare)
{
    if (arg) return arg;
    if (file_exists(from_root)) return from_root;
    if (file_exists(from_bin)) return from_bin;
    if (file_exists(bare)) return bare;
    return from_root;
}

static char *read_text_file(const char *path, size_t *length)
{
    FILE *f = fopen(path, "rb");
    long size;
    char *text;

    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    text = (char *)malloc((size_t)size + 1);
    if (!text) {
        fclose(f);
        return NULL;
    }
    if (size && fread(text, 1, (size_t)size, f) != (size_t)size) {
        free(text);
        fclose(f);
        return NULL;
    }
    fclose(f);
    text[size] = '\0';
    *length = (size_t)size;
    return text;
}

static const char *field_value(const char *object, const char *end, const char *key)
{
    char name[32];
    const char *p;
    int n = snprintf(name, sizeof(name), "\"%s\"", key);

    if (n < 0 || (size_t)n >= sizeof(name)) return NULL;
    p = object;
    while ((p = strstr(p, name)) != NULL && p < end) {
        const char *q = p + strlen(name);
        while (q < end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
        if (q < end && *q == ':') return q + 1;
        p += strlen(name);
    }
    return NULL;
}

static int integer_field(const char *object, const char *end,
                         const char *key, int *value)
{
    const char *p = field_value(object, end, key);
    char *tail;
    long v;

    if (!p) return 0;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    v = strtol(p, &tail, 10);
    if (tail == p || tail > end || v < INT_MIN || v > INT_MAX) return 0;
    *value = (int)v;
    return 1;
}

static int string_field(const char *object, const char *end, const char *key,
                        char *value, size_t capacity)
{
    const char *p = field_value(object, end, key);
    const char *close;
    size_t n;

    if (!p) return 0;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    if (p >= end || *p != '"') return 0;
    close = ++p;
    while (close < end && *close != '"') {
        if (*close == '\\') return 0;
        close++;
    }
    if (close >= end) return 0;
    n = (size_t)(close - p);
    if (n == 0 || n >= capacity) return 0;
    memcpy(value, p, n);
    value[n] = '\0';
    return 1;
}

static int integer_array(const char *p, const char *end, int *values,
                         int capacity, int *count)
{
    int n = 0;

    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    if (p >= end || *p++ != '[') return 0;
    for (;;) {
        char *tail;
        long v;

        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' ||
                           *p == '\n' || *p == ',')) p++;
        if (p >= end) return 0;
        if (*p == ']') {
            *count = n;
            return 1;
        }
        v = strtol(p, &tail, 10);
        if (tail == p || tail > end || n >= capacity || v < INT_MIN || v > INT_MAX)
            return 0;
        values[n++] = (int)v;
        p = tail;
    }
}

/* Read the compact schema emitted by gpc_tracks --json. */
static int load_tracks_json(const char *path, GpcExeData *data)
{
    size_t length;
    char *json = read_text_file(path, &length);
    const char *end, *p;
    int piece_count = 0, race_count = 0;
    int rc = GPC_ERR_BADFORMAT;

    memset(data, 0, sizeof(*data));
    if (!json) return GPC_ERR_IO;
    end = json + length;
    p = field_value(json, end, "pieces");
    if (!p) goto done;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    if (p >= end || *p++ != '[') goto done;
    while (p < end) {
        const char *object_end;
        int curve, type, flags;

        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' ||
                           *p == '\n' || *p == ',')) p++;
        if (p < end && *p == ']') break;
        if (p >= end || *p != '{' || piece_count >= GPC_PIECES) goto done;
        object_end = strchr(p, '}');
        if (!object_end || object_end >= end ||
            !integer_field(p, object_end, "curve", &curve) ||
            !integer_field(p, object_end, "type", &type) ||
            !integer_field(p, object_end, "flags", &flags) ||
            curve < -128 || curve > 127 || type < 0 || type > 255 ||
            flags < 0 || flags > 255) goto done;
        data->piece[piece_count].curve = curve;
        data->piece[piece_count].type = (gpc_u8)type;
        data->piece[piece_count].flags = (gpc_u8)flags;
        piece_count++;
        p = object_end + 1;
    }
    if (piece_count != GPC_PIECES) goto done;

    p = field_value(json, end, "tracks");
    if (!p) goto done;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    if (p >= end || *p++ != '[') goto done;
    while (p < end) {
        const char *object_end, *index_value;
        int indices[8192];
        int count, i;
        GpcRaceTrack *race;

        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' ||
                           *p == '\n' || *p == ',')) p++;
        if (p < end && *p == ']') break;
        if (p >= end || *p != '{' || race_count >= GPC_RACES) goto done;
        object_end = strchr(p, '}');
        if (!object_end || object_end >= end) goto done;
        race = &data->race[race_count];
        if (!string_field(p, object_end, "name", race->name, sizeof(race->name)))
            goto done;
        index_value = field_value(p, object_end, "index");
        if (!index_value ||
            !integer_array(index_value, object_end, indices,
                          (int)(sizeof(indices) / sizeof(indices[0])), &count) ||
            count <= GPC_TRACK_START) goto done;
        race->index = (gpc_u8 *)malloc((size_t)count);
        if (!race->index) {
            rc = GPC_ERR_NOMEM;
            goto done;
        }
        race->length = count;
        for (i = 0; i < count; i++) {
            if (indices[i] < 0 || indices[i] >= piece_count) goto done;
            race->index[i] = (gpc_u8)indices[i];
        }
        race_count++;
        p = object_end + 1;
    }
    if (race_count != GPC_RACES) goto done;

    /* The JSON stores the same curve increment that the EXE decoder uses. */
    data->ds_paragraph = 0;
    rc = GPC_OK;

done:
    if (rc != GPC_OK) gpc_exe_free(data);
    free(json);
    return rc;
}

static int build_race_track(GpcTrack *track, const GpcExeData *data, int race,
                            int laps)
{
    const GpcRaceTrack *r = &data->race[race];
    double heading = 0.0;
    int lap, i, rc;

    rc = gpc_track_init(track);
    if (rc != GPC_OK) return rc;
    /* One ring lap = every piece 0..length-1, as in the original; the car starts
     * at piece GPC_TRACK_START and the timing line is 33 pieces after piece 0. */
    for (lap = 0; lap < laps; lap++) {
        for (i = 0; i < r->length; i++) {
            const GpcPiece *piece = &data->piece[r->index[i]];
            heading += (double)piece->curve * GPC_CURVE_UNIT_RAD;
            rc = gpc_track_add_exact(track, heading, 0.0,
                                    gpc_piece_has_shakers(piece), 0);
            if (rc != GPC_OK) {
                gpc_track_free(track);
                return rc;
            }
        }
    }
    return GPC_OK;
}

/* Physics tables written by:  gpc_tracks GPEGA.EXE --physics physics.json */
static int load_physics_json(const char *path, GpcPhysTables *t)
{
    size_t length;
    char *json = read_text_file(path, &length);
    const char *end;
    int count = 0;
    int rc = GPC_ERR_BADFORMAT;

    memset(t, 0, sizeof(*t));
    if (!json) return GPC_ERR_IO;
    end = json + length;

#define PHYS_INT(key, dst) \
    if (!integer_field(json, end, key, &(dst))) goto done
#define PHYS_ARRAY(key, dst, n) \
    do { \
        const char *v_ = field_value(json, end, key); \
        if (!v_ || !integer_array(v_, end, (dst), (n), &count) || count != (n)) goto done; \
    } while (0)

    PHYS_INT("max_gear", t->max_gear);
    PHYS_INT("rpm_upshift", t->rpm_upshift);
    PHYS_INT("rpm_max", t->rpm_max);
    PHYS_INT("rpm_downshift", t->rpm_downshift);
    PHYS_INT("engine_dmg_limit", t->engine_dmg_limit);
    PHYS_INT("grip", t->grip);
    PHYS_INT("brake", t->brake);
    PHYS_INT("skid_demand", t->skid_demand);
    PHYS_INT("health_max", t->health_max);
    PHYS_ARRAY("torque", t->torque, 97);
    PHYS_ARRAY("ratio", t->ratio, GPC_MAX_GEAR_SLOTS);
    PHYS_ARRAY("drag", t->drag, 64);
    PHYS_ARRAY("sine", t->sine, 129);
    PHYS_ARRAY("steer", t->steer_tab, 16);
    PHYS_ARRAY("throttle", t->thr_tab, 16);
    PHYS_ARRAY("dir_code", t->dir_code, 16);
    PHYS_ARRAY("shift_dir", t->shift_dir, 4);
    PHYS_ARRAY("lever_x", t->lever_x, GPC_MAX_GEAR_SLOTS);
    PHYS_ARRAY("lever_y", t->lever_y, GPC_MAX_GEAR_SLOTS);
    PHYS_ARRAY("damage_by_skill", t->damage_by_skill, 5);
#undef PHYS_INT
#undef PHYS_ARRAY
    if (t->max_gear < 1 || t->max_gear >= GPC_MAX_GEAR_SLOTS) goto done;
    rc = GPC_OK;

done:
    free(json);
    return rc;
}

/* What the renderer needs from the car, so that two ticks can be blended. */
typedef struct CarView {
    double dist;     /* position in pieces from the start of the ring */
    double lat;      /* lateral offset, 1.0 = road edge, positive = right */
    double yaw;      /* radians relative to the road, positive = right */
} CarView;

static CarView make_view(const GpcCar *car, const GpcRaceTrack *race)
{
    CarView v;
    v.dist = gpc_car_distance(car, race) + (double)GPC_TRACK_START;
    v.lat = gpc_car_lateral_right(car);
    v.yaw = gpc_car_yaw_right(car);
    return v;
}

static CarView lerp_view(const CarView *a, const CarView *b, double t)
{
    CarView v;
    v.dist = a->dist + (b->dist - a->dist) * t;
    v.lat = a->lat + (b->lat - a->lat) * t;
    v.yaw = a->yaw + (b->yaw - a->yaw) * t;
    return v;
}

/* Camera on the road centre line, moved sideways by the lateral offset and
 * turned by the car's yaw against the road. */
static GpcCamera view_camera(const GpcTrack *track, const CarView *v, int *segment)
{
    GpcCamera cam = gpc_camera_on_track(track, v->dist);
    int k = (int)floor(v->dist);
    const GpcSeg *s;

    if (k < 1) k = 1;
    if (k > track->count - 2) k = track->count - 2;
    s = &track->seg[k + 1];                    /* its off vector points to the right */
    cam.x += s->off_x * v->lat;
    cam.z += s->off_z * v->lat;
    cam.rot_y -= v->yaw;
    *segment = k;
    return cam;
}

static void new_race(GpcCar *car, const GpcPhysTables *phys, const GpcRaceTrack *race,
                     int automatic, CarView *prev, CarView *cur)
{
    gpc_car_reset(car, phys, RACE_LAPS);
    car->automatic = automatic;
    *cur = make_view(car, race);
    *prev = *cur;
}

static int load_dashboard(const char *path, GpcBuffer *archive_data,
                          GpcShapeHeader *shape, gpc_u8 **pixels)
{
    GpcArchive archive;
    int index, rc;
    gpc_u32 size;

    *pixels = NULL;
    rc = gpc_load_packed(path, archive_data);
    if (rc != GPC_OK) return rc;
    rc = gpc_archive_open(&archive, archive_data->data, archive_data->size);
    if (rc != GPC_OK) return rc;
    index = gpc_archive_find(&archive, "dash");
    if (index < 0) return index;
    rc = gpc_shape_parse(shape, gpc_archive_entry_data(&archive, index),
                         gpc_archive_entry_size(&archive, index), 0);
    if (rc != GPC_OK) return rc;
    size = GPC_SHAPE_WIDTH(shape) * GPC_SHAPE_HEIGHT(shape);
    *pixels = (gpc_u8 *)malloc((size_t)size);
    if (!*pixels) return GPC_ERR_NOMEM;
    rc = gpc_shape_to_indexed(shape, gpc_archive_entry_data(&archive, index),
                              gpc_archive_entry_size(&archive, index), *pixels);
    if (rc != GPC_OK) {
        free(*pixels);
        *pixels = NULL;
    }
    return rc;
}

static void render_frame(SDL_Surface *window, const gpc_u8 *frame,
                         const Uint32 ega[16])
{
    int x, y;
    int locked = 0;

    if (SDL_MUSTLOCK(window)) {
        if (SDL_LockSurface(window) != 0) {
            fprintf(stderr, "cannot lock screen: %s\n", SDL_GetError());
            return;
        }
        locked = 1;
    }
    for (y = 0; y < GPC_SCREEN_H; y++) {
        Uint32 *row0 = (Uint32 *)((Uint8 *)window->pixels +
                                  y * WINDOW_SCALE * window->pitch);
        Uint32 *row1 = (Uint32 *)((Uint8 *)window->pixels +
                                  (y * WINDOW_SCALE + 1) * window->pitch);
        const gpc_u8 *src = frame + y * GPC_SCREEN_W;
        for (x = 0; x < GPC_SCREEN_W; x++) {
            Uint32 color = ega[src[x] & 15];
            row0[x * WINDOW_SCALE] = color;
            row0[x * WINDOW_SCALE + 1] = color;
            row1[x * WINDOW_SCALE] = color;
            row1[x * WINDOW_SCALE + 1] = color;
        }
    }
    if (locked) SDL_UnlockSurface(window);
    SDL_Flip(window);
}

static int start_game(const char *track_path, const char *dashboard_path,
                      const char *physics_path, const char *objects_path,
                      int race_index)
{
    GpcExeData exe;
    GpcPhysTables phys;
    GpcObjects objects;
    GpcObjectContext object_ctx;
    GpcCar car;
    GpcBuffer dashboard_data;
    GpcShapeHeader dashboard_shape;
    GpcTrack track;
    gpc_u8 *dashboard_pixels = NULL;
    static gpc_u8 frame[GPC_SCREEN_W * GPC_SCREEN_H];
    SDL_Surface *window;
    Uint32 ega[16];
    int i, running = 1, automatic = 1, respawn_ticks = 0;
    double accum = 0.0;
    CarView prev_view, cur_view;
    Uint32 previous_tick, caption_tick;
    const double tick_seconds = 1.0 / (double)GPC_PHYS_HZ;

    memset(&dashboard_data, 0, sizeof(dashboard_data));
    if (load_tracks_json(track_path, &exe) != GPC_OK) {
        fprintf(stderr, "cannot load track data from %s\n", track_path);
        return 1;
    }
    if (load_physics_json(physics_path, &phys) != GPC_OK) {
        fprintf(stderr, "cannot load physics tables from %s\n"
                        "create them with: gpc_tracks GPEGA.EXE --physics physics.json\n",
                physics_path);
        gpc_exe_free(&exe);
        return 1;
    }
    memcpy(phys.piece, exe.piece, sizeof(phys.piece));
    if (race_index < 0 || race_index >= GPC_RACES) race_index = 0;
    if (load_dashboard(dashboard_path, &dashboard_data, &dashboard_shape,
                       &dashboard_pixels) != GPC_OK) {
        fprintf(stderr, "cannot load dashboard from %s\n", dashboard_path);
        gpc_buffer_free(&dashboard_data);
        gpc_exe_free(&exe);
        return 1;
    }
    if (build_race_track(&track, &exe, race_index, RACE_LAPS + 2) != GPC_OK) {
        fprintf(stderr, "cannot build circuit %s\n", exe.race[race_index].name);
        free(dashboard_pixels);
        gpc_buffer_free(&dashboard_data);
        gpc_exe_free(&exe);
        return 1;
    }
    new_race(&car, &phys, &exe.race[race_index], automatic, &prev_view, &cur_view);
    if (gpc_objects_load(&objects, objects_path) != GPC_OK) {
        fprintf(stderr, "cannot load board sprites from %s (running without track objects)\n",
                objects_path);
        memset(&objects, 0, sizeof(objects));
    }
    object_ctx.obj = &objects;
    object_ctx.track = &track;
    object_ctx.race = &exe.race[race_index];
    object_ctx.pieces = exe.piece;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "cannot initialize SDL: %s\n", SDL_GetError());
        gpc_objects_free(&objects);
        gpc_track_free(&track);
        free(dashboard_pixels);
        gpc_buffer_free(&dashboard_data);
        gpc_exe_free(&exe);
        return 1;
    }
    window = SDL_SetVideoMode(GPC_SCREEN_W * WINDOW_SCALE,
                              GPC_SCREEN_H * WINDOW_SCALE, 32, SDL_SWSURFACE);
    if (!window) {
        fprintf(stderr, "cannot create game window: %s\n", SDL_GetError());
        SDL_Quit();
        gpc_objects_free(&objects);
        gpc_track_free(&track);
        free(dashboard_pixels);
        gpc_buffer_free(&dashboard_data);
        gpc_exe_free(&exe);
        return 1;
    }
    SDL_WM_SetCaption("Grand Prix Circuit - SDL action base", NULL);
    for (i = 0; i < 16; i++)
        ega[i] = SDL_MapRGB(window->format, gpc_ega_palette[i][0],
                            gpc_ega_palette[i][1], gpc_ega_palette[i][2]);

    previous_tick = SDL_GetTicks();
    caption_tick = previous_tick;
    while (running) {
        SDL_Event event;
        const Uint8 *keys;
        Uint32 tick, elapsed;
        double dt;
        int steps, segment;
        GpcInput input;
        GpcCamera camera;
        GpcCanvas canvas;
        CarView view;

        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) running = 0;
            if (event.type == SDL_KEYDOWN) {
                SDLKey key = event.key.keysym.sym;
                if (key == SDLK_ESCAPE) running = 0;
                else if (key == SDLK_b) {
                    objects.sign_outside = !objects.sign_outside;
                } else if (key == SDLK_g) {
                    automatic = !automatic;
                    car.automatic = automatic;
                } else if (key == SDLK_r) {
                    new_race(&car, &phys, &exe.race[race_index], automatic,
                             &prev_view, &cur_view);
                    accum = 0.0;
                    respawn_ticks = 0;
                } else if (key >= SDLK_1 && key <= SDLK_8) {
                    int selected = (int)(key - SDLK_1);
                    GpcTrack next;
                    if (build_race_track(&next, &exe, selected, RACE_LAPS + 2) != GPC_OK) {
                        fprintf(stderr, "cannot build circuit %s\n", exe.race[selected].name);
                        running = 0;
                    } else {
                        gpc_track_free(&track);
                        track = next;
                        race_index = selected;
                        object_ctx.race = &exe.race[race_index];
                        new_race(&car, &phys, &exe.race[race_index], automatic,
                                 &prev_view, &cur_view);
                        accum = 0.0;
                        respawn_ticks = 0;
                    }
                }
            }
        }
        if (!running) break;

        tick = SDL_GetTicks();
        elapsed = tick - previous_tick;
        previous_tick = tick;
        dt = elapsed / 1000.0;
        if (dt > 0.25) dt = 0.25;
        keys = SDL_GetKeyState(NULL);

        memset(&input, 0, sizeof(input));
        input.up = keys[SDLK_UP] || keys[SDLK_w];
        input.down = keys[SDLK_DOWN] || keys[SDLK_s];
        input.left = keys[SDLK_LEFT] || keys[SDLK_a];
        input.right = keys[SDLK_RIGHT] || keys[SDLK_d];
        input.shift_up = keys[SDLK_SPACE] || keys[SDLK_x];
        input.shift_down = keys[SDLK_RETURN] || keys[SDLK_z];

        /* fixed 10 Hz game ticks, as in the original */
        accum += dt;
        steps = 0;
        while (accum >= tick_seconds && steps < 5) {
            prev_view = cur_view;
            gpc_car_tick(&car, &phys, &exe.race[race_index], &input);
            cur_view = make_view(&car, &exe.race[race_index]);
            accum -= tick_seconds;
            steps++;

            if (car.state == GPC_ST_CRASH || car.state == GPC_ST_RETIRED ||
                car.state == GPC_ST_ENGINE) {
                if (respawn_ticks == 0) respawn_ticks = 2 * GPC_PHYS_HZ;
                if (--respawn_ticks == 0) {
                    gpc_car_respawn(&car, &phys);
                    cur_view = make_view(&car, &exe.race[race_index]);
                    prev_view = cur_view;
                }
            }
        }
        if (steps == 5) accum = 0.0;            /* far behind: drop the backlog */

        view = lerp_view(&prev_view, &cur_view, accum / tick_seconds);
        camera = view_camera(&track, &view, &segment);
        camera.y = 50.0;
        camera.rot_x = -0.29;

        memset(frame, 0, sizeof(frame));
        gpc_canvas_init(&canvas, frame, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H);
        gpc_draw_background(&canvas, GPC_C_CYAN_LT, GPC_C_GREEN);
        gpc_draw_road_range_hook(&canvas, &track, &camera, segment - 3, segment + DRAW_AHEAD,
                                 gpc_objects_segment_hook, &object_ctx);
        gpc_draw_tunnel_range(&canvas, &track, &camera, segment - 3, segment + DRAW_AHEAD);
        gpc_blit_indexed(frame, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H,
                         dashboard_shape.x, dashboard_shape.y,
                         (int)GPC_SHAPE_WIDTH(&dashboard_shape),
                         (int)GPC_SHAPE_HEIGHT(&dashboard_shape),
                         NULL, dashboard_pixels);
        render_frame(window, frame, ega);

        if (tick - caption_tick >= 250) {
            char caption[160];
            snprintf(caption, sizeof(caption),
                     "%s | Speed %3d | Gear %d%s | RPM %5d | %s | Arrows drive, G gearbox, 1-8 track, R restart, Esc quit",
                     exe.race[race_index].name, gpc_car_speed_display(&car), car.gear,
                     car.automatic ? " (auto)" : "", car.rpm,
                     car.state == GPC_ST_FINISHED ? "Finished" :
                     car.state == GPC_ST_RACING ? "Racing" : "Crashed");
            if (car.state != GPC_ST_FINISHED) {
                char lap[32];
                snprintf(lap, sizeof(lap), " | Lap %d/%d", car.lap_number, RACE_LAPS);
                strncat(caption, lap, sizeof(caption) - strlen(caption) - 1);
            }
            SDL_WM_SetCaption(caption, NULL);
            caption_tick = tick;
        }

        elapsed = SDL_GetTicks() - tick;
        if (elapsed < 16) SDL_Delay(16 - elapsed);
    }

    SDL_Quit();
    gpc_objects_free(&objects);
    gpc_track_free(&track);
    free(dashboard_pixels);
    gpc_buffer_free(&dashboard_data);
    gpc_exe_free(&exe);
    return 0;
}

int main(int argc, char **argv)
{
    const char *tracks_path, *dashboard_path, *physics_path, *objects_path;
    int race = 0;

    if (argc > 6) {
        fprintf(stderr, "usage: %s [tracks.json] [CAR1.PES] [race 0-7] [physics.json] [XTRACKA.PES]\n", argv[0]);
        return 2;
    }
    tracks_path = choose_path(argc > 1 ? argv[1] : NULL,
                              "FileFormat\\tracks.json",
                              "..\\FileFormat\\tracks.json", "tracks.json");
    dashboard_path = choose_path(argc > 2 ? argv[2] : NULL,
                                 "bin\\Data\\CAR1.PES",
                                 "Data\\CAR1.PES", "CAR1.PES");
    physics_path = choose_path(argc > 4 ? argv[4] : NULL,
                               "FileFormat\\physics.json",
                               "..\\FileFormat\\physics.json", "physics.json");
    objects_path = choose_path(argc > 5 ? argv[5] : NULL,
                               "bin\\Data\\XTRACKA.PES",
                               "Data\\XTRACKA.PES", "XTRACKA.PES");
    if (argc > 3) {
        char *tail;
        long value = strtol(argv[3], &tail, 10);
        if (*argv[3] == '\0' || *tail != '\0' || value < 0 || value >= GPC_RACES) {
            fprintf(stderr, "race must be between 0 and 7\n");
            return 2;
        }
        race = (int)value;
    }
    return start_game(tracks_path, dashboard_path, physics_path, objects_path, race);
}