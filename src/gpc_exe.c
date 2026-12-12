/*
 * gpc_exe.c - see gpc_exe.h.  C89, no dependencies beyond gpc_assets.
 */
#include "gpc_exe.h"

#include <stdlib.h>
#include <string.h>

#define DS_RACE_NAMES   0x005A
#define DS_MINIMAP_PTRS 0x12FE
#define DS_TRACK_AB     0x1F2C
#define DS_TRACK_C      0x1F4C
#define DS_PIECES       0x1F5C

static gpc_u16 rd16(const gpc_u8 *p) { return (gpc_u16)(p[0] | (p[1] << 8)); }

/* ------------------------------------------------------------------ */
/* EXEPACK                                                             */
/* ------------------------------------------------------------------ */
int gpc_exepack_unpack(const gpc_u8 *file, gpc_u32 size, GpcBuffer *image)
{
    gpc_u32 hdr, stub, total, img_len;
    gpc_u16 cs, ip, dest_len;
    gpc_u8 *buf;
    long p, q;

    image->data = NULL;
    image->size = 0;

    if (size < 0x20 || file[0] != 'M' || file[1] != 'Z') return GPC_ERR_BADFORMAT;
    hdr = (gpc_u32)rd16(file + 8) * 16u;
    cs  = rd16(file + 0x16);
    ip  = rd16(file + 0x14);
    if (hdr >= size) return GPC_ERR_BADFORMAT;
    img_len = size - hdr;
    stub = (gpc_u32)cs * 16u + ip - 0x12u;        /* stub entry code is at +0x12 */
    if (ip != 0x12 || stub + 16 > img_len) return GPC_ERR_UNSUPPORTED;

    dest_len = rd16(file + hdr + stub + 12);
    total = (gpc_u32)dest_len * 16u;
    if (total < stub || total > 0x100000u) return GPC_ERR_BADFORMAT;

    buf = (gpc_u8 *)calloc(total ? total : 1, 1);
    if (!buf) return GPC_ERR_NOMEM;
    memcpy(buf, file + hdr, stub);                /* packed data, ends at the stub */

    p = (long)stub - 1;
    {
        int pad = 0;
        while (p > 0 && buf[p] == 0xFF && pad < 16) { p--; pad++; }
    }
    q = (long)total - 1;

    for (;;) {
        gpc_u8 op;
        long len;

        if (p < 3) { free(buf); return GPC_ERR_TRUNCATED; }
        op = buf[p];
        len = (long)(buf[p - 2] | (buf[p - 1] << 8));

        if ((op & 0xFE) == 0xB0) {                /* fill */
            gpc_u8 v = buf[p - 3];
            p -= 4;
            if (len > q + 1) { free(buf); return GPC_ERR_BADFORMAT; }
            while (len-- > 0) buf[q--] = v;
        } else if ((op & 0xFE) == 0xB2) {         /* copy, backwards */
            p -= 3;
            if (len > q + 1 || len > p + 1) { free(buf); return GPC_ERR_BADFORMAT; }
            while (len-- > 0) buf[q--] = buf[p--];
        } else {
            free(buf);
            return GPC_ERR_BADFORMAT;
        }
        if (op & 1) break;
    }

    image->data = buf;
    image->size = total;
    return GPC_OK;
}

/* ------------------------------------------------------------------ */
/* locate the data segment                                             */
/* ------------------------------------------------------------------ */
static int cstr_at(const GpcBuffer *im, gpc_u32 base, gpc_u16 off, char *out, int max)
{
    gpc_u32 a = base + off;
    int i;
    if (a >= im->size) return 0;
    for (i = 0; i < max - 1 && a + (gpc_u32)i < im->size; i++) {
        out[i] = (char)im->data[a + i];
        if (!out[i]) return i;
    }
    out[i] = '\0';
    return i;
}

/* The data segment paragraph is the immediate of the most common
 * "MOV AX,imm16 ; MOV DS,AX" (B8 lo hi 8E D8) in the code.  It is accepted
 * only if the race-name table at DS:005A resolves to "Brazilian". */
static int find_ds(const GpcBuffer *im, gpc_u32 *base)
{
    gpc_u32 i;
    gpc_u32 cand[16];
    int count[16];
    int n = 0, best = -1, k;

    for (i = 0; i + 5 <= im->size && i < 0x20000; i++) {
        if (im->data[i] == 0xB8 && im->data[i + 3] == 0x8E && im->data[i + 4] == 0xD8) {
            gpc_u32 v = rd16(im->data + i + 1);
            for (k = 0; k < n; k++) if (cand[k] == v) break;
            if (k == n && n < 16) { cand[n] = v; count[n] = 0; n++; }
            if (k < n) count[k]++;
        }
    }
    for (k = 0; k < n; k++) {
        char name[16];
        gpc_u32 b = cand[k] * 16u;
        if (b + DS_RACE_NAMES + 2 > im->size) continue;
        {
            gpc_u16 ptr = rd16(im->data + b + DS_RACE_NAMES);
            if (cstr_at(im, b, ptr, name, sizeof(name)) > 0 && strcmp(name, "Brazilian") == 0)
                if (best < 0 || count[k] > count[best]) best = k;
        }
    }
    if (best < 0) return 0;
    *base = cand[best] * 16u;
    return 1;
}

