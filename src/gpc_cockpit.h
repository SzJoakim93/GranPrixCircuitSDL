#ifndef GPC_COCKPIT_H
#define GPC_COCKPIT_H

#include "gpc_render.h"
#include "gpc_physics.h"

typedef struct GpcCockpitSprite {
    GpcShapeHeader shape;
    gpc_u8 *pixels;
} GpcCockpitSprite;

typedef struct GpcMirror {
    int x, y, w, h;
    gpc_u8 aperture[GPC_SCREEN_W * 32];
} GpcMirror;

typedef struct GpcCockpit {
    GpcCockpitSprite dash, inst, bend, bend_mask, wheel[4], hands[4], hand_mask[4];
    GpcCockpitSprite dot, dot_mask, damage, damage_mask, scenery[8][4];
    GpcMirror mirror[2];
    int wheel_frame;
} GpcCockpit;

/* Scenery archives are loaded beside CAR*.PES; shared sprites use XTRACKA.PES. */
int gpc_cockpit_load(GpcCockpit *c, const char *car_path, const char *shared_path);
void gpc_cockpit_free(GpcCockpit *c);
void gpc_cockpit_tick(GpcCockpit *c, const GpcCar *car);
void gpc_cockpit_background(const GpcCockpit *c, GpcCanvas *canvas, int race,
                            double heading);
void gpc_cockpit_draw(const GpcCockpit *c, gpc_u8 *frame, const gpc_u8 *rear,
                      const GpcCar *car, const GpcPhysTables *tables,
                      const GpcExeData *exe);

#endif
