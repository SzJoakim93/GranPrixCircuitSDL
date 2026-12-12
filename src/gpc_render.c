/*
 * gpc_render.c - see gpc_render.h.  C89, needs -lm.
 * Port of the drawing code in index.html (camera transform, near-plane clip,
 * perspective projection) with a span-based polygon filler instead of
 * canvas fill()/stroke().
 */
#include "gpc_render.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Constants copied from index.html (world units are resolution independent). */
#define ROAD_WIDTH             330.0
#define CENTRAL_SIGNAL_LENGTH    0.035
#define BORDER_SIGNAL_LENGTH     1.08
#define SHAKER_LENGTH            1.24
#define SEG_LEN                120.0
#define TUNNEL_HEIGHT          100.0
#define DRAW_DIST             5000.0
#define NEAR                     5.0
/* Screen constants: JS values halved (640x400 -> 320x200). */
#define CX    160.0
#define CY    130.0
#define FOV   200.0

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

static V3 near_intersect(V3 a, V3 b)
{
    V3 r;
    double t = (NEAR - a.z) / (b.z - a.z);
    r.x = a.x + (b.x - a.x) * t;
    r.y = a.y + (b.y - a.y) * t;
    r.z = NEAR;
    return r;
}

/* Sutherland-Hodgman against z >= NEAR.  out must hold 2*n points. */
static int clip_near(const V3 *in, int n, V3 *out)
{
    int i, m = 0;
    for (i = 0; i < n; i++) {
        V3 a = in[i];
        V3 b = in[(i + 1) % n];
        int a_in = a.z >= NEAR;
        int b_in = b.z >= NEAR;
        if (a_in) out[m++] = a;
        if (a_in != b_in) out[m++] = near_intersect(a, b);
    }
    return m;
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
    V3 in[4], cl[8];
    V2 sp[8];
    int n, i;

    in[0] = to_camera(k, a);
    in[1] = to_camera(k, b);
    in[2] = to_camera(k, cc);
    in[3] = to_camera(k, d);

    n = clip_near(in, 4, cl);
    if (n < 3) return;
    for (i = 0; i < n; i++) {
        double s = FOV / cl[i].z;
        sp[i].x = cl[i].x * s + CX;
        sp[i].y = -cl[i].y * s + CY;
    }
    fill_poly(k->cv, sp, n, color);
}

/* point on a segment's cross line: centre + off * f (f = -1 left, +1 right) */
static V3 edge(const GpcSeg *s, double f, double dy)
{
    V3 r;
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
    draw_quad(k, edge(cur, -1, 0), edge(prv, -1, 0),
                 edge(prv,  1, 0), edge(cur,  1, 0), GPC_C_DKGRAY);

    if (cur->shakers) {
        gpc_u8 col = shaker_colors[i % 4];
        draw_quad(k, edge(cur, -1, 0), edge(prv, -1, 0),
                     edge(prv, -SHAKER_LENGTH, 0), edge(cur, -SHAKER_LENGTH, 0), col);
        draw_quad(k, edge(cur, 1, 0), edge(prv, 1, 0),
                     edge(prv, SHAKER_LENGTH, 0), edge(cur, SHAKER_LENGTH, 0), col);
    } else {
        draw_quad(k, edge(cur, -1, 0), edge(prv, -1, 0),
                     edge(prv, -BORDER_SIGNAL_LENGTH, 0), edge(cur, -BORDER_SIGNAL_LENGTH, 0),
                     GPC_C_WHITE);
        draw_quad(k, edge(cur, 1, 0), edge(prv, 1, 0),
                     edge(prv, BORDER_SIGNAL_LENGTH, 0), edge(cur, BORDER_SIGNAL_LENGTH, 0),
                     GPC_C_WHITE);
    }

    if ((i & 4) == 0) {
        draw_quad(k, edge(cur, -CENTRAL_SIGNAL_LENGTH, 0), edge(prv, -CENTRAL_SIGNAL_LENGTH, 0),
                     edge(prv,  CENTRAL_SIGNAL_LENGTH, 0), edge(cur,  CENTRAL_SIGNAL_LENGTH, 0),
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
    draw_quad(k, edge(cur, -B, 0), edge(prv, -B, 0),
                 edge(prv, -B, H), edge(cur, -B, H), GPC_C_BLACK);
    draw_quad(k, edge(cur,  B, 0), edge(prv,  B, 0),
                 edge(prv,  B, H), edge(cur,  B, H), GPC_C_BLACK);
    draw_quad(k, edge(cur,  B, H), edge(prv,  B, H),
                 edge(prv, -B, H), edge(cur, -B, H), GPC_C_BLACK);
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
    c.y = 50.0;
    c.rot_y = -t->seg[k + 1].heading;
    c.rot_x = -0.29;
    return c;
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
    double s;

    k.cv = NULL;
    k.cam = cam;
    k.cry = cos(cam->rot_y);  k.sry = sin(cam->rot_y);
    k.crx = cos(cam->rot_x);  k.srx = sin(cam->rot_x);
    w.x = p[0]; w.y = p[1]; w.z = p[2];
    v = to_camera(&k, w);
    if (v.z < NEAR) return 0;
    s = FOV / v.z;
    *sx = v.x * s + CX;
    *sy = -v.y * s + CY;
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
    draw_quad(&k, va, vb, vd, ve, color);
}