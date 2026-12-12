/*
 * gpc_render.c - see gpc_render.h.  C89, needs -lm.
 * Polygon renderer using the original game's road-depth and width tables.
 */
#include "gpc_render.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define ROAD_WIDTH             330.0
#define CENTRAL_SIGNAL_LENGTH    0.035
#define BORDER_SIGNAL_LENGTH     1.08
#define SHAKER_LENGTH            1.24
#define SEG_LEN                120.0
#define TUNNEL_HEIGHT          100.0
#define DRAW_DIST             5000.0
#define NEAR                     5.0
#define FAR_DEPTH              (39.0 * SEG_LEN)
#define CX    160.0
#define CAMERA_HEIGHT 50.0
/* DS:0560 lateral scale times (depth + 1347) is 19.404e6 at drawn slots. */
#define ROAD_PERSPECTIVE 19404000.0
#define ROAD_DEPTH_ORIGIN 1347.0
#define ROAD_ANGLE_LIMIT 0x5800

/* DS:742C, entries 1..40: screen row at the car and each piece ahead. */
static const int road_rows[40] = {
    111,104,99,95,92,90,88,86,85,84,83,82,81,80,79,79,78,78,77,77,
    77,76,76,76,75,75,75,75,74,74,74,74,74,73,73,73,73,73,73,72
};

/* Cumulative DS:0500 distances, from the car through the next 39 pieces. */
static const int road_depths[40] = {
    0,262,522,799,1067,1286,1549,1871,2060,2273,2514,2790,3108,3479,3689,
    3918,4169,4445,4624,4881,5089,5311,5632,5894,6128,6377,6643,6928,7171,
    7429,7703,7995,8306,8470,8815,8997,9815,10017,10446,11746
};

typedef struct V3 { double x, y, z; } V3;
typedef struct V2 { double x, y; } V2;

static const gpc_u8 shaker_colors[4] = {
    GPC_C_WHITE, GPC_C_RED, GPC_C_WHITE, GPC_C_RED_LT
};

/* ------------------------------------------------------------------ */
/* track                                                               */
/* ------------------------------------------------------------------ */
int gpc_track_init(GpcTrack *t)
{
    t->cap = 64;
    t->count = 1;
    t->seg = (GpcSeg *)calloc((size_t)t->cap, sizeof(GpcSeg));
    if (!t->seg) { t->cap = t->count = 0; return GPC_ERR_NOMEM; }
    t->seg[0].z = -200.0;       /* x = y = 0, no width: as in the JS seed */
    t->seg[0].valid = 0;
    return GPC_OK;
}

void gpc_track_free(GpcTrack *t)
{
    free(t->seg);
    t->seg = NULL;
    t->count = t->cap = 0;
}

static int track_add(GpcTrack *t, double rot_y, double rot_x, int shakers, int tunnel, int exact)
{
    const GpcSeg *p;
    GpcSeg *s;

    if (t->count >= t->cap) {
        int ncap = t->cap * 2;
        GpcSeg *n = (GpcSeg *)realloc(t->seg, (size_t)ncap * sizeof(GpcSeg));
        if (!n) return GPC_ERR_NOMEM;
        t->seg = n;
        t->cap = ncap;
    }
    p = &t->seg[t->count - 1];
    s = &t->seg[t->count];
    if (exact) {
        s->z = p->z + SEG_LEN * cos(rot_y);
        s->x = p->x + SEG_LEN * sin(rot_y);
        s->y = p->y + SEG_LEN * sin(rot_x);
    } else {
        s->z = p->z + floor(SEG_LEN * cos(rot_y));
        s->x = p->x + floor(SEG_LEN * sin(rot_y));
        s->y = p->y + floor(SEG_LEN * sin(rot_x));
    }
    s->off_x = ROAD_WIDTH * cos(rot_y);
    s->off_z = ROAD_WIDTH * sin(-rot_y);
    s->heading = rot_y;
    s->shakers = shakers;
    s->tunnel = tunnel;
    s->valid = 1;
    t->count++;
    return GPC_OK;
}

