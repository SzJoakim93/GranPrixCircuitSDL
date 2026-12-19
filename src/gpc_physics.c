/*
 * gpc_physics.c - see gpc_physics.h.  C89, needs -lm for the accessors.
 *
 * Each static function is a port of one routine of GPEGA.EXE; the Ghidra
 * (packed image) address is given, runtime = +0x0C.  Arithmetic follows the
 * 16-bit original: values that wrap in the 8086 code are masked here too.
 */
#include "gpc_physics.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* 16-bit helpers                                                      */
/* ------------------------------------------------------------------ */
static int s16(int v)
{
    v &= 0xFFFF;
    return v >= 0x8000 ? v - 0x10000 : v;
}

static int s8(int v)
{
    v &= 0xFF;
    return v >= 0x80 ? v - 0x100 : v;
}

/* arithmetic shift right (floor), independent of the compiler's >> on negatives */
static int asr(int v, int n)
{
    if (v >= 0) return v >> n;
    return -((-v + (1 << n) - 1) >> n);
}

static int iabs(int v) { return v < 0 ? -v : v; }

static gpc_u16 rd16(const gpc_u8 *p) { return (gpc_u16)(p[0] | (p[1] << 8)); }

/* ------------------------------------------------------------------ */
/* tables                                                              */
/* ------------------------------------------------------------------ */
static int find_ds(const GpcBuffer *im, gpc_u32 *base)
{
    gpc_u32 i;
    gpc_u32 cand[16];
    int count[16];
    int n = 0, best = -1, k;

    for (i = 0; i + 5 <= im->size && i < 0x20000; i++) {
        if (im->data[i] == 0xB8 && im->data[i + 3] == 0x8E && im->data[i + 4] == 0xD8) {
            gpc_u32 v = rd16(im->data + i + 1);
            for (k = 0; k < n; k++) if (cand[k] == v) break;
            if (k == n && n < 16) { cand[n] = v; count[n] = 0; n++; }
            if (k < n) count[k]++;
        }
    }
    for (k = 0; k < n; k++) {
        gpc_u32 b = cand[k] * 16u;
        gpc_u16 ptr;
        if (b + 0x5A + 2 > im->size) continue;
        ptr = rd16(im->data + b + 0x5A);
        if (b + ptr + 9 < im->size && memcmp(im->data + b + ptr, "Brazilian", 9) == 0)
            if (best < 0 || count[k] > count[best]) best = k;
    }
    if (best < 0) return 0;
    *base = cand[best] * 16u;
    return 1;
}

int gpc_phys_load(const char *exe_path, GpcPhysTables *t)
{
    GpcBuffer file, im;
    gpc_u32 ds;
    const gpc_u8 *d;
    int i, rc;

    memset(t, 0, sizeof(*t));
    rc = gpc_read_file(exe_path, &file);
    if (rc != GPC_OK) return rc;
    rc = gpc_exepack_unpack(file.data, file.size, &im);
    gpc_buffer_free(&file);
    if (rc != GPC_OK) return rc;
    if (!find_ds(&im, &ds) || ds + 0x6000u > im.size) { gpc_buffer_free(&im); return GPC_ERR_UNSUPPORTED; }
    d = im.data + ds;

    for (i = 0; i < 97; i++)  t->torque[i] = d[0x5730 + i];
    for (i = 0; i < GPC_MAX_GEAR_SLOTS; i++) {
        t->ratio[i]   = rd16(d + 0x5722 + 2 * i);
        t->lever_x[i] = rd16(d + 0x57A6 + 4 * i);
        t->lever_y[i] = rd16(d + 0x57A8 + 4 * i);
    }
    for (i = 0; i < 64; i++)  t->drag[i] = d[0x5F65 + i];
    for (i = 0; i < 129; i++) t->sine[i] = d[0x5D52 + i];
    for (i = 0; i < 16; i++) {
        t->steer_tab[i] = s8(d[0x5F49 + i]);
        t->thr_tab[i]   = s8(d[0x5F58 + i]);
        t->dir_code[i]  = d[0x08F4 + i];
    }
    for (i = 0; i < 4; i++)   t->shift_dir[i] = s8(d[0x5F61 + i]);
    t->max_gear         = d[0x570C];
    t->rpm_upshift      = s16(rd16(d + 0x570E));
    t->rpm_max          = s16(rd16(d + 0x5710));
    t->engine_dmg_limit = s16(rd16(d + 0x5712));
    t->grip             = s16(rd16(d + 0x5716));
    t->brake            = s16(rd16(d + 0x571A));
    t->skid_demand      = s16(rd16(d + 0x571E));
    t->rpm_downshift    = s16(rd16(d + 0x5720));
    t->health_max       = s16(rd16(d + 0x033C));
    for (i = 0; i < 5; i++)   t->damage_by_skill[i] = s16(rd16(d + 0x0948 + 2 * i));
    for (i = 0; i < GPC_PIECES; i++) {
        const gpc_u8 *e = d + 0x1F5C + 4 * i;
        t->piece[i].tag = e[0];
        t->piece[i].curve = s8(e[1]);
        t->piece[i].type = e[2];
        t->piece[i].flags = e[3];
    }
    gpc_buffer_free(&im);
    return GPC_OK;
}

