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
#include "gpc_cockpit.h"

#include <SDL/SDL.h>

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DRAW_AHEAD 46
#define RACE_LAPS 3
#define WINDOW_SCALE 2
#ifdef _WIN32
#define PATH_SEP "\\"
#else
#define PATH_SEP "/"
#endif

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
    double lateral;  /* original [5ED2], positive = left */
    double heading;  /* original [5FDA] minus gpc_road_turn(dist), positive = left */
} CarView;

static CarView make_view(const GpcCar *car, const GpcRaceTrack *race,
                         const GpcTrack *track)
{
    CarView v;
    int heading = car->heading & 0xFFFF;
    v.dist = gpc_car_distance(car, race) + (double)GPC_TRACK_START;
    v.lateral = car->lateral;
    v.heading = (heading >= 0x8000 ? heading - 0x10000 : heading) -
                gpc_road_turn(track, floor(v.dist));
    return v;
}

static CarView lerp_view(const CarView *a, const CarView *b, double t)
{
    CarView v;
    double turn = b->heading - a->heading;
    if (turn > 32768.0) turn -= 65536.0;
    if (turn < -32768.0) turn += 65536.0;
    v.dist = a->dist + (b->dist - a->dist) * t;
    v.lateral = a->lateral + (b->lateral - a->lateral) * t;
    v.heading = a->heading + turn * t;
    return v;
}

static GpcCamera view_camera(const GpcTrack *track, const CarView *v, int *segment)
{
    int k = (int)floor(v->dist);
    double heading = fmod(v->heading + gpc_road_turn(track, v->dist) + 32768.0, 65536.0);

    if (heading < 0.0) heading += 65536.0;
    if (k < 1) k = 1;
    if (k > track->count - 2) k = track->count - 2;
    *segment = k;
    return gpc_camera_on_road(track, v->dist, v->lateral, heading - 32768.0);
}