int gpc_track_add(GpcTrack *t, double rot_y, double rot_x, int shakers, int tunnel)
{
    return track_add(t, rot_y, rot_x, shakers, tunnel, 0);
}

int gpc_track_add_exact(GpcTrack *t, double rot_y, double rot_x, int shakers, int tunnel)
{
    return track_add(t, rot_y, rot_x, shakers, tunnel, 1);
}

int gpc_piece_has_shakers(const GpcPiece *p)
{
    return p != NULL && p->curve != 0;
}

int gpc_track_from_race(GpcTrack *t, const GpcExeData *d, int race)
{
    const GpcRaceTrack *r;
    double heading = 0.0;
    int i, rc;

    if (race < 0 || race >= GPC_RACES) return GPC_ERR_BADFORMAT;
    r = &d->race[race];
    rc = gpc_track_init(t);
    if (rc != GPC_OK) return rc;
    for (i = 0; i < r->length; i++) {
        int pos = (GPC_TRACK_START + i) % r->length;
        const GpcPiece *p = &d->piece[r->index[pos]];
        heading += (double)p->curve * GPC_CURVE_UNIT_RAD;
        rc = gpc_track_add_exact(t, heading, 0.0, gpc_piece_has_shakers(p), 0);
        if (rc != GPC_OK) { gpc_track_free(t); return rc; }
    }
    return GPC_OK;
}

/* ------------------------------------------------------------------ */
/* canvas                                                              */
/* ------------------------------------------------------------------ */
void gpc_canvas_init(GpcCanvas *c, gpc_u8 *pix, int pitch, int w, int h)
{
    c->pix = pix;
    c->pitch = pitch;
    c->w = w;
    c->h = h;
    c->clip_x0 = 0;
    c->clip_y0 = 0;
    c->clip_x1 = w;
    c->clip_y1 = (h < GPC_VIEW_H) ? h : GPC_VIEW_H;
}

static void fill_rows(GpcCanvas *c, int y0, int y1, gpc_u8 color)
{
    int y;
    if (y0 < c->clip_y0) y0 = c->clip_y0;
    if (y1 > c->clip_y1) y1 = c->clip_y1;
    for (y = y0; y < y1; y++)
        memset(c->pix + y * c->pitch + c->clip_x0, color,
               (size_t)(c->clip_x1 - c->clip_x0));
}

void gpc_draw_background(GpcCanvas *c, gpc_u8 sky, gpc_u8 ground)
{
    fill_rows(c, 0, GPC_HORIZON_Y, sky);
    fill_rows(c, GPC_HORIZON_Y, c->clip_y1, ground);
}

/* ------------------------------------------------------------------ */
/* camera transform / clip / project                                   */
/* ------------------------------------------------------------------ */
typedef struct Ctx {
    GpcCanvas *cv;
    const GpcCamera *cam;
    double cry, sry, crx, srx;     /* cos/sin of the camera angles */
} Ctx;

static void ctx_init(Ctx *k, GpcCanvas *cv, const GpcCamera *cam)
{
    k->cv = cv;
    k->cam = cam;
    k->cry = cos(cam->rot_y);  k->sry = sin(cam->rot_y);
    k->crx = cos(cam->rot_x);  k->srx = sin(cam->rot_x);
}

static V3 to_camera(const Ctx *k, V3 p)
{
    V3 v, r;
    v.x = p.x - k->cam->x;
    v.y = p.y - k->cam->y;
    v.z = p.z - k->cam->z;
    /* rotateY */
    r.x = v.x * k->cry + v.z * k->sry;
    r.y = v.y;
    r.z = -v.x * k->sry + v.z * k->cry;
    v = r;
    /* rotateX */
    r.x = v.x;
    r.y = v.y * k->crx - v.z * k->srx;
    r.z = v.y * k->srx + v.z * k->crx;
    return r;
}