/* ------------------------------------------------------------------ */
/* reset / respawn                                                     */
/* ------------------------------------------------------------------ */
static void reset_stats(GpcCar *c, const GpcPhysTables *t)
{
    c->brake_power = t->brake;        /* 5AC7: [5714]=[5716] [5718]=[571A] [571C]=[571E] */
    c->grip = t->grip;
    c->skid_demand = t->skid_demand;
    c->health = t->health_max;        /* 5ADA */
}

static void reset_gearbox(GpcCar *c, const GpcPhysTables *t)
{
    /* 02C3: automatic starts engaged in first; manual starts in neutral. */
    c->gear = c->automatic ? 1 : 0;
    c->ratio = t->ratio[c->gear];
    c->lever_x = c->lever_tx = t->lever_x[c->gear];
    c->lever_y = c->lever_ty = t->lever_y[c->gear];
}

void gpc_car_reset(GpcCar *c, const GpcPhysTables *t, int laps_total,
                    int automatic)
{
    memset(c, 0, sizeof(*c));
    c->automatic = automatic != 0;
    c->engine_on = 1;
    c->rpm = 0x320;                                   /* idle */
    reset_gearbox(c, t);
    c->pos = GPC_TRACK_START;                         /* 0174: A + 0x14 */
    c->lap_number = 1;
    c->laps_total = laps_total;
    c->skill = 2;
    c->damage_rate = 2;
    reset_stats(c, t);
}

/* Place a recovered car back on the road centre at its current position. */
void gpc_car_respawn(GpcCar *c, const GpcPhysTables *t)
{
    c->speed = 0;
    c->rpm = 0x320;
    c->clutch = 0;
    c->shifting = 0;
    c->shift_lock = 0;
    reset_gearbox(c, t);
    c->shift_drop = 0;
    c->throttle = 0;
    c->steer_in = 0;
    c->wheel = c->wheel_eff = 0;
    c->heading = 0;
    c->lateral = 0;
    c->skid = 0;
    c->engine_on = 1;
    c->engine_cut = 0;
    c->engine_damage = 0;
    c->moving = c->steps = 0;
    c->on_grass = 0;
    c->state = GPC_ST_RACING;
    reset_stats(c, t);
}

/* ------------------------------------------------------------------ */
/* engine helpers                                                      */
/* ------------------------------------------------------------------ */

/* 55AA: engine rpm follows road speed when the gear is engaged */
static void rpm_from_speed(GpcCar *c, const GpcPhysTables *t)
{
    int ax;
    if (c->gear == 0 || c->clutch == 1 || s8(c->shift_drop) > 5) return;
    ax = ((c->ratio >> 8) & 0xFF) * ((c->speed >> 8) & 0xFF);
    ax &= 0xFFFF;
    if (ax < 0x320) ax = 0x320;
    if (s16(ax) > t->rpm_max) ax = t->rpm_max;
    c->rpm = s16(ax);
}

/* 55E1: engine force = torque[rpm>>7] * high byte of the gear ratio */
static int engine_force(const GpcCar *c, const GpcPhysTables *t)
{
    int bx = (((c->rpm << 1) & 0xFFFF) >> 8) & 0xFF;
    if (bx > 0x60) bx = 0x60;
    return t->torque[bx] * ((c->ratio >> 8) & 0xFF);
}

static void change_speed(GpcCar *c, int delta)
{
    long speed = (long)c->speed + delta;
    if (speed < 0) speed = 0;
    if (speed > 0xFFFFL) speed = 0xFFFFL;
    c->speed = (unsigned)speed;
}

