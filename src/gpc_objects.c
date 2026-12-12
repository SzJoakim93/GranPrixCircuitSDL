/*
 * gpc_objects.c - see gpc_objects.h.  C89, needs -lm.
 */
#include "gpc_objects.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* sprites                                                             */
/* ------------------------------------------------------------------ */
static const char *kind_prefix[GPC_SIGN_KINDS] = { "050", "100", "150" };

static int decode_shape(const GpcArchive *a, const char *name, GpcSprite *out)
{
    GpcShapeHeader h;
    const gpc_u8 *data;
    gpc_u32 size;
    int idx;

    idx = gpc_archive_find(a, name);
    if (idx < 0) return GPC_ERR_NOTFOUND;
    data = gpc_archive_entry_data(a, idx);
    size = gpc_archive_entry_size(a, idx);
    if (!data || gpc_shape_parse(&h, data, size, 0) != GPC_OK) return GPC_ERR_BADFORMAT;

    out->w = (int)GPC_SHAPE_WIDTH(&h);
    out->h = (int)GPC_SHAPE_HEIGHT(&h);
    out->img = (gpc_u8 *)malloc((size_t)(out->w * out->h));
    if (!out->img) return GPC_ERR_NOMEM;
    if (gpc_shape_to_indexed(&h, data, size, out->img) != GPC_OK) {
        free(out->img);
        out->img = NULL;
        return GPC_ERR_BADFORMAT;
    }
    return GPC_OK;
}

/* The post is the column(s) still painted in the bottom row of the image. */
static void find_anchor(GpcSprite *s)
{
    int x, n = 0, sum = 0;
    const gpc_u8 *row = s->img + (s->h - 1) * s->w;

    for (x = 0; x < s->w; x++)
        if (row[x] != 0) { sum += x; n++; }
    s->anchor_x = n ? sum / n : s->w / 2;
}

void gpc_objects_free(GpcObjects *o)
{
    int k, s;
    for (k = 0; k < GPC_SIGN_KINDS; k++)
        for (s = 0; s < GPC_SIGN_SIZES; s++) {
            free(o->sign[k][s].img);
            free(o->sign[k][s].mask);
            o->sign[k][s].img = NULL;
            o->sign[k][s].mask = NULL;
        }
    o->loaded = 0;
}

int gpc_objects_load(GpcObjects *o, const char *xtrack_pes_path)
{
    GpcBuffer buf;
    GpcArchive arc;
    int k, s, rc;

    memset(o, 0, sizeof(*o));
    o->sign_outside = 1;
    o->sign_height = 130.0;
    o->sign_offset = 1.45;

    rc = gpc_load_packed(xtrack_pes_path, &buf);
    if (rc != GPC_OK) return rc;
    rc = gpc_archive_open(&arc, buf.data, buf.size);
    if (rc != GPC_OK) { gpc_buffer_free(&buf); return rc; }

    for (s = 0; s < GPC_SIGN_SIZES; s++) {
        char mname[5];
        GpcSprite mask;

        sprintf(mname, "msk%c", 'A' + s);
        memset(&mask, 0, sizeof(mask));
        if (decode_shape(&arc, mname, &mask) != GPC_OK) mask.img = NULL;

        for (k = 0; k < GPC_SIGN_KINDS; k++) {
            char name[5];
            GpcSprite *sp = &o->sign[k][s];

            sprintf(name, "%s%c", kind_prefix[k], 'a' + s);
            rc = decode_shape(&arc, name, sp);
            if (rc != GPC_OK) {
                free(mask.img);
                gpc_objects_free(o);
                gpc_buffer_free(&buf);
                return rc;
            }
            find_anchor(sp);
            /* the same mask serves the three kinds; it must match in size */
            if (mask.img && mask.w == sp->w && mask.h == sp->h) {
                sp->mask = (gpc_u8 *)malloc((size_t)(sp->w * sp->h));
                if (sp->mask) memcpy(sp->mask, mask.img, (size_t)(sp->w * sp->h));
            }
        }
        free(mask.img);
    }
    gpc_buffer_free(&buf);
    o->loaded = 1;
    return GPC_OK;
}

/* ------------------------------------------------------------------ */
/* geometry helpers                                                    */
/* ------------------------------------------------------------------ */
static void edge_pt(const GpcSeg *s, double f, double dy, double out[3])
{
    out[0] = s->x + s->off_x * f;
    out[1] = s->y + dy;
    out[2] = s->z + s->off_z * f;
}

/* point in the vertical plane across the road at m: u along the road's right
 * vector (ux, uz), v upwards */