static V3 depth_intersect(V3 a, V3 b, double depth)
{
    V3 r;
    double t = (depth - a.z) / (b.z - a.z);
    r.x = a.x + (b.x - a.x) * t;
    r.y = a.y + (b.y - a.y) * t;
    r.z = depth;
    return r;
}

/* Sutherland-Hodgman against one depth plane. */
static int clip_depth(const V3 *in, int n, V3 *out, double depth, int near_plane)
{
    int i, m = 0;
    for (i = 0; i < n; i++) {
        V3 a = in[i];
        V3 b = in[(i + 1) % n];
        int a_in = near_plane ? a.z >= depth : a.z <= depth;
        int b_in = near_plane ? b.z >= depth : b.z <= depth;
        if (a_in) out[m++] = a;
        if (a_in != b_in) out[m++] = depth_intersect(a, b, depth);
    }
    return m;
}

static V2 project_camera(V3 v)
{
    double distance = v.z / SEG_LEN;
    int i = (int)distance;
    double row, scale;
    V2 p;

    if (i >= 39) {
        row = road_rows[39];
    } else {
        double f = distance - i;
        row = road_rows[i] + (road_rows[i + 1] - road_rows[i]) * f;
    }
    /* DS:04C0: half-road width is six pixels per row below row 70. */
    scale = 6.0 * (row - 70.0) / ROAD_WIDTH;
    p.x = CX + v.x * scale;
    p.y = row - (v.y + CAMERA_HEIGHT) * scale;
    return p;
}

static double road_depth(double p)
{
    int i;
    if (p <= 0.0) return 0.0;
    if (p >= GPC_ROAD_SLOTS) return road_depths[GPC_ROAD_SLOTS];
    i = (int)p;
    return road_depths[i] + (road_depths[i + 1] - road_depths[i]) * (p - i);
}

static double road_lateral(const GpcCamera *cam, double p)
{
    int n;
    for (n = 1; n < cam->road_count - 1 && p > cam->road_p[n]; n++) {}
    return cam->road_x[n - 1] +
           cam->road_sin[n] * (road_depth(p) - road_depth(cam->road_p[n - 1]));
}

/* v.x = lateral in road half-widths, v.y = height, v.z = pieces ahead. */
static V2 project_road(const GpcCamera *cam, V3 v)
{
    double scale = ROAD_PERSPECTIVE / (road_depth(v.z) + ROAD_DEPTH_ORIGIN);
    double row = 68.0 + scale / 335.0;
    double half = 6.0 * (row - 70.0);
    V2 p;
    p.x = CX + road_lateral(cam, v.z) * scale / 65536.0 + v.x * half;
    p.y = row - v.y * half / ROAD_WIDTH;
    return p;
}

static int road_curve(const GpcTrack *t, int i)
{
    if (i < 1 || i >= t->count) return 0;
    return (int)floor((t->seg[i].heading - t->seg[i - 1].heading) /
                      GPC_CURVE_UNIT_RAD + 0.5);
}

int gpc_track_reverse(GpcTrack *out, const GpcTrack *t)
{
    int i, rc, pieces = t->count - 1;
    double heading = 0.0;
    if (pieces < 1) return GPC_ERR_BADFORMAT;
    rc = gpc_track_init(out);
    if (rc != GPC_OK) return rc;
    for (i = 0; i < pieces + GPC_ROAD_SLOTS + 1; i++) {
        int src = pieces - i % pieces;
        heading -= road_curve(t, src) * GPC_CURVE_UNIT_RAD;
        rc = gpc_track_add_exact(out, heading, 0.0,
                                 t->seg[src].shakers, t->seg[src].tunnel);
        if (rc != GPC_OK) { gpc_track_free(out); return rc; }
    }
    return GPC_OK;
}