/* 5556: judge the rpm jump caused by a shift / clutch release.  old = rpm before. */
static void shift_check(GpcCar *c, int old)
{
    int cx = s16(old - c->rpm);

    if (cx < -2700) {                       /* over-rev on a downshift */
        c->shift_drop = 3;
        change_speed(c, -5 * 256);
        return;
    }
    if (c->gear == 1) {
        if (cx < 0xAF0) return;
        c->shift_drop = ((cx >> 8) & 0xFF) >> 1;
        c->rpm = s16(old - 0x44C);
        change_speed(c, 0x12 * 256);
        return;
    }
    if (cx < 0x898) return;
    c->shift_drop = ((cx >> 8) & 0xFF) >> 1;
}

/* 5463: scrub speed (clutch drops out) */
static void decel(GpcCar *c, const GpcPhysTables *t, int amount)
{
    c->clutch = 0;
    change_speed(c, -amount);
    rpm_from_speed(c, t);
}

/* 50F5: braking */
static void brake_path(GpcCar *c, const GpcPhysTables *t)
{
    if (c->speed < (unsigned)c->brake_power) c->speed = 0;
    else c->speed -= (unsigned)c->brake_power;
    rpm_from_speed(c, t);
}

/* 5012: engine, shift animation and longitudinal speed */
static void engine_tick(GpcCar *c, const GpcPhysTables *t)
{
    int dx, ax, bx, idx, dragv;

    if (c->shifting == 1) {
        ax = c->lever_x;
        bx = c->lever_y;
        if (ax == c->lever_tx) {
            if (bx < c->lever_ty) bx += 12; else bx -= 12;
        } else if (bx == t->lever_y[0]) {
            if (ax < c->lever_tx) ax += 12; else ax -= 12;
        } else if (bx > t->lever_y[0]) {
            bx -= 12;
        } else {
            bx += 12;
        }
        c->lever_x = ax;
        c->lever_y = bx;
        if (ax == c->lever_tx && bx == c->lever_ty) {
            c->shifting = 0;
            c->clutch = 0;
            if (c->gear != 0) {
                int old;
                c->ratio = t->ratio[c->gear];
                old = c->rpm;
                rpm_from_speed(c, t);
                shift_check(c, old);
                brake_path(c, t);              /* a shift costs speed like braking */
                return;
            }
        }
    }

    /* 5097: clutch in or neutral: rpm falls towards idle */
    if (c->clutch == 1 || c->gear == 0) {
        ax = c->rpm - 0x190;
        c->rpm = (ax > 0x320) ? ax : 0x320;
    }

    dx = s8(c->throttle);
    if (dx == 0) {
        /* fall to 5107 with dx = 0 */
    } else if (dx < 0) {
        brake_path(c, t);
        return;
    } else if (c->gear == 0) {
        ax = c->rpm + (c->rpm >> 4) + 0x47E;
        c->rpm = (ax < t->rpm_max) ? ax : t->rpm_max;
    } else {
        if (s8(c->shift_drop) > 5) c->rpm += 0x28;
        dx = engine_force(c, t);
        goto speed_update;
    }
    /* 5107 */
    if (s8(c->shift_drop) > 5) dx = engine_force(c, t);

speed_update:
    idx = (((c->speed >> 8) & 0xFF) >> 2);
    dragv = t->drag[idx] * 32;                    /* (drag<<8)>>3 */
    dx = s16(((dx & 0xFFFF) >> 1) - dragv);
    dx = asr(dx, 3);
    change_speed(c, dx);
    rpm_from_speed(c, t);
}

static void total_car(GpcCar *c, int state)
{
    c->state = state;
    c->health = 0;
    c->engine_on = 0;
    c->engine_cut = 0xFF;
    c->speed = 0;
    c->rpm = 0;
    c->moving = c->steps = 0;
    c->throttle = c->steer_in = 0;
}

/* 5482: engine over-rev damage */
static void overrev(GpcCar *c, const GpcPhysTables *t)
{
    if (c->rpm <= 0xDAC) { c->engine_damage = 0; return; }
    if (c->rpm <= t->rpm_upshift) {
        int recovery = ((-c->rpm) & 0xFFFF) >> 1;
        c->engine_damage = (c->engine_damage < recovery) ? 0 : c->engine_damage - recovery;
        return;
    }
    c->engine_damage += c->damage_rate;
    if (c->engine_damage >= t->engine_dmg_limit) total_car(c, GPC_ST_ENGINE);
}