static void plane_pt(const double m[3], double ux, double uz, double u, double v, double out[3])
{
    out[0] = m[0] + ux * u;
    out[1] = m[1] + v;
    out[2] = m[2] + uz * u;
}

/* ------------------------------------------------------------------ */
/* chequered band                                                      */
/* ------------------------------------------------------------------ */
#define CHEQUER_COLUMNS 6

static void draw_chequer(GpcCanvas *c, const GpcCamera *cam, const GpcSeg *prv,
                         const GpcSeg *cur, int piece_pos)
{
    int col, row = (piece_pos >> 1) & 1;       /* phase flips every two pieces (5C61) */

    for (col = 0; col < CHEQUER_COLUMNS; col++) {
        double f0 = -1.0 + 2.0 * col / CHEQUER_COLUMNS;
        double f1 = -1.0 + 2.0 * (col + 1) / CHEQUER_COLUMNS;
        double a[3], b[3], d[3], e[3];

        edge_pt(prv, f0, 0, a);
        edge_pt(prv, f1, 0, b);
        edge_pt(cur, f1, 0, d);
        edge_pt(cur, f0, 0, e);
        gpc_draw_world_quad(c, cam, a, b, d, e,
                            ((col + row) & 1) ? GPC_C_WHITE : GPC_C_BLACK);
    }
}

/* ------------------------------------------------------------------ */
/* FINISH gantry                                                       */
/* ------------------------------------------------------------------ */
/* The 20 line segments the original draws (DS:754A), x 0..992, y 20..70 (down). */
static const short finish_lines[20][4] = {
    {   0, 20, 136, 20}, {   0, 20,   0, 70}, {   0, 43, 104, 43},        /* F */
    { 196, 20, 288, 20}, { 240, 20, 240, 70}, { 196, 70, 288, 70},        /* I */
    { 336, 70, 336, 20}, { 336, 20, 468, 70}, { 468, 70, 468, 20},        /* N */
    { 516, 20, 608, 20}, { 560, 20, 560, 70}, { 516, 70, 608, 70},        /* I */
    { 800, 20, 680, 20}, { 680, 20, 680, 45}, { 680, 45, 800, 45},
    { 800, 45, 800, 70}, { 680, 70, 800, 70},                             /* S */
    { 876, 20, 876, 70}, { 876, 45, 992, 45}, { 992, 20, 992, 70}         /* H */
};

static void draw_gantry(GpcCanvas *c, const GpcCamera *cam, const GpcSeg *prv, const GpcSeg *cur)
{
    const double Hg = 210.0;            /* top of the beam  */
    const double Hb = 62.0;             /* beam height      */
    const double post = 7.0;            /* half post width  */
    double m[3], ux, uz, half, edge_u;
    int i, s;

    m[0] = (prv->x + cur->x) * 0.5;
    m[1] = (prv->y + cur->y) * 0.5;
    m[2] = (prv->z + cur->z) * 0.5;
    ux = (prv->off_x + cur->off_x) * 0.5;
    uz = (prv->off_z + cur->off_z) * 0.5;
    half = sqrt(ux * ux + uz * uz);
    if (half < 1e-6) return;
    ux /= half;
    uz /= half;
    edge_u = 1.15 * half;

    /* posts */
    for (s = -1; s <= 1; s += 2) {
        double a[3], b[3], d[3], e[3], uc = s * edge_u;
        plane_pt(m, ux, uz, uc - post, 0.0, a);
        plane_pt(m, ux, uz, uc + post, 0.0, b);
        plane_pt(m, ux, uz, uc + post, Hg, d);
        plane_pt(m, ux, uz, uc - post, Hg, e);
        gpc_draw_world_quad(c, cam, a, b, d, e, GPC_C_WHITE);
    }
    /* beam */
    {
        double a[3], b[3], d[3], e[3];
        plane_pt(m, ux, uz, -edge_u - post, Hg - Hb, a);
        plane_pt(m, ux, uz,  edge_u + post, Hg - Hb, b);
        plane_pt(m, ux, uz,  edge_u + post, Hg, d);
        plane_pt(m, ux, uz, -edge_u - post, Hg, e);
        gpc_draw_world_quad(c, cam, a, b, d, e, GPC_C_WHITE);
    }
    /* lettering: every stroke is a thin quad in the beam plane */
    for (i = 0; i < 20; i++) {
        double u1 = -0.8 * half + (finish_lines[i][0] / 992.0) * 1.6 * half;
        double u2 = -0.8 * half + (finish_lines[i][2] / 992.0) * 1.6 * half;
        double v1 = (Hg - 10.0) - ((finish_lines[i][1] - 20) / 50.0) * (Hb - 20.0);
        double v2 = (Hg - 10.0) - ((finish_lines[i][3] - 20) / 50.0) * (Hb - 20.0);
        double du = u2 - u1, dv = v2 - v1, len = sqrt(du * du + dv * dv);
        double t = 3.0, nx, nv, dx, dvv;
        double a[3], b[3], d[3], e[3];

        if (len < 1e-6) continue;
        dx = du / len;  dvv = dv / len;
        nx = -dvv * t;  nv = dx * t;                        /* normal * half thickness */
        u1 -= dx * t;  v1 -= dvv * t;                       /* extend the ends */
        u2 += dx * t;  v2 += dvv * t;
        plane_pt(m, ux, uz, u1 + nx, v1 + nv, a);
        plane_pt(m, ux, uz, u1 - nx, v1 - nv, b);
        plane_pt(m, ux, uz, u2 - nx, v2 - nv, d);
        plane_pt(m, ux, uz, u2 + nx, v2 + nv, e);
        gpc_draw_world_quad(c, cam, a, b, d, e, GPC_C_BLACK);
    }
}