static int world_to_road(const GpcCamera *cam, V3 w, V3 *out)
{
    const GpcTrack *t = cam->road;
    int first = (int)floor(cam->road_pos);
    int i, found = 0;
    double best = 1e30;

    for (i = first; i <= first + GPC_ROAD_SLOTS + 2; i++) {
        const GpcSeg *prv, *cur;
        double dx, dz, len2, f, cx, cz, lateral;
        if (i < 1 || i >= t->count) continue;
        prv = &t->seg[i - 1];
        cur = &t->seg[i];
        if (!prv->valid) continue;
        dx = cur->x - prv->x;
        dz = cur->z - prv->z;
        len2 = dx * dx + dz * dz;
        if (len2 < 1e-9) continue;
        f = ((w.x - prv->x) * dx + (w.z - prv->z) * dz) / len2;
        if (f < -1e-6 || f > 1.0 + 1e-6) continue;
        cx = prv->x + dx * f;
        cz = prv->z + dz * f;
        lateral = ((w.x - cx) * cur->off_x + (w.z - cz) * cur->off_z) /
                  (ROAD_WIDTH * ROAD_WIDTH);
        if (fabs(lateral) < best) {
            best = fabs(lateral);
            out->x = lateral;
            out->y = w.y - (prv->y + (cur->y - prv->y) * f);
            out->z = (double)(i - 1) + f - cam->road_pos;
            found = 1;
        }
    }
    return found;
}

/*
 * Fill a convex polygon with horizontal spans.  Pixel-centre sampling plus a
 * half-pixel vertical/horizontal growth, which mimics the 1px stroke the JS
 * version draws around every quad and so avoids cracks between neighbours.
 */
static void fill_poly(GpcCanvas *c, const V2 *p, int n, gpc_u8 color)
{
    double ymin = p[0].y, ymax = p[0].y;
    int i, y, y0, y1;

    for (i = 1; i < n; i++) {
        if (p[i].y < ymin) ymin = p[i].y;
        if (p[i].y > ymax) ymax = p[i].y;
    }
    if (!(ymax >= (double)c->clip_y0 - 1.0) || !(ymin <= (double)c->clip_y1 + 1.0))
        return;                                  /* also rejects NaN */

    y0 = (int)floor(ymin - 0.5);
    y1 = (int)floor(ymax + 0.5);
    if (y0 < c->clip_y0) y0 = c->clip_y0;
    if (y1 >= c->clip_y1) y1 = c->clip_y1 - 1;

    for (y = y0; y <= y1; y++) {
        double yc = (double)y + 0.5;
        double xl = 1e30, xr = -1e30;

        for (i = 0; i < n; i++) {
            V2 a = p[i];
            V2 b = p[(i + 1) % n];
            double lo = a.y < b.y ? a.y : b.y;
            double hi = a.y < b.y ? b.y : a.y;
            double yy, x;

            if (yc < lo - 0.5 || yc > hi + 0.5) continue;
            yy = yc < lo ? lo : (yc > hi ? hi : yc);
            if (hi - lo < 1e-9) {
                if (a.x < xl) xl = a.x;
                if (b.x < xl) xl = b.x;
                if (a.x > xr) xr = a.x;
                if (b.x > xr) xr = b.x;
            } else {
                x = a.x + (yy - a.y) * (b.x - a.x) / (b.y - a.y);
                if (x < xl) xl = x;
                if (x > xr) xr = x;
            }
        }
        if (xl <= xr) {
            int x0 = (int)floor(xl);
            int x1 = (int)floor(xr);
            if (x0 < c->clip_x0) x0 = c->clip_x0;
            if (x1 >= c->clip_x1) x1 = c->clip_x1 - 1;
            if (x0 <= x1)
                memset(c->pix + y * c->pitch + x0, color, (size_t)(x1 - x0 + 1));
        }
    }
}