/* 5415: coasting deceleration after the engine died / while skidding */
static void coast(GpcCar *c, const GpcPhysTables *t)
{
    if (c->skid != 0) {
        if (((c->speed >> 8) & 0xFF) >= 0x1E) decel(c, t, 0x600);
        else c->skid = 0;
        return;
    }
    if (c->engine_cut != 0) {
        c->clutch = 0;
        decel(c, t, 0x500);
    }
}

/* ------------------------------------------------------------------ */
/* input / gearbox / steering                                          */
/* ------------------------------------------------------------------ */

/* 4E8F: gearbox.  in = direction nibble | 0x10 shift up | 0x20 shift down */
static void gearbox(GpcCar *c, const GpcPhysTables *t, unsigned in)
{
    int code = t->dir_code[in & 0x0F];
    unsigned shift;                       /* uVar5 */
    int lock;                             /* uVar6 */

    c->dir_code = (int)((in & 0x30) | (unsigned)code);
    shift = (in & 0x30) | (unsigned)code;

    if (c->state == GPC_ST_FINISHED) {
        shift = 0;
        c->dir_code = 5;                  /* auto-brake after the flag */
        if (c->rpm <= t->rpm_downshift && c->shifting != 1 && c->gear > 1) shift = 0x20;
    } else if (c->automatic) {
        if (!c->engine_on) {
            shift = 0;
            c->dir_code = 0;
        } else {
            int skip = 0;
            shift = 0;
            if (t->rpm_upshift <= c->rpm) {
                if (c->shifting == 1) skip = 1;
                else shift = 0x10;
            }
            if (!skip && c->rpm <= t->rpm_downshift && c->shifting != 1 && c->gear > 1)
                shift |= 0x20;
        }
    }

    /* 4EB9 */
    if ((shift & 0x30) == 0 && c->clutch == 1 && c->shifting != 1) {
        int old = c->rpm;
        c->clutch = 0;
        rpm_from_speed(c, t);
        shift_check(c, old);
        return;
    }
    if ((shift & 0x30) != 0) {
        int step, ng;
        if (!c->engine_on) return;
        c->clutch = 1;
        lock = 0;
        step = t->shift_dir[(shift >> 4) & 3];
        ng = (c->gear + step) & 0xFF;
        if (step != 0 && ng <= t->max_gear) {
            lock = 1;
            if (c->shift_lock != 1 && c->shifting != 1) {
                c->gear = ng;
                c->lever_tx = t->lever_x[ng];
                c->lever_ty = t->lever_y[ng];
                c->shifting = 1;
            }
        }
        c->shift_lock = lock;
    } else {
        c->shift_lock = 0;
        if (c->shifting != 0) return;
        c->clutch = 0;
    }

    /* 4FF9 */
    c->steer_in = t->steer_tab[c->dir_code & 0x0F];
    c->throttle = t->thr_tab[c->dir_code & 0x0F];
}

/* 3FD4: steering wheel angle ([5FD4], +-0xE80) */
static void steering(GpcCar *c)
{
    int target, force, sgn;

    if (c->skid != 0 && c->moving != 0) {          /* spinning on a skid */
        if (c->skill == 0) c->skid = 0;
        else c->heading = s16(c->heading + (c->skid < 0 ? -1 : 1) * 0x1E00);
        return;
    }

    target = -asr(c->heading, 2) - asr(c->curve_ahead, 3);
    force = c->steer_in * 0xB0;

    if (c->steer_in == 0 && c->moving != 0 && c->curve == 0) {
        if (iabs(c->wheel) < 0x600 && iabs(c->heading) < 0xC00) {
            c->heading = s16(c->heading - asr(c->heading, 4));
            c->wheel   = s16(c->wheel - asr(c->wheel, 3));
            if (iabs(c->wheel) <= 0x7F) c->wheel = 0;
            return;
        }
    }
    if (c->moving != 0 && c->steer_in == 0 && c->wheel != 0) {
        sgn = c->wheel < 0 ? -1 : 1;
        force -= sgn * c->demand;
    }
    if ((c->steer_in > 0 && c->wheel < target) || (c->steer_in < 0 && target < c->wheel))
        force -= asr(c->wheel - target, 2);

    if (force > 0xA00) force = 0xA00;
    if (force < -0xA00) force = -0xA00;
    c->wheel = s16(c->wheel + force);
    if (c->wheel > 0xE80) c->wheel = 0xE80;
    if (c->wheel < -0xE80) c->wheel = -0xE80;
}

