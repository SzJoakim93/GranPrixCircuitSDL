/*
 * gpc_render.h - pseudo-3D road renderer (C port of the project's index.html)
 *
 * C89, no SDL dependency.  Draws into an 8-bit canvas of EGA colour indices
 * (0..15); the caller maps them to a palette (gpc_ega_palette) and blits.
 *
 * Geometry model = the JavaScript prototype: the track is a list of
 * segments (position + heading + slope), each rendered as flat quads that are
 * transformed into camera space, clipped against the near plane, projected
 * and rasterised as horizontal spans.
 *
 * Resolution: the original game renders 320x200 and keeps the 3D view above
 * the dashboard (clip bottom = 111, verified in the original code, 1000:4ce8).
 * The JS prototype is 640x400, i.e. exactly 2x, so FOV and CY are halved here
 * (FOV 400 -> 200, CY 0.65*400 -> 130) and the picture is identical.
 *
 * Uses double precision for now (parity with the JS version).  The original
 * engine is integer/table based; converting to fixed point is a later step.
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
#define GPC_HORIZON_Y   73     /* ground starts here (JS: 146 / 2)         */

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

/* ---- camera ---- */
typedef struct GpcCamera {
    double x, y, z;
    double rot_y, rot_x;       /* rot_y = -heading when facing along a segment */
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


/* ---- hooks for objects standing in the world (signs, gantry, ...) ---- */

/* Called after segment `seg` of the road has been drawn, so that things placed
 * on that segment are covered correctly by the nearer segments drawn later. */
typedef void (*GpcSegmentHook)(void *user, GpcCanvas *c, const GpcCamera *cam, int seg);

/* Like gpc_draw_road_range (far to near) but calls `hook` after every segment. */
void gpc_draw_road_range_hook(GpcCanvas *c, const GpcTrack *t, const GpcCamera *cam,
                              int first, int last, GpcSegmentHook hook, void *user);

/* Project a world point.  Returns 1 and fills sx, sy (screen pixels) and depth
 * (distance along the view axis) when the point is in front of the near plane. */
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