static void draw_quad(const Ctx *k, V3 a, V3 b, V3 cc, V3 d, gpc_u8 color)
{
    V3 in[4], near_clipped[8], cl[10];
    V2 sp[10];
    int n, i;

    if (k->cam->road) {
        in[0] = a; in[1] = b; in[2] = cc; in[3] = d;
        n = clip_depth(in, 4, near_clipped, 0.0, 1);
        if (n < 3) return;
        n = clip_depth(near_clipped, n, cl, GPC_ROAD_SLOTS, 0);
        if (n < 3) return;
        for (i = 0; i < n; i++) sp[i] = project_road(k->cam, cl[i]);
        fill_poly(k->cv, sp, n, color);
        return;
    }
    in[0] = to_camera(k, a);
    in[1] = to_camera(k, b);
    in[2] = to_camera(k, cc);
    in[3] = to_camera(k, d);

    n = clip_depth(in, 4, near_clipped, NEAR, 1);
    if (n < 3) return;
    n = clip_depth(near_clipped, n, cl, FAR_DEPTH, 0);
    if (n < 3) return;
    for (i = 0; i < n; i++) sp[i] = project_camera(cl[i]);
    fill_poly(k->cv, sp, n, color);
}

/* point on a segment's cross line: centre + off * f (f = -1 left, +1 right) */
static V3 edge(const Ctx *k, const GpcTrack *t, int i, double f, double dy)
{
    const GpcSeg *s = &t->seg[i];
    V3 r;
    if (k->cam->road) {
        r.x = f;
        r.y = s->y + dy;
        r.z = (double)i - k->cam->road_pos;
        return r;
    }
    r.x = s->x + s->off_x * f;
    r.y = s->y + dy;
    r.z = s->z + s->off_z * f;
    return r;
}

static int in_range(const GpcSeg *s, const GpcCamera *cam)
{
    return !(s->x < cam->x - DRAW_DIST || s->x > cam->x + DRAW_DIST ||
             s->z < cam->z - DRAW_DIST || s->z > cam->z + DRAW_DIST);
}

/* ------------------------------------------------------------------ */
/* public drawing                                                      */
/* ------------------------------------------------------------------ */
static void road_segment(const Ctx *k, const GpcTrack *t, int i)
{
    const GpcSeg *cur = &t->seg[i];
    const GpcSeg *prv = &t->seg[i - 1];

    if (!prv->valid) return;                      /* seed has no width */

    /* road */
    draw_quad(k, edge(k, t, i, -1, 0), edge(k, t, i - 1, -1, 0),
                 edge(k, t, i - 1,  1, 0), edge(k, t, i,  1, 0), GPC_C_DKGRAY);

    if (cur->shakers) {
        gpc_u8 col = shaker_colors[i % 4];
        draw_quad(k, edge(k, t, i, -1, 0), edge(k, t, i - 1, -1, 0),
                     edge(k, t, i - 1, -SHAKER_LENGTH, 0), edge(k, t, i, -SHAKER_LENGTH, 0), col);
        draw_quad(k, edge(k, t, i, 1, 0), edge(k, t, i - 1, 1, 0),
                     edge(k, t, i - 1, SHAKER_LENGTH, 0), edge(k, t, i, SHAKER_LENGTH, 0), col);
    } else {
        draw_quad(k, edge(k, t, i, -1, 0), edge(k, t, i - 1, -1, 0),
                     edge(k, t, i - 1, -BORDER_SIGNAL_LENGTH, 0), edge(k, t, i, -BORDER_SIGNAL_LENGTH, 0),
                     GPC_C_WHITE);
        draw_quad(k, edge(k, t, i, 1, 0), edge(k, t, i - 1, 1, 0),
                     edge(k, t, i - 1, BORDER_SIGNAL_LENGTH, 0), edge(k, t, i, BORDER_SIGNAL_LENGTH, 0),
                     GPC_C_WHITE);
    }

    if ((i & 4) == 0) {
        draw_quad(k, edge(k, t, i, -CENTRAL_SIGNAL_LENGTH, 0), edge(k, t, i - 1, -CENTRAL_SIGNAL_LENGTH, 0),
                     edge(k, t, i - 1,  CENTRAL_SIGNAL_LENGTH, 0), edge(k, t, i,  CENTRAL_SIGNAL_LENGTH, 0),
                     GPC_C_WHITE);
    }
}