/* ------------------------------------------------------------------ */
/* track steps and lateral dynamics                                    */
/* ------------------------------------------------------------------ */

/* 5151: how many track pieces this tick */
static void steps_from_speed(GpcCar *c)
{
    int ax = (int)((c->speed >> 7) & 0x1FF);
    ax = (ax + (ax >> 1) + c->frac) & 0xFFFF;
    c->frac = ax & 0xFF;
    c->steps = (ax >> 8) & 0xFF;
    c->moving = (s8(c->steps) > 0) ? 1 : 0;
}

static int piece_at(const GpcRaceTrack *race, int p)
{
    return race->index[((p % race->length) + race->length) % race->length];
}

static void init_track_curves(GpcCar *c, const GpcPhysTables *t,
                              const GpcRaceTrack *race)
{
    int i;
    c->curve = t->piece[piece_at(race, c->pos)].curve * 64;
    c->curve_ahead = 0;
    for (i = 1; i <= 8; i++)
        c->curve_ahead += t->piece[piece_at(race, c->pos + i)].curve * 64;
}

/* 518F: the per-step loop */
static void track_steps(GpcCar *c, const GpcPhysTables *t, const GpcRaceTrack *race)
{
    int len = race->length;
    int timing_line = GPC_TIMING_LINE % len;
    if (c->moving == 0) goto tail;

    for (;;) {
        int hi, cx, bx, limit, demand;
        int ax, lat;
        const GpcPiece *pc;

        c->steps--;

        /* --- grip: centripetal demand against the grip limit (51C3) --- */
        hi = (c->speed >> 8) & 0xFF;
        cx = hi * hi;
        bx = iabs(c->wheel) & 0xFFC0;
        demand = (int)(((unsigned long)cx * (unsigned long)bx) >> 16);
        c->demand = demand;
        c->wheel_eff = c->wheel;
        limit = c->grip >> 2;
        if (demand > limit) {
            long q;
            if (demand - 0x3C > c->skid_demand)
                c->skid = c->wheel < 0 ? -1 : 1;
            c->demand = limit;
            q = ((long)limit << 16) / (cx ? cx : 1);
            if (q > 0xFFFF) q = 0xFFFF;
            c->wheel_eff = (c->wheel > 0) ? (int)q : -(int)q;
            ax = iabs(c->wheel_eff - c->wheel);
            ax &= 0xFE00;
            if (ax >= 0x200) ax = 0x200;
            change_speed(c, -ax);
            rpm_from_speed(c, t);
        }

        /* --- heading against the road tangent (5266) --- */
        bx = c->wheel_eff;
        if (iabs(c->heading) >= 0x2000) {
            if (s16(c->heading ^ bx) >= 0) bx = 0;      /* same sign: no more steering */
        }
        c->heading = s16(c->heading + asr(bx, 1) + c->curve);

        /* --- lateral position (528F) --- */
        ax = s8((c->heading >> 8) & 0xFF);
        ax = (ax > 0) ? t->sine[ax] : -t->sine[iabs(ax)];
        lat = c->lateral + ax;
        if (lat > GPC_LATERAL_LIMIT) lat = GPC_LATERAL_LIMIT;
        if (lat < -GPC_LATERAL_LIMIT) lat = -GPC_LATERAL_LIMIT;
        c->lateral = lat;
        c->on_grass = 0;

        /* --- off the road? (52B4 / 5355) --- */
        if (c->state == GPC_ST_RACING && (lat > GPC_ROAD_HALF || lat < -GPC_ROAD_HALF)) {
            pc = &t->piece[piece_at(race, c->pos)];
            if (s8(pc->type) >= 0x4D) {                       /* barrier */
                total_car(c, GPC_ST_CRASH);
                break;
            }
            if ((pc->type & 0x20) != 0 && lat > -3360) {      /* kerb */
                if ((pc->type & 0x04) != 0 && lat >= -1960) goto grass;
                goto advance;
            }
        grass:
            c->on_grass = 1;
            if (((c->speed >> 8) & 0xFF) >= 0x28) {
                decel(c, t, (int)(c->speed >> 5));
                /* 53DF: wear */
                c->health -= t->damage_by_skill[c->skill];
                if (c->health <= 0) {
                    total_car(c, GPC_ST_RETIRED);
                    break;
                }
                c->brake_power -= c->damage_rate;
                if (c->brake_power < 0) c->brake_power = 0;
                c->grip -= c->damage_rate >> 3;
                if (c->grip < 0) c->grip = 0;
            }
        }

    advance:
        /* --- next piece (52C4) --- */
        if (++c->pos == len) {
            c->wraps++;
            c->pos = 0;
        }
        pc = &t->piece[piece_at(race, c->pos)];
        c->curve = pc->curve * 64;
        c->curve_ahead += t->piece[piece_at(race, c->pos + 8)].curve * 64 - c->curve;

        /* The first pass of the line is just after leaving the starting grid. */
        if (c->state == GPC_ST_RACING && c->wraps > 0 && c->pos == timing_line) {
            c->last_lap_ticks = c->lap_ticks;
            if (++c->lap_number > c->laps_total) c->state = GPC_ST_FINISHED;
            else c->lap_ticks = 0;
        }
        if (c->steps == 0) break;
    }

tail:
    if ((c->shift_drop & 0xFF) != 0) c->shift_drop = (c->shift_drop - 1) & 0xFF;   /* 533A */
}