static void new_race(GpcCar *car, const GpcPhysTables *phys, const GpcRaceTrack *race,
                     const GpcTrack *track, int automatic, CarView *prev, CarView *cur)
{
    gpc_car_reset(car, phys, RACE_LAPS, automatic);
    *cur = make_view(car, race, track);
    *prev = *cur;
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

static int start_game(const char *exe_path, const char *dashboard_path,
                      const char *physics_path, const char *objects_path,
                      int race_index)
{
    GpcExeData exe;
    GpcPhysTables phys;
    GpcObjects objects;
    GpcObjectContext object_ctx;
    GpcCar car;
    GpcCockpit cockpit;
    GpcTrack track, rear_track;
    static gpc_u8 frame[GPC_SCREEN_W * GPC_SCREEN_H];
    static gpc_u8 rear[GPC_SCREEN_W * GPC_VIEW_H];
    SDL_Surface *window;
    Uint32 ega[16];
    int i, rc, running = 1, automatic = 1, respawn_ticks = 0;
    double accum = 0.0;
    CarView prev_view, cur_view;
    Uint32 previous_tick, caption_tick;
    const double tick_seconds = 1.0 / (double)GPC_PHYS_HZ;

    rc = gpc_exe_load(exe_path, &exe);
    if (rc != GPC_OK) {
        fprintf(stderr, "cannot load track data from %s (error %d); "
                        "provide the original GPEGA.EXE\n", exe_path, rc);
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
    if (gpc_cockpit_load(&cockpit, dashboard_path, objects_path) != GPC_OK) {
        gpc_exe_free(&exe);
        return 1;
    }
    if (build_race_track(&track, &exe, race_index, RACE_LAPS + 2) != GPC_OK) {
        fprintf(stderr, "cannot build circuit %s\n", exe.race[race_index].name);
        gpc_cockpit_free(&cockpit);
        gpc_exe_free(&exe);
        return 1;
    }
    if (gpc_track_reverse(&rear_track, &track) != GPC_OK) {
        fprintf(stderr, "cannot build rear-view track\n");
        gpc_track_free(&track);
        gpc_cockpit_free(&cockpit);
        gpc_exe_free(&exe);
        return 1;
    }
    new_race(&car, &phys, &exe.race[race_index], &track, automatic, &prev_view, &cur_view);
    if (gpc_objects_load(&objects, objects_path) != GPC_OK) {
        fprintf(stderr, "cannot load board sprites from %s (running without track objects)\n",
                objects_path);
        memset(&objects, 0, sizeof(objects));
    }
    object_ctx.obj = &objects;
    object_ctx.track = &track;
    object_ctx.race = &exe.race[race_index];
    object_ctx.pieces = exe.piece;
    object_ctx.reverse = 0;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "cannot initialize SDL: %s\n", SDL_GetError());
        gpc_objects_free(&objects);
        gpc_track_free(&track);
        gpc_track_free(&rear_track);
        gpc_cockpit_free(&cockpit);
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
        gpc_track_free(&rear_track);
        gpc_cockpit_free(&cockpit);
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
                    cockpit.wheel_frame = 0;
                    new_race(&car, &phys, &exe.race[race_index], &track, automatic,
                             &prev_view, &cur_view);
                    accum = 0.0;
                    respawn_ticks = 0;
                } else if (key >= SDLK_1 && key <= SDLK_8) {
                    int selected = (int)(key - SDLK_1);
                    GpcTrack next, next_rear;
                    if (build_race_track(&next, &exe, selected, RACE_LAPS + 2) != GPC_OK) {
                        fprintf(stderr, "cannot build circuit %s\n", exe.race[selected].name);
                        running = 0;
                    } else if (gpc_track_reverse(&next_rear, &next) != GPC_OK) {
                        fprintf(stderr, "cannot build rear-view circuit %s\n", exe.race[selected].name);
                        gpc_track_free(&next);
                        running = 0;
                    } else {
                        gpc_track_free(&track);
                        gpc_track_free(&rear_track);
                        track = next;
                        rear_track = next_rear;
                        cockpit.wheel_frame = 0;
                        race_index = selected;
                        object_ctx.race = &exe.race[race_index];
                        new_race(&car, &phys, &exe.race[race_index], &track, automatic,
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
            gpc_cockpit_tick(&cockpit, &car);
            cur_view = make_view(&car, &exe.race[race_index], &track);
            accum -= tick_seconds;
            steps++;

            if (car.state == GPC_ST_CRASH || car.state == GPC_ST_RETIRED ||
                car.state == GPC_ST_ENGINE) {
                if (respawn_ticks == 0) respawn_ticks = 2 * GPC_PHYS_HZ;
                if (--respawn_ticks == 0) {
                    gpc_car_respawn(&car, &phys);
                    cockpit.wheel_frame = 0;
                    cur_view = make_view(&car, &exe.race[race_index], &track);
                    prev_view = cur_view;
                }
            }
        }
        if (steps == 5) accum = 0.0;            /* far behind: drop the backlog */

        view = lerp_view(&prev_view, &cur_view, accum / tick_seconds);
        camera = view_camera(&track, &view, &segment);
        memset(frame, 0, sizeof(frame));
        gpc_canvas_init(&canvas, frame, GPC_SCREEN_W, GPC_SCREEN_W, GPC_SCREEN_H);
        gpc_cockpit_background(&cockpit, &canvas, race_index, view.heading);
        gpc_draw_road_range_hook(&canvas, &track, &camera, segment - 3, segment + DRAW_AHEAD,
                                 gpc_objects_segment_hook, &object_ctx);
        gpc_draw_tunnel_range(&canvas, &track, &camera, segment - 3, segment + DRAW_AHEAD);
        {
            double pos = track.count - 1 - view.dist;
            double heading = fmod(view.heading + gpc_road_turn(&track, view.dist) + 32768.0, 65536.0);
            int first = (int)floor(pos);
            GpcCamera back;
            GpcObjectContext back_objects = object_ctx;
            back_objects.track = &rear_track;
            back_objects.reverse = 1;
            if (heading < 0.0) heading += 65536.0;
            back = gpc_camera_on_road(&rear_track, pos, -view.lateral, 32768.0 - heading);
            gpc_canvas_init(&canvas, rear, GPC_SCREEN_W, GPC_SCREEN_W, GPC_VIEW_H);
            gpc_cockpit_background(&cockpit, &canvas, race_index, view.heading + 180.0 * 256.0);
            gpc_draw_road_range_hook(&canvas, &rear_track, &back, first - 3, first + DRAW_AHEAD,
                                     gpc_objects_segment_hook, &back_objects);
            gpc_draw_tunnel_range(&canvas, &rear_track, &back, first - 3, first + DRAW_AHEAD);
        }
        gpc_cockpit_draw(&cockpit, frame, rear, &car, &phys, &exe);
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
    gpc_track_free(&rear_track);
    gpc_cockpit_free(&cockpit);
    gpc_exe_free(&exe);
    return 0;
}

int main(int argc, char **argv)
{
    const char *exe_path, *dashboard_path, *physics_path, *objects_path;
    int race = 0;

    if (argc > 6) {
        fprintf(stderr, "usage: %s [GPEGA.EXE] [CAR1.PES] [race 0-7] [physics.json] [XTRACKA.PES]\n", argv[0]);
        return 2;
    }
    exe_path = choose_path(argc > 1 ? argv[1] : NULL,
                           "bin" PATH_SEP "Data" PATH_SEP "GPEGA.EXE",
                           "Data" PATH_SEP "GPEGA.EXE", "GPEGA.EXE");
    dashboard_path = choose_path(argc > 2 ? argv[2] : NULL,
                                 "bin" PATH_SEP "Data" PATH_SEP "CAR1.PES",
                                 "Data" PATH_SEP "CAR1.PES", "CAR1.PES");
    physics_path = choose_path(argc > 4 ? argv[4] : NULL,
                               "FileFormat" PATH_SEP "physics.json",
                               ".." PATH_SEP "FileFormat" PATH_SEP "physics.json", "physics.json");
    objects_path = choose_path(argc > 5 ? argv[5] : NULL,
                               "bin" PATH_SEP "Data" PATH_SEP "XTRACKA.PES",
                               "Data" PATH_SEP "XTRACKA.PES", "XTRACKA.PES");
    if (argc > 3) {
        char *tail;
        long value = strtol(argv[3], &tail, 10);
        if (*argv[3] == '\0' || *tail != '\0' || value < 0 || value >= GPC_RACES) {
            fprintf(stderr, "race must be between 0 and 7\n");
            return 2;
        }
        race = (int)value;
    }
    return start_game(exe_path, dashboard_path, physics_path, objects_path, race);
}