/*
 * gpc_render.h - pseudo-3D road renderer
 *
 * C89, no SDL dependency.  Draws into an 8-bit canvas of EGA colour indices
 * (0..15); the caller maps them to a palette (gpc_ega_palette) and blits.
 *
 * Gameplay uses the original road-relative projection (gpc_camera_on_road);
 * world cameras remain for demos. Elevations and scenery are not exact ports.
 *
 * Resolution: the original game renders 320x200 and keeps the 3D view above
 * the dashboard (clip bottom = 111, verified in the original code, 1000:4ce8).
 * The original engine is integer/table based; this renderer interpolates the
 * depth table in double precision for smooth movement.
 */
#ifndef GPC_RENDER_H
#define GPC_RENDER_H

#include "gpc_assets.h"
#include "gpc_exe.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GPC_SCREEN_W   320
#define GPC_SCREEN_H   200
#define GPC_VIEW_H     111     /* 3D viewport height = dashboard top       */
#define GPC_HORIZON_Y   72     /* original road horizon                    */

/* EGA colour indices used by the renderer */
enum {
    GPC_C_BLACK = 0, GPC_C_GREEN = 2, GPC_C_RED = 4, GPC_C_DKGRAY = 8,
    GPC_C_CYAN_LT = 11, GPC_C_RED_LT = 12, GPC_C_WHITE = 15
};

/* ---- track ---- */
typedef struct GpcSeg {
    double x, y, z;            /* centre line point                         */
    double off_x, off_z;       /* half road width vector (perpendicular)    */
    double heading;            /* rotateY used to create it (for demos)     */
    int    shakers;            /* rumble strips instead of white border     */
    int    tunnel;
    int    valid;              /* 0 for the seed segment (no width yet)     */
} GpcSeg;

typedef struct GpcTrack {
    GpcSeg *seg;
    int count, cap;
} GpcTrack;

int  gpc_track_init(GpcTrack *t);          /* seed segment at (0,0,-200)    */
void gpc_track_free(GpcTrack *t);
/* Same maths as addSegment() in index.html. */
int  gpc_track_add(GpcTrack *t, double rot_y, double rot_x, int shakers, int tunnel);

/* Same as gpc_track_add but without the integer floor() of the JS prototype
 * (floor biases positions by up to one unit per segment, which adds up over a
 * 1500-segment lap). */
int  gpc_track_add_exact(GpcTrack *t, double rot_y, double rot_x, int shakers, int tunnel);

/*
 * Build the segment list of a decoded circuit (gpc_exe.h): one segment per
 * position, heading += curve * 2*pi/1024, rumble strips where the piece curve
 * is non-zero. Starts at GPC_TRACK_START and includes the entire circuit,
 * wrapping through positions 0..GPC_TRACK_START-1.
 * Hills and tunnels are not applied yet (their piece flags are not decoded).
 */
int  gpc_track_from_race(GpcTrack *t, const GpcExeData *d, int race);
int  gpc_piece_has_shakers(const GpcPiece *p);
/* Reverse the road's pieces/curves, with a wrapped tail for the mirrors. */
int  gpc_track_reverse(GpcTrack *out, const GpcTrack *t);

/* ---- camera ---- */
#define GPC_ROAD_SLOTS 39      /* original draws 39 pieces beyond the car   */

typedef struct GpcCamera {
    double x, y, z;
    double rot_y, rot_x;       /* rot_y = -heading when facing along a segment */
    /* Set only by gpc_camera_on_road (original road-relative projection). */
    const GpcTrack *road;
    double road_pos;
    int road_count;
    double road_p[GPC_ROAD_SLOTS + 3];
    double road_x[GPC_ROAD_SLOTS + 3];
    double road_sin[GPC_ROAD_SLOTS + 3];
} GpcCamera;

/* ---- canvas ---- */
typedef struct GpcCanvas {
    gpc_u8 *pix;
    int pitch, w, h;
    int clip_x0, clip_y0, clip_x1, clip_y1;   /* [x0,x1) x [y0,y1)         */
} GpcCanvas;

/* Wrap an existing buffer; clip defaults to the 3D viewport (0,0,w,111). */
void gpc_canvas_init(GpcCanvas *c, gpc_u8 *pix, int pitch, int w, int h);

/* Sky above the horizon and ground below it, inside the clip rectangle. */
void gpc_draw_background(GpcCanvas *c, gpc_u8 sky, gpc_u8 ground);
/* Road, kerbs/rumble strips and centre dashes. */
void gpc_draw_road(GpcCanvas *c, const GpcTrack *t, const GpcCamera *cam);
/* Tunnel walls and roof. */
void gpc_draw_tunnel(GpcCanvas *c, const GpcTrack *t, const GpcCamera *cam);

/* Painter's-order versions for a window of segments: draw segment indices
 * last..first, i.e. FAR to NEAR (the original draws about 39 strips this way). */
void gpc_draw_road_range(GpcCanvas *c, const GpcTrack *t, const GpcCamera *cam,
                         int first, int last);
void gpc_draw_tunnel_range(GpcCanvas *c, const GpcTrack *t, const GpcCamera *cam,
                           int first, int last);

/* Camera standing on the centre line at fractional segment position `pos`
 * (>= 1), looking along the direction of travel. */
GpcCamera gpc_camera_on_track(const GpcTrack *t, double pos);

/* Original road-relative camera (1000:FFC8).  `pos` is as above; `lateral`
 * [5ED2] and `heading` [5FDA] use the physics units, positive = left.  Steering
 * pans the road without rotating the depth rows; curves accumulate per piece. */
GpcCamera gpc_camera_on_road(const GpcTrack *t, double pos, double lateral,
                             double heading);

/* Heading units the road has turned by `pos` (curve * 64 per completed piece,
 * plus the current piece's share of its curve).  Interpolate
 * heading - gpc_road_turn(pos) between ticks: physics applies whole-piece
 * curve steps, while gpc_camera_on_road fades them in by distance. */
double gpc_road_turn(const GpcTrack *t, double pos);


/* ---- hooks for objects standing in the world (signs, gantry, ...) ---- */

/* Called after segment `seg` of the road has been drawn, so that things placed
 * on that segment are covered correctly by the nearer segments drawn later. */
typedef void (*GpcSegmentHook)(void *user, GpcCanvas *c, const GpcCamera *cam, int seg);

/* Like gpc_draw_road_range (far to near) but calls `hook` after every segment. */
void gpc_draw_road_range_hook(GpcCanvas *c, const GpcTrack *t, const GpcCamera *cam,
                              int first, int last, GpcSegmentHook hook, void *user);

/* Project a world point.  Returns 1 and fills sx, sy (screen pixels) and depth
 * (distance along the view axis) when the point is inside the depth range. */
int  gpc_project_point(const GpcCamera *cam, const double p[3],
                       double *sx, double *sy, double *depth);

/* Fill a flat quad given in world coordinates (clipped like the road). */
void gpc_draw_world_quad(GpcCanvas *c, const GpcCamera *cam,
                         const double a[3], const double b[3],
                         const double d[3], const double e[3], gpc_u8 color);

#ifdef __cplusplus
}
#endif
#endif