/* ------------------------------------------------------------------ */
/* one tick                                                            */
/* ------------------------------------------------------------------ */
void gpc_car_tick(GpcCar *c, const GpcPhysTables *t, const GpcRaceTrack *race,
                  const GpcInput *in)
{
    unsigned bits = 0;

    if (in) {
        if (in->up)         bits |= 0x01;
        if (in->down)       bits |= 0x02;
        if (in->right)      bits |= 0x04;
        if (in->left)       bits |= 0x08;
        if (in->shift_up)   bits |= 0x10;
        if (in->shift_down) bits |= 0x20;
    }

    if (gpc_car_totaled(c)) return;
    if (c->ticks == 0) init_track_curves(c, t, race);
    if (c->state == GPC_ST_RACING) overrev(c, t);
    if (gpc_car_totaled(c)) return;

    steps_from_speed(c);                   /* 5151 */
    c->throttle = 0;
    c->steer_in = 0;
    gearbox(c, t, bits);                   /* 4E8F */
    steering(c);                           /* 3FD4 */
    if (c->engine_cut == 0) engine_tick(c, t);   /* 5012 */
    if (c->state == GPC_ST_RACING &&
        (c->lap_ticks != 0 || c->lap_number > 1 || c->speed != 0 || c->moving))
        c->lap_ticks++;
    track_steps(c, t, race);               /* 518F */
    if (!gpc_car_totaled(c)) coast(c, t);   /* 5415 */
    c->ticks++;
}

/* ------------------------------------------------------------------ */
/* accessors                                                           */
/* ------------------------------------------------------------------ */
double gpc_car_distance(const GpcCar *c, const GpcRaceTrack *race)
{
    return (double)c->wraps * (double)race->length + (double)c->pos
         - (double)GPC_TRACK_START + (double)c->frac / 256.0;
}

double gpc_car_lateral_right(const GpcCar *c)
{
    return -(double)c->lateral / (double)GPC_ROAD_HALF;
}

double gpc_car_yaw_right(const GpcCar *c)
{
    /* The high byte indexes DS:5D52, a sine table in degrees. */
    return -(double)s16(c->heading) * (3.141592653589793 / (180.0 * 256.0));
}

int gpc_car_speed_display(const GpcCar *c) { return (int)((c->speed >> 8) & 0xFF); }
int gpc_car_rpm(const GpcCar *c)           { return c->rpm; }

int gpc_car_on_road(const GpcCar *c)
{
    return c->lateral <= GPC_ROAD_HALF && c->lateral >= -GPC_ROAD_HALF;
}

int gpc_car_totaled(const GpcCar *c)
{
    return c->state == GPC_ST_RETIRED || c->state == GPC_ST_ENGINE ||
           c->state == GPC_ST_CRASH;
}

int gpc_car_piece(const GpcCar *c, const GpcRaceTrack *race)
{
    return piece_at(race, c->pos);
}