/* ------------------------------------------------------------------ */
/* distance boards                                                     */
/* ------------------------------------------------------------------ */
static void draw_sign(const GpcObjects *o, GpcCanvas *c, const GpcCamera *cam,
                      const GpcSeg *prv, const GpcSeg *cur, int flags)
{
    int kind = flags & 3;
    int right_turn = (flags & 4) != 0;
    int side, s, best = 0, x0, y0;
    double ux, uz, half, p0[3], p1[3];
    double sx0, sy0, sx1, sy1, d0, d1, ph, bestd = 1e30;
    const GpcSprite *sp;

    if (kind >= GPC_SIGN_KINDS) return;

    ux = (prv->off_x + cur->off_x) * 0.5;
    uz = (prv->off_z + cur->off_z) * 0.5;
    half = sqrt(ux * ux + uz * uz);
    if (half < 1e-6) return;
    ux /= half;
    uz /= half;

    side = o->sign_outside ? (right_turn ? -1 : 1) : (right_turn ? 1 : -1);

    p0[0] = (prv->x + cur->x) * 0.5 + ux * side * half * o->sign_offset;
    p0[1] = (prv->y + cur->y) * 0.5;
    p0[2] = (prv->z + cur->z) * 0.5 + uz * side * half * o->sign_offset;
    p1[0] = p0[0];
    p1[1] = p0[1] + o->sign_height;
    p1[2] = p0[2];

    if (!gpc_project_point(cam, p0, &sx0, &sy0, &d0)) return;
    if (!gpc_project_point(cam, p1, &sx1, &sy1, &d1)) return;
    ph = fabs(sy0 - sy1);

    /* the pre-scaled size whose height is closest (in ratio) to the projection */
    for (s = 0; s < GPC_SIGN_SIZES; s++) {
        double h = (double)o->sign[kind][s].h;
        double r = ph > h ? ph / h : h / ph;
        if (r < bestd) { bestd = r; best = s; }
    }
    sp = &o->sign[kind][best];
    if (ph < 0.5 * (double)o->sign[kind][0].h) return;      /* too far to see */

    x0 = (int)floor(sx0 + 0.5) - sp->anchor_x;
    y0 = (int)floor(sy0 + 0.5) - sp->h;
    gpc_blit_indexed(c->pix, c->pitch, c->w, c->h, x0, y0, sp->w, sp->h, sp->mask, sp->img);
}

/* ------------------------------------------------------------------ */
/* hook                                                                */
/* ------------------------------------------------------------------ */
void gpc_objects_segment_hook(void *user, GpcCanvas *c, const GpcCamera *cam, int seg)
{
    const GpcObjectContext *k = (const GpcObjectContext *)user;
    const GpcSeg *cur, *prv;
    const GpcPiece *pc;
    int len, p;

    if (!k || !k->obj || !k->obj->loaded || seg < 1 || seg >= k->track->count) return;
    cur = &k->track->seg[seg];
    prv = &k->track->seg[seg - 1];
    if (!prv->valid) return;

    len = k->race->length;
    p = (seg - 1) % len;
    if (k->reverse) p = len - 1 - p;
    pc = &k->pieces[k->race->index[p]];

    if (pc->type == 5) draw_chequer(c, cam, prv, cur, p);
    if (pc->flags == 4) draw_gantry(c, cam, prv, cur);
    if ((pc->flags & 8) != 0)
        draw_sign(k->obj, c, cam, prv, cur, pc->flags ^ (k->reverse ? 4 : 0));
}