/* ------------------------------------------------------------------ */
/* decode                                                              */
/* ------------------------------------------------------------------ */
void gpc_exe_free(GpcExeData *d)
{
    int r;
    for (r = 0; r < GPC_RACES; r++) {
        free(d->race[r].index);
        free(d->race[r].minimap);
        d->race[r].index = NULL;
        d->race[r].minimap = NULL;
    }
}

int gpc_exe_load(const char *exe_path, GpcExeData *out)
{
    GpcBuffer file, im;
    gpc_u32 ds;
    int r, k, rc;

    memset(out, 0, sizeof(*out));
    rc = gpc_read_file(exe_path, &file);
    if (rc != GPC_OK) return rc;
    rc = gpc_exepack_unpack(file.data, file.size, &im);
    gpc_buffer_free(&file);
    if (rc != GPC_OK) return rc;

    if (!find_ds(&im, &ds)) { gpc_buffer_free(&im); return GPC_ERR_UNSUPPORTED; }
    out->ds_paragraph = (int)(ds / 16u);
    if (ds + 0x5e26u > im.size) { gpc_buffer_free(&im); return GPC_ERR_TRUNCATED; }

    for (k = 0; k < GPC_RPM_NEEDLE_POINTS; k++)
        out->rpm_needle[k] = rd16(im.data + ds + 0x58a6 + 2 * k);
    memcpy(out->wheel_dot_x, im.data + ds + 0x5dae, GPC_WHEEL_DOT_POINTS);
    memcpy(out->wheel_dot_y, im.data + ds + 0x5dea, GPC_WHEEL_DOT_POINTS);
    out->wheel_center_x = rd16(im.data + ds + 0x57a0);
    out->wheel_center_y = rd16(im.data + ds + 0x57a2) + 13;

    for (k = 0; k < GPC_PIECES; k++) {
        const gpc_u8 *e = im.data + ds + DS_PIECES + 4 * k;
        out->piece[k].tag = e[0];
        out->piece[k].curve = (e[1] > 127) ? (int)e[1] - 256 : (int)e[1];
        out->piece[k].type = e[2];
        out->piece[k].flags = e[3];
    }

    for (r = 0; r < GPC_RACES; r++) {
        GpcRaceTrack *t = &out->race[r];
        gpc_u16 a  = rd16(im.data + ds + DS_TRACK_AB + 4 * r);
        gpc_u16 b  = rd16(im.data + ds + DS_TRACK_AB + 4 * r + 2);
        gpc_u16 pm = rd16(im.data + ds + DS_MINIMAP_PTRS + 2 * r);
        gpc_u16 pe = (r + 1 < GPC_RACES)
                   ? rd16(im.data + ds + DS_MINIMAP_PTRS + 2 * (r + 1)) : (gpc_u16)DS_TRACK_AB;
        gpc_u16 np = rd16(im.data + ds + DS_RACE_NAMES + 2 * r);

        if (cstr_at(&im, ds, np, t->name, sizeof(t->name)) == 0 ||
            b <= a || b - a <= GPC_TRACK_START || ds + b > im.size ||
            pe <= pm || ds + pe > im.size || ((pe - pm) & 1) != 0) {
            gpc_exe_free(out);
            gpc_buffer_free(&im);
            return GPC_ERR_BADFORMAT;
        }
        t->length = b - a;
        t->index = (gpc_u8 *)malloc((size_t)t->length);
        t->minimap_points = (pe - pm) / 2;
        t->minimap = (gpc_u8 *)malloc((size_t)(pe - pm));
        if (!t->index || !t->minimap) { gpc_exe_free(out); gpc_buffer_free(&im); return GPC_ERR_NOMEM; }
        memcpy(t->index, im.data + ds + a, (size_t)t->length);
        memcpy(t->minimap, im.data + ds + pm, (size_t)(pe - pm));
        for (k = 0; k < t->length; k++)
            if (t->index[k] >= GPC_PIECES) { gpc_exe_free(out); gpc_buffer_free(&im); return GPC_ERR_BADFORMAT; }
    }

    gpc_buffer_free(&im);
    return GPC_OK;
}

int gpc_track_net_turn(const GpcExeData *d, int race)
{
    const GpcRaceTrack *t = &d->race[race];
    int i, sum = 0;
    for (i = 0; i < t->length; i++) sum += d->piece[t->index[i]].curve;
    return sum;
}