static void tunnel_segment(const Ctx *k, const GpcTrack *t, int i)
{
    const GpcSeg *cur = &t->seg[i];
    const GpcSeg *prv = &t->seg[i - 1];
    const double B = BORDER_SIGNAL_LENGTH;
    const double H = TUNNEL_HEIGHT;

    if (!cur->tunnel || !prv->valid) return;

    /* left wall, right wall, roof */
    draw_quad(k, edge(k, t, i, -B, 0), edge(k, t, i - 1, -B, 0),
                 edge(k, t, i - 1, -B, H), edge(k, t, i, -B, H), GPC_C_BLACK);
    draw_quad(k, edge(k, t, i,  B, 0), edge(k, t, i - 1,  B, 0),
                 edge(k, t, i - 1,  B, H), edge(k, t, i,  B, H), GPC_C_BLACK);
    draw_quad(k, edge(k, t, i,  B, H), edge(k, t, i - 1,  B, H),
                 edge(k, t, i - 1, -B, H), edge(k, t, i, -B, H), GPC_C_BLACK);
}

void gpc_draw_road(GpcCanvas *cv, const GpcTrack *t, const GpcCamera *cam)
{
    Ctx k;
    int i;

    ctx_init(&k, cv, cam);
    /* Same order as drawSegment(): ascending index, painter style. */
    for (i = 1; i < t->count; i++)
        if (in_range(&t->seg[i], cam)) road_segment(&k, t, i);
}

void gpc_draw_tunnel(GpcCanvas *cv, const GpcTrack *t, const GpcCamera *cam)
{
    Ctx k;
    int i;

    ctx_init(&k, cv, cam);
    for (i = 1; i < t->count; i++)
        if (in_range(&t->seg[i], cam)) tunnel_segment(&k, t, i);
}

void gpc_draw_road_range(GpcCanvas *cv, const GpcTrack *t, const GpcCamera *cam,
                         int first, int last)
{
    Ctx k;
    int i;

    if (first < 1) first = 1;
    if (last >= t->count) last = t->count - 1;
    ctx_init(&k, cv, cam);
    for (i = last; i >= first; i--) road_segment(&k, t, i);
}

void gpc_draw_tunnel_range(GpcCanvas *cv, const GpcTrack *t, const GpcCamera *cam,
                           int first, int last)
{
    Ctx k;
    int i;

    if (first < 1) first = 1;
    if (last >= t->count) last = t->count - 1;
    ctx_init(&k, cv, cam);
    for (i = last; i >= first; i--) tunnel_segment(&k, t, i);
}

GpcCamera gpc_camera_on_track(const GpcTrack *t, double pos)
{
    GpcCamera c;
    int k = (int)floor(pos);
    double f;

    if (k < 1) k = 1;
    if (k > t->count - 2) k = t->count - 2;
    f = pos - (double)k;
    c.x = t->seg[k].x + (t->seg[k + 1].x - t->seg[k].x) * f;
    c.z = t->seg[k].z + (t->seg[k + 1].z - t->seg[k].z) * f;
    c.y = CAMERA_HEIGHT;
    c.rot_y = -t->seg[k + 1].heading;
    c.rot_x = 0.0;
    c.road = NULL;
    c.road_pos = 0.0;
    c.road_count = 0;
    return c;
}

