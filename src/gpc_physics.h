/*
 * gpc_physics.h - car physics recovered from GPEGA.EXE
 *
 * A partial port of the original's per-tick car model.  The following details
 * were read from the executable (addresses in [brackets] are DS offsets of the
 * original variables, "code" addresses are Ghidra/packed-image offsets):
 *
 *  TICK RATE        The PIT is programmed with divisor 0x2E9C (11932) = 100 Hz,
 *                   the timer routine runs the game logic every 10th interrupt
 *                   (divider DS:5F00 = 10) => 10 ticks per second.   [VERIFIED]
 *                   Call gpc_car_tick() at GPC_PHYS_HZ and interpolate for display.
 *
 *  ORDER PER TICK   (timer routine 4D89 runtime / 4D7D Ghidra)
 *                   5482 engine over-rev damage -> 635b (AI/cars, not ported)
 *                   -> 4DC4: 5151 (steps from speed), input + gearbox (4E8F) +
 *                   steering (3FD4), 5012 engine/speed, 518F track steps and
 *                   lateral dynamics, 288C statistics -> 5415 coasting/skid decel.
 *
 *  INPUT            direction nibble: 1 up, 2 down, 4 RIGHT, 8 LEFT (numeric keypad
 *                   keys in 74C6).  Shift up = Space or A, shift down = Enter or Z.
 *                   The nibble indexes DS:08F4 -> code, then DS:5F49 (steer, +1 =
 *                   LEFT) and DS:5F58 (throttle: +1 accelerate, -1 brake).
 *
 *  UNITS            speed [5EEE]: 16-bit; the HUD shows speed>>8 (0..~204).
 *                   rpm [5EE2]: 800 (idle) .. 12300; HUD needle = rpm>>6.
 *                   Track position advances (speed>>7)*1.5/256 steps per tick.
 *
 *  SIGN CONVENTION  The original's lateral state is "positive = LEFT of the road
 *                   centre", heading [5FDA] "positive = car points LEFT of the road
 *                   tangent".  Road curve positive = RIGHT turn (checked against all
 *                   8 minimap outlines).  gpc_car_* accessors below convert to
 *                   "positive = RIGHT" for the renderer.
 *
 *  NOT PORTED (yet): AI cars, car-to-car collisions (654C), slipstream, the
 *                   autopilot/demo mode ([8B7E]) and the pause state ([004A]).
 *
 * C89, no SDL dependency.
 */
#ifndef GPC_PHYSICS_H
#define GPC_PHYSICS_H

#include "gpc_assets.h"
#include "gpc_exe.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GPC_PHYS_HZ        10          /* game ticks per second              */
#define GPC_ROAD_HALF      0x460       /* |lateral| <= this is on the road   */
#define GPC_LATERAL_LIMIT  0x1180      /* hard clamp of the lateral position */
#define GPC_MAX_GEAR_SLOTS 6           /* gear 0 (neutral) .. 5              */

/* Car states ([5EF0]) */
enum {
    GPC_ST_RACING   = 0,
    GPC_ST_MENU     = 1,
    GPC_ST_RETIRED  = 2,               /* health ran out (damage options)    */
    GPC_ST_ENGINE   = 3,               /* engine blown by over-revving       */
    GPC_ST_CRASH    = 4,               /* hit a barrier piece (type >= 0x4D) */
    GPC_ST_FINISHED = 7                /* race distance completed            */
};

/* Constant tables, read from the executable's data segment. */
typedef struct GpcPhysTables {
    int torque[97];                    /* DS:5730  engine force vs rpm>>7     */
    int ratio[GPC_MAX_GEAR_SLOTS];     /* DS:5722  word per gear (hi byte used) */
    int drag[64];                      /* DS:5F65  drag vs (speed>>8)>>2      */
    int sine[129];                     /* DS:5D52  lookup for |signed byte|   */
    int steer_tab[16];                 /* DS:5F49  signed, +1 = left          */
    int thr_tab[16];                   /* DS:5F58  signed                     */
    int dir_code[16];                  /* DS:08F4  direction nibble -> code   */
    int shift_dir[4];                  /* DS:5F61  signed gear step           */
    int lever_x[GPC_MAX_GEAR_SLOTS];   /* DS:57A6  gear-lever animation       */
    int lever_y[GPC_MAX_GEAR_SLOTS];   /* DS:57A8                             */
    int max_gear;                      /* DS:570C                             */
    int rpm_upshift;                   /* DS:570E  auto upshift / damage rpm  */
    int rpm_max;                       /* DS:5710                             */
    int engine_dmg_limit;              /* DS:5712                             */
    int grip;                          /* DS:5716  (-> 5714)                  */
    int brake;                         /* DS:571A  (-> 5718)                  */
    int skid_demand;                   /* DS:571E  (-> 571C)                  */
    int rpm_downshift;                 /* DS:5720  auto downshift rpm         */
    int health_max;                    /* DS:033C                             */
    int damage_by_skill[5];            /* DS:0948                             */
    GpcPiece piece[GPC_PIECES];        /* DS:1F5C  (curve, type, flags)       */
} GpcPhysTables;

