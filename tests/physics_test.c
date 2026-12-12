#include "../src/gpc_physics.h"

#include <stdio.h>
#include <string.h>

static int fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    return 1;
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
    gpc_car_reset(&car, &tables, 3, 0);
    car.pos = race.length - 1;
    for (i = 0; i < 35; i++) {
        car.speed = 0x8000;
        car.frac = 0;
        gpc_car_tick(&car, &tables, &race, &input);
        if (i == 0 && (car.pos != race.length || car.wraps != 0))
            return fail("track padding position was skipped");
        if (i == 1 && (car.pos != 0 || car.wraps != 1 || car.lap_countdown != 33))
            return fail("track wrap or timing-line countdown was incorrect");
        if (i == 33 && car.lap_number != 1)
            return fail("lap was counted before the timing line");
    }
    if (car.pos != 33 || car.lap_number != 2)
        return fail("lap was not counted at the timing line");
    puts("original launch acceleration, gearbox and physics regressions verified");
    return 0;
}
