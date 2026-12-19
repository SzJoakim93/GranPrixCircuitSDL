#include "../src/gpc_physics.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    GpcExeData exe;
    GpcPhysTables tables;
    GpcInput input;
    int r;

    if (argc != 2 || gpc_exe_load(argv[1], &exe) != GPC_OK) {
        fprintf(stderr, "expected a readable original GPEGA.EXE\n");
        return 1;
    }
    if (gpc_phys_load(argv[1], &tables) != GPC_OK) {
        fprintf(stderr, "cannot load original physics tables\n");
        gpc_exe_free(&exe);
        return 1;
    }
    memset(tables.piece, 0, sizeof(tables.piece));
    memset(&input, 0, sizeof(input));
    for (r = 0; r < GPC_RACES; r++) {
        const GpcRaceTrack *race = &exe.race[r];
        GpcCar car;
        int ticks = 0, first;
        int expected_first = race->length + GPC_TIMING_LINE - GPC_TRACK_START;

        gpc_car_reset(&car, &tables, 3, 0);
        car.automatic = 0;
        while (car.lap_number < 2 && ticks <= expected_first) {
            car.speed = 0x8000;
            car.frac = 0;
            gpc_car_tick(&car, &tables, race, &input);
            ticks++;
        }
        first = ticks;
        while (car.lap_number < 3 && ticks <= first + race->length) {
            car.speed = 0x8000;
            car.frac = 0;
            gpc_car_tick(&car, &tables, race, &input);
            ticks++;
        }
        if (first != expected_first || ticks - first != race->length ||
            car.lap_number != 3 || car.last_lap_ticks != (unsigned)race->length) {
            fprintf(stderr, "%s: lap was not recorded at the timing line\n", race->name);
            gpc_exe_free(&exe);
            return 1;
        }
        printf("%s: %d indexed pieces; %d first-lap and %d subsequent-lap steps\n",
               race->name, race->length, first, ticks - first);
    }
    gpc_exe_free(&exe);
    return 0;
}