/* Load the tables from the (EXEPACK-packed) GPEGA.EXE. */
int gpc_phys_load(const char *exe_path, GpcPhysTables *t);

/* Raw player input for one tick. */
typedef struct GpcInput {
    int up, down;                      /* accelerate / brake                  */
    int left, right;                   /* steering                            */
    int shift_up, shift_down;          /* manual gearbox (held)               */
} GpcInput;

typedef struct GpcCar {
    /* --- engine / gearbox --- */
    unsigned speed;                    /* [5EEE]                              */
    int rpm;                           /* [5EE2]                              */
    int gear;                          /* [5F3B] 0 = neutral                  */
    int ratio;                         /* [5EDE] ratio word of current gear   */
    int clutch;                        /* [5F3A]                              */
    int shifting;                      /* [5F3D] lever animation running      */
    int shift_lock;                    /* [5F3E] shift key must be released   */
    int lever_x, lever_y;              /* [5F40],[5F42]                       */
    int lever_tx, lever_ty;            /* [5F44],[5F46]                       */
    int shift_drop;                    /* [5EB4] transient after a shift      */
    int throttle;                      /* [5F3C] -1 brake, 0, +1              */
    int steer_in;                      /* [5FD8] +1 = LEFT                    */
    int engine_cut;                    /* [5EF2] 0xFF = engine dead           */
    int engine_damage;                 /* [0952]                              */
    /* --- chassis (original sign: positive = LEFT) --- */
    int wheel;                         /* [5FD4] steering angle, +-0xE80      */
    int wheel_eff;                     /* [5FDE] grip-limited angle           */
    int heading;                       /* [5FDA] 16-bit angle vs road tangent */
    int lateral;                       /* [5ED2] position across the road     */
    int curve;                         /* [5FE0] current piece curve * 64     */
    int curve_ahead;                   /* [5FD6] look-ahead curve sum         */
    int skid;                          /* [047A]                              */
    int demand;                        /* [9CF6] centripetal demand           */
    /* --- track progress --- */
    int pos;                           /* piece index in the track ring      */
    int frac;                          /* [5EBC] 0..255                       */
    int steps;                         /* [0904] steps still to do this tick  */
    int moving;                        /* [5F48]                              */
    int wraps;                         /* [5EC2] completed trips round the ring */
    int lap_number;                    /* [0290] starts at 1                  */
    int laps_total;                    /* [96E4]                              */
    unsigned lap_ticks;               /* time on the current lap             */
    unsigned last_lap_ticks;          /* time on the last completed lap      */
    /* --- status --- */
    int state;                         /* [5EF0]                              */
    int health;                        /* [9BD4]                              */
    int brake_power;                   /* [5718]                              */
    int grip;                          /* [5714]                              */
    int skid_demand;                   /* [571C]                              */
    /* --- options --- */
    int automatic;                     /* [006C] automatic gearbox (default 1)*/
    int skill;                         /* [006A] 0 = no damage / no spin      */
    int damage_rate;                   /* [033E] over-rev / wear rate (0 off) */
    int engine_on;                     /* [96CE]                              */
    /* --- bookkeeping --- */
    unsigned ticks;                    /* number of simulated ticks           */
    int dir_code;                      /* [08F1] last direction code          */
    int on_grass;                      /* set when the last step left the road */
    int sound_skid;                    /* [80F6]-like flags for audio         */
} GpcCar;

/* Grid at idle: first gear for automatic, neutral for manual transmission. */
void gpc_car_reset(GpcCar *c, const GpcPhysTables *t, int laps_total,
                    int automatic);

/* Respawn at road centre with the selected transmission's starting gear. */
void gpc_car_respawn(GpcCar *c, const GpcPhysTables *t);

/* One 10 Hz game tick.  race = decoded circuit (piece indices). */
void gpc_car_tick(GpcCar *c, const GpcPhysTables *t, const GpcRaceTrack *race,
                  const GpcInput *in);

/* ---- accessors for the renderer / HUD (positive = RIGHT unless noted) ---- */

/* Continuous position in pieces since the start piece (counts laps). */
double gpc_car_distance(const GpcCar *c, const GpcRaceTrack *race);
/* Lateral offset from the road centre as a fraction of the road half-width
 * (-1..+1 is the asphalt, positive = right). */
double gpc_car_lateral_right(const GpcCar *c);
/* Car yaw relative to the road tangent in radians, positive = pointing right. */
double gpc_car_yaw_right(const GpcCar *c);
int    gpc_car_speed_display(const GpcCar *c);   /* speed>>8, what the HUD shows */
int    gpc_car_rpm(const GpcCar *c);
int    gpc_car_on_road(const GpcCar *c);
int    gpc_car_totaled(const GpcCar *c);
/* Piece the car is on (index into the piece table). */
int    gpc_car_piece(const GpcCar *c, const GpcRaceTrack *race);

#ifdef __cplusplus
}
#endif
#endif