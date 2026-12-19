#include "../src/gpc_physics.h"

#include <stdio.h>
#include <string.h>

static int fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    return 1;
}

static int test_damage(GpcPhysTables *tables, const GpcRaceTrack *race)
{
    GpcCar car;
    GpcInput input;
    int pos, i;
    unsigned stopped_time;

    memset(&input, 0, sizeof(input));
    gpc_car_reset(&car, tables, 3, 0);
    car.health = 2 * tables->damage_by_skill[car.skill];
    car.lateral = GPC_ROAD_HALF + 1;
    car.speed = 0x8000;
    gpc_car_tick(&car, tables, race, &input);
    if (car.health != tables->damage_by_skill[car.skill] ||
        car.state != GPC_ST_RACING || !car.on_grass)
        return fail("grass wear did not reduce health");

    pos = car.pos;
    car.speed = 0x8000;
    car.frac = 0;
    gpc_car_tick(&car, tables, race, &input);
    if (car.health != 0 || car.state != GPC_ST_RETIRED || car.speed || car.pos != pos)
        return fail("exactly zero health did not stop the car");

    stopped_time = car.lap_ticks;
    input.up = input.shift_up = 1;
    for (i = 0; i < 3 * GPC_PHYS_HZ; i++) gpc_car_tick(&car, tables, race, &input);
    if (!gpc_car_totaled(&car) || car.health || car.speed || car.pos != pos ||
        car.lap_ticks != stopped_time)
        return fail("totaled car did not stay stopped");

    gpc_car_reset(&car, tables, 3, 1);
    if (car.health != tables->health_max || gpc_car_totaled(&car) ||
        car.lap_ticks != 0 || car.last_lap_ticks != 0 || car.lap_number != 1)
        return fail("race restart did not reset the damage and timing");

    tables->piece[0].type = 0x4D;
    car.pos = GPC_TIMING_LINE - 1;
    car.wraps = 1;
    car.lateral = GPC_ROAD_HALF + 1;
    car.speed = 0x8000;
    gpc_car_tick(&car, tables, race, &input);
    if (car.state != GPC_ST_CRASH || car.health || car.speed || car.lap_number != 1)
        return fail("barrier crash did not total the car before the timing line");

    gpc_car_reset(&car, tables, 3, 0);
    car.rpm = tables->rpm_upshift + 1;
    car.engine_damage = tables->engine_dmg_limit - car.damage_rate;
    gpc_car_tick(&car, tables, race, &input);
    if (car.state != GPC_ST_ENGINE || car.health || car.speed || car.rpm)
        return fail("engine failure did not total the car");
    tables->piece[0].type = 0;
    return 0;
}

static int test_track_and_speed(GpcPhysTables *tables, const GpcRaceTrack *race,
                                gpc_u8 *indices)
{
    GpcCar car;
    int first_lap = race->length + GPC_TIMING_LINE - GPC_TRACK_START;
    int saved_drag = tables->drag[0];
    int i;

    gpc_car_reset(&car, tables, 3, 0);
    gpc_car_tick(&car, tables, race, NULL);
    if (car.lap_ticks != 0) return fail("lap clock ran on the stationary grid");

    for (i = 1; i <= first_lap + 2 * race->length; i++) {
        car.speed = 0x8000;
        car.frac = 0;
        gpc_car_tick(&car, tables, race, NULL);
        if (i == first_lap - 1 && (car.lap_number != 1 || car.last_lap_ticks != 0))
            return fail("lap was counted before the timing line");
        if (i == first_lap && (car.pos != GPC_TIMING_LINE || car.lap_number != 2 ||
                               car.lap_ticks != 0 || car.last_lap_ticks != (unsigned)i))
            return fail("crossing the timing line did not record and reset the clock");
    }
    if (car.state != GPC_ST_FINISHED || car.lap_ticks != (unsigned)race->length ||
        car.last_lap_ticks != (unsigned)race->length)
        return fail("the final lap was not recorded");
    for (i = 0; i < 50; i++) gpc_car_tick(&car, tables, race, NULL);
    if (car.state != GPC_ST_FINISHED || car.lap_ticks != (unsigned)race->length ||
        car.last_lap_ticks != (unsigned)race->length)
        return fail("the lap clock did not freeze after the finish");

    for (i = -1; i <= 1; i += 2) {
        gpc_car_reset(&car, tables, 3, 0);
        car.speed = 0xD000;
        car.wheel = i * 0xE80;
        gpc_car_tick(&car, tables, race, NULL);
        if (car.skid != i) return fail("skid did not follow the turn direction");
    }

    indices[race->length - 1] = 1;
    indices[0] = 2;
    indices[1] = 3;
    indices[9] = 4;
    tables->piece[1].curve = 1;
    tables->piece[2].curve = 2;
    tables->piece[3].curve = -1;
    tables->piece[4].curve = 3;
    gpc_car_reset(&car, tables, 3, 0);
    car.pos = race->length - 1;
    car.speed = 0xC000;
    gpc_car_tick(&car, tables, race, NULL);
    if (car.pos != 1 || car.wraps != 1 || car.frac != 64 || car.heading != 3 * 64 ||
        car.curve != -64 || car.curve_ahead != 3 * 64)
        return fail("track seam dropped movement or used the wrong curves");

    tables->drag[0] = 1;
    gpc_car_reset(&car, tables, 3, 0);
    car.speed = 1;
    gpc_car_tick(&car, tables, race, NULL);
    tables->drag[0] = saved_drag;
    if (car.speed != 0) return fail("low-speed drag wrapped the speed to maximum");
    return 0;
}

