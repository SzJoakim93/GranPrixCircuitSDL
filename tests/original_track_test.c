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

        gpc_car_reset(&car, &tables, 3, 0);
        car.automatic = 0;
        while (car.lap_number < 2 && ticks <= race->length + 14) {
            car.speed = 0x8000;
            car.frac = 0;
            gpc_car_tick(&car, &tables, race, &input);
            ticks++;
        }
        first = ticks;
        while (car.lap_number < 3 && ticks <= first + race->length + 1) {
            car.speed = 0x8000;
            car.frac = 0;
            gpc_car_tick(&car, &tables, race, &input);
            ticks++;
        }
        if (first != race->length + 14 || ticks - first != race->length + 1 ||
            car.lap_number != 3) {
            fprintf(stderr, "%s: lap timing does not match the original\n", race->name);
            gpc_exe_free(&exe);
            return 1;
        }
        printf("%s: %d indexed pieces; %d first-lap and %d subsequent-lap steps\n",
               race->name, race->length, first, ticks - first);
    }
    gpc_exe_free(&exe);
    return 0;
}