GpcCamera gpc_camera_on_road(const GpcTrack *t, double pos, double lateral,
                             double heading)
{
    GpcCamera c = gpc_camera_on_track(t, pos);
    int first = (int)floor(pos), n = 1;
    double angle = heading, f = pos - floor(pos);

    c.road = t;
    c.road_pos = pos;
    c.road_p[0] = 0.0;
    c.road_x[0] = lateral;
    c.road_sin[0] = 0.0;
    for (;;) {
        double p = (double)n - f;
        if (p > GPC_ROAD_SLOTS) p = GPC_ROAD_SLOTS;
        /* 1000:1021A adds curve * 64; DS:5D52 is a sine table in degrees. */
        /* Fade the departing piece's turn out with its remaining length. */
        angle += road_curve(t, first + n) * 64.0 * (n == 1 ? 1.0 - f : 1.0);
        if (angle > ROAD_ANGLE_LIMIT) angle = ROAD_ANGLE_LIMIT;
        if (angle < -ROAD_ANGLE_LIMIT) angle = -ROAD_ANGLE_LIMIT;
        c.road_p[n] = p;
        c.road_sin[n] = sin(angle * 3.141592653589793 / (180.0 * 256.0));
        c.road_x[n] = c.road_x[n - 1] +
                      c.road_sin[n] * (road_depth(p) - road_depth(c.road_p[n - 1]));
        n++;
        if (p >= GPC_ROAD_SLOTS) break;
    }
    c.road_count = n;
    return c;
}

double gpc_road_turn(const GpcTrack *t, double pos)
{
    int k = (int)floor(pos);

    if (t->count < 2) return 0.0;
    if (k < 0) k = 0;
    if (k > t->count - 2) k = t->count - 2;
    return (floor(t->seg[k].heading / GPC_CURVE_UNIT_RAD + 0.5) +
            road_curve(t, k + 1) * (pos - (double)k)) * 64.0;
}

/* ------------------------------------------------------------------ */
/* hooks and world-space helpers (added for track objects)             */
/* ------------------------------------------------------------------ */
void gpc_draw_road_range_hook(GpcCanvas *cv, const GpcTrack *t, const GpcCamera *cam,
                              int first, int last, GpcSegmentHook hook, void *user)
{
    Ctx k;
    int i;

    if (first < 1) first = 1;
    if (last >= t->count) last = t->count - 1;
    ctx_init(&k, cv, cam);
    for (i = last; i >= first; i--) {
        road_segment(&k, t, i);
        if (hook) hook(user, cv, cam, i);
    }
}

int gpc_project_point(const GpcCamera *cam, const double p[3],
                      double *sx, double *sy, double *depth)
{
    Ctx k;
    V3 w, v;
    V2 screen;

    w.x = p[0]; w.y = p[1]; w.z = p[2];
    if (cam->road) {
        if (!world_to_road(cam, w, &v) || v.z < 0.0 || v.z > GPC_ROAD_SLOTS)
            return 0;
        screen = project_road(cam, v);
        *sx = screen.x;
        *sy = screen.y;
        *depth = road_depth(v.z);
        return 1;
    }
    k.cv = NULL;
    k.cam = cam;
    k.cry = cos(cam->rot_y);  k.sry = sin(cam->rot_y);
    k.crx = cos(cam->rot_x);  k.srx = sin(cam->rot_x);
    v = to_camera(&k, w);
    if (v.z < NEAR || v.z > FAR_DEPTH) return 0;
    screen = project_camera(v);
    *sx = screen.x;
    *sy = screen.y;
    *depth = v.z;
    return 1;
}

void gpc_draw_world_quad(GpcCanvas *cv, const GpcCamera *cam,
                         const double a[3], const double b[3],
                         const double d[3], const double e[3], gpc_u8 color)
{
    Ctx k;
    V3 va, vb, vd, ve;

    ctx_init(&k, cv, cam);
    va.x = a[0]; va.y = a[1]; va.z = a[2];
    vb.x = b[0]; vb.y = b[1]; vb.z = b[2];
    vd.x = d[0]; vd.y = d[1]; vd.z = d[2];
    ve.x = e[0]; ve.y = e[1]; ve.z = e[2];
    if (cam->road) {
        if (!world_to_road(cam, va, &va) || !world_to_road(cam, vb, &vb) ||
            !world_to_road(cam, vd, &vd) || !world_to_road(cam, ve, &ve))
            return;
    }
    draw_quad(&k, va, vb, vd, ve, color);
}