int main(int argc, char **argv)
{
    GpcPhysTables tables;
    GpcRaceTrack race;
    GpcCar car;
    GpcInput input;
    gpc_u8 indices[64];
    unsigned expected_speed = 0;
    int expected_rpm = 800;
    int i;

    if (argc != 2 || gpc_phys_load(argv[1], &tables) != GPC_OK)
        return fail("expected a readable original GPEGA.EXE");
    memset(&race, 0, sizeof(race));
    memset(indices, 0, sizeof(indices));
    race.index = indices;
    race.length = sizeof(indices);
    memset(&input, 0, sizeof(input));

    gpc_car_reset(&car, &tables, 3, 1);
    input.up = 1;
    for (i = 0; i < 30; i++) {
        unsigned force, drag;
        force = tables.torque[expected_rpm >> 7] * (tables.ratio[1] >> 8);
        drag = tables.drag[expected_speed >> 10] * 32;
        expected_speed += ((force >> 1) - drag) >> 3;
        expected_rpm = (tables.ratio[1] >> 8) * (expected_speed >> 8);
        if (expected_rpm < 800) expected_rpm = 800;
        gpc_car_tick(&car, &tables, &race, &input);
        if (car.gear != 1 || car.speed != expected_speed || car.rpm != expected_rpm) {
            fprintf(stderr, "tick %d: gear %d, speed %u/%u, RPM %d/%d\n",
                    i + 1, car.gear, car.speed, expected_speed, car.rpm, expected_rpm);
            return fail("automatic launch differs from original first-gear acceleration");
        }
        if (i == 1 && gpc_car_distance(&car, &race) <= 0)
            return fail("automatic launch did not advance within two ticks");
    }

    gpc_car_reset(&car, &tables, 3, 0);
    for (i = 0; i < 5; i++) gpc_car_tick(&car, &tables, &race, &input);
    if (car.gear != 0 || car.speed != 0 || car.rpm <= 800)
        return fail("manual launch did not remain in neutral");

    for (i = 0; i <= 1; i++) {
        gpc_car_reset(&car, &tables, 3, i);
        car.gear = 4;
        car.shifting = car.clutch = car.shift_lock = 1;
        gpc_car_respawn(&car, &tables);
        if (car.gear != i || car.ratio != tables.ratio[i] ||
            car.lever_x != tables.lever_x[i] || car.lever_tx != car.lever_x ||
            car.lever_y != tables.lever_y[i] || car.lever_ty != car.lever_y ||
            car.shifting || car.clutch || car.shift_lock)
            return fail("respawn did not restore the selected starting gear");
    }

    gpc_car_reset(&car, &tables, 3, 0);
    car.gear = 1;
    car.ratio = tables.ratio[1];
    car.clutch = 1;
    car.throttle = 1;
    car.steer_in = 1;
    input.up = 1;
    input.left = 1;
    gpc_car_tick(&car, &tables, &race, &input);
    if (car.clutch != 0 || car.throttle != 0 || car.steer_in != 0)
        return fail("clutch release retained controls from the previous tick");

    gpc_car_reset(&car, &tables, 3, 0);
    car.shifting = 1;
    car.clutch = 1;
    car.lever_tx = car.lever_x + 24;
    car.throttle = 1;
    car.steer_in = -1;
    gpc_car_tick(&car, &tables, &race, &input);
    if (car.shifting != 1 || car.throttle != 0 || car.steer_in != 0)
        return fail("shift animation retained controls from the previous tick");

    gpc_car_reset(&car, &tables, 3, 0);
    car.speed = 0x8000;
    car.heading = -32768;
    memset(&input, 0, sizeof(input));
    gpc_car_tick(&car, &tables, &race, &input);
    if (car.lateral != -tables.sine[128] || tables.sine[128] != 53)
        return fail("signed-byte angle -128 used the wrong lookup entry");

    gpc_car_reset(&car, &tables, 3, 0);
    car.rpm = 10000;
    car.engine_damage = 30000;
    gpc_car_tick(&car, &tables, &race, &input);
    if (car.engine_damage != 2232)
        return fail("engine damage recovery did not match the original arithmetic");

    memset(tables.piece, 0, sizeof(tables.piece));
    if (test_damage(&tables, &race) || test_track_and_speed(&tables, &race, indices))
        return 1;
    puts("launch, gearbox, car damage, lap timing and track seam verified");
    return 0;
}
