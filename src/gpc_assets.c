/*
 * gpc_assets.c - see gpc_assets.h for the format documentation.
 * C89, no SDL dependency.
 */
#include "gpc_assets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* little-endian readers                                               */
/* ------------------------------------------------------------------ */
static gpc_u16 rd16(const gpc_u8 *p)
{
    return (gpc_u16)(p[0] | (p[1] << 8));
}

static gpc_u32 rd32(const gpc_u8 *p)
{
    return (gpc_u32)p[0] | ((gpc_u32)p[1] << 8) |
           ((gpc_u32)p[2] << 16) | ((gpc_u32)p[3] << 24);
}

/* ------------------------------------------------------------------ */
/* buffers                                                             */
/* ------------------------------------------------------------------ */
void gpc_buffer_free(GpcBuffer *b)
{
    if (b) {
        free(b->data);
        b->data = NULL;
        b->size = 0;
    }
}

/* growable output used by the two unpack stages */
typedef struct Grow {
    gpc_u8 *p;
    gpc_u32 len;
    gpc_u32 cap;
    int     failed;
} Grow;

static void grow_init(Grow *g, gpc_u32 hint)
{
    g->len = 0;
    g->failed = 0;
    g->cap = hint ? hint : 256;
    g->p = (gpc_u8 *)malloc(g->cap);
    if (!g->p) g->failed = 1;
}

static int grow_reserve(Grow *g, gpc_u32 extra)
{
    gpc_u32 need, ncap;
    gpc_u8 *np;

    if (g->failed) return 0;
    need = g->len + extra;
    if (need < g->len) { g->failed = 1; return 0; }   /* overflow */
    if (need <= g->cap) return 1;
    ncap = g->cap;
    while (ncap < need) {
        gpc_u32 t = ncap * 2;
        if (t <= ncap) { ncap = need; break; }
        ncap = t;
    }
    np = (gpc_u8 *)realloc(g->p, ncap);
    if (!np) { g->failed = 1; return 0; }
    g->p = np;
    g->cap = ncap;
    return 1;
}

static void grow_put(Grow *g, gpc_u8 v)
{
    if (grow_reserve(g, 1)) g->p[g->len++] = v;
}

static void grow_fill(Grow *g, gpc_u8 v, gpc_u32 n)
{
    if (n && grow_reserve(g, n)) {
        memset(g->p + g->len, v, n);
        g->len += n;
    }
}

/* ------------------------------------------------------------------ */
/* whole-file read                                [gpc_load_raw 7b92]   */
/* ------------------------------------------------------------------ */
int gpc_read_file(const char *path, GpcBuffer *out)
{
    FILE *f;
    long len;
    gpc_u8 *buf;

    out->data = NULL;
    out->size = 0;

    f = fopen(path, "rb");
    if (!f) return GPC_ERR_IO;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return GPC_ERR_IO; }
    len = ftell(f);
    if (len < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return GPC_ERR_IO; }

    buf = (gpc_u8 *)malloc(len ? (size_t)len : 1);
    if (!buf) { fclose(f); return GPC_ERR_NOMEM; }
    if (len && fread(buf, 1, (size_t)len, f) != (size_t)len) {
        free(buf);
        fclose(f);
        return GPC_ERR_IO;
    }
    fclose(f);
    out->data = buf;
    out->size = (gpc_u32)len;
    return GPC_OK;
}

/* ------------------------------------------------------------------ */
/* stage 1: single escape byte, pattern repeat   [stage1 1000:7ae8]    */
/*   E <pattern> E <count>                                             */
/* ------------------------------------------------------------------ */
static int unpack_stage1(const gpc_u8 *in, gpc_u32 in_len, gpc_u8 esc, Grow *out)
{
    gpc_u32 pos = 0;
    long remaining = (long)in_len;      /* original: 32-bit counter in BX/[BP-22h] */

    while (remaining > 0) {
        gpc_u8 b;

        if (pos >= in_len) return GPC_ERR_TRUNCATED;
        b = in[pos++];
        if (b != esc) {
            grow_put(out, b);
            remaining--;
        } else {
            gpc_u32 pat_start = out->len;
            gpc_u32 pat_len, runs, r;
            unsigned cnt;

            for (;;) {
                if (pos >= in_len) return GPC_ERR_TRUNCATED;
                b = in[pos++];
                if (b == esc) break;
                grow_put(out, b);
                remaining--;
            }
            if (pos >= in_len) return GPC_ERR_TRUNCATED;
            cnt = in[pos++];
            pat_len = out->len - pat_start;

            /* The pattern is already present once.  The asm copies it
             * ((cnt-1) & 0xFF) more times, where a result of 0 means 256
             * (do-while on DL).  Real data never uses cnt 0 or 1. */
            runs = (gpc_u32)((cnt - 1u) & 0xFFu);
            if (runs == 0) runs = 256;
            if (pat_len) {
                if (!grow_reserve(out, pat_len * runs)) return GPC_ERR_NOMEM;
                for (r = 0; r < runs; r++) {
                    memcpy(out->p + out->len, out->p + pat_start, pat_len);
                    out->len += pat_len;
                }
            }
            remaining -= 3;             /* E, E, count */
        }
        if (out->failed) return GPC_ERR_NOMEM;
    }
    return GPC_OK;
}

/* ------------------------------------------------------------------ */
/* stage 2: special-byte code table              [stage2 1000:7a22]    */
/* ------------------------------------------------------------------ */
static int unpack_stage2(const gpc_u8 *in, gpc_u32 in_len,
                         const gpc_u8 *special, unsigned nspecial, Grow *out)
{
    gpc_u8 code[256];
    gpc_u32 pos = 0;
    long remaining = (long)in_len;
    unsigned k;

    memset(code, 0, sizeof(code));
    for (k = 0; k < nspecial; k++)
        code[special[k]] = (gpc_u8)(k + 1);   /* later entries win, as in the asm */

    while (remaining > 0) {
        gpc_u8 b, c;

        if (pos >= in_len) return GPC_ERR_TRUNCATED;
        b = in[pos++];
        c = code[b];

        if (c == 0) {
            grow_put(out, b);
            remaining -= 1;
        } else if (c == 1) {
            gpc_u32 cnt;
            if (pos + 2 > in_len) return GPC_ERR_TRUNCATED;
            cnt = in[pos++];
            b = in[pos++];
            grow_fill(out, b, cnt);
            remaining -= 3;
        } else if (c == 3) {
            gpc_u32 cnt;
            if (pos + 3 > in_len) return GPC_ERR_TRUNCATED;
            cnt = rd16(in + pos);
            pos += 2;
            b = in[pos++];
            grow_fill(out, b, cnt);
            remaining -= 4;
        } else {
            if (pos + 1 > in_len) return GPC_ERR_TRUNCATED;
            b = in[pos++];
            grow_fill(out, b, (gpc_u32)(c - 1));
            remaining -= 2;
        }
        if (out->failed) return GPC_ERR_NOMEM;
    }
    return GPC_OK;
}

/* ------------------------------------------------------------------ */
/* unpack                                      [gpc_unpack_file 798a]  */
/* ------------------------------------------------------------------ */
int gpc_unpack(const gpc_u8 *file, gpc_u32 file_size, GpcBuffer *out)
{
    gpc_u32 unpacked, stream_len, data_off;
    unsigned flags, n;
    const gpc_u8 *special, *stream;
    Grow g1, g2;
    int rc;

    out->data = NULL;
    out->size = 0;

    if (file_size < 9) return GPC_ERR_TRUNCATED;

    unpacked   = rd32(file + 0);
    stream_len = rd32(file + 4);
    flags      = file[8];
    n          = flags & 0x7F;
    data_off   = 9 + n;
    special    = file + 9;

    if (data_off > file_size) return GPC_ERR_TRUNCATED;
    if (stream_len > file_size - data_off) return GPC_ERR_TRUNCATED;
    stream = file + data_off;

    /* The original copies only 20 header bytes to its stack frame, so more
     * than 11 specials would read garbage there.  Real files must obey it. */
    if (n > 11) return GPC_ERR_BADFORMAT;

    if (flags > 0x80) {
        /* single stage: stage 2 straight from the file */
        grow_init(&g2, unpacked);
        if (g2.failed) return GPC_ERR_NOMEM;
        rc = unpack_stage2(stream, stream_len, special, n, &g2);
    } else {
        /* two stages: escape-RLE first, then the code-table RLE.
         * flags == 1 makes the original skip stage 1 yet still use its
         * (undefined) result, so it cannot occur in valid files. */
        if (flags == 1 || n < 2) return GPC_ERR_UNSUPPORTED;

        grow_init(&g1, unpacked);
        if (g1.failed) return GPC_ERR_NOMEM;
        rc = unpack_stage1(stream, stream_len, file[10], &g1);
        if (rc != GPC_OK) { free(g1.p); return rc; }

        grow_init(&g2, unpacked);
        if (g2.failed) { free(g1.p); return GPC_ERR_NOMEM; }
        rc = unpack_stage2(g1.p, g1.len, special, n, &g2);
        free(g1.p);
    }

    if (rc != GPC_OK) { free(g2.p); return rc; }

    /* The original trusts the header size; we only reject output that is
     * *larger* than announced (would overflow the DOS buffer). */
    if (g2.len > unpacked) { free(g2.p); return GPC_ERR_BADFORMAT; }

    out->data = g2.p;
    out->size = g2.len;
    return GPC_OK;
}

int gpc_load_packed(const char *path, GpcBuffer *out)
{
    GpcBuffer raw;
    int rc;

    rc = gpc_read_file(path, &raw);
    if (rc != GPC_OK) { out->data = NULL; out->size = 0; return rc; }
    rc = gpc_unpack(raw.data, raw.size, out);
    gpc_buffer_free(&raw);
    return rc;
}

/* ------------------------------------------------------------------ */
/* archive directory                         [gpc_locate_shape 7d95]   */
/* ------------------------------------------------------------------ */
int gpc_archive_open(GpcArchive *a, const gpc_u8 *data, gpc_u32 size)
{
    gpc_u32 need;

    memset(a, 0, sizeof(*a));
    if (!data || size < 6) return GPC_ERR_TRUNCATED;

    a->base  = data;
    a->size  = size;
    a->count = rd16(data + 4);
    a->data_start = 6 + 8 * (gpc_u32)a->count;

    need = a->data_start;
    if (need > size) { memset(a, 0, sizeof(*a)); return GPC_ERR_TRUNCATED; }
    return GPC_OK;
}

int gpc_archive_find(const GpcArchive *a, const char *name)
{
    char req[4];
    int i, j;

    /* pad the request with spaces, as the original does in place */
    for (j = 0; j < 4; j++) req[j] = ' ';
    for (j = 0; j < 4 && name[j] != '\0'; j++) req[j] = name[j];

    for (i = 0; i < (int)a->count; i++) {
        const gpc_u8 *e = a->base + 6 + 4 * i;
        int match = 1;
        for (j = 0; j < 4; j++) {
            if (e[j] == (gpc_u8)req[j]) continue;
            /* first mismatch: ok only if directory has NUL where we have ' ' */
            if (!(e[j] == 0 && req[j] == ' ')) match = 0;
            break;
        }
        if (match) return i;
    }
    return GPC_ERR_NOTFOUND;
}

void gpc_archive_entry_name(const GpcArchive *a, int index, char out[5])
{
    int j;
    const gpc_u8 *e = a->base + 6 + 4 * index;
    for (j = 0; j < 4; j++) out[j] = e[j] ? (char)e[j] : ' ';
    out[4] = '\0';
}

gpc_u32 gpc_archive_entry_offset(const GpcArchive *a, int index)
{
    const gpc_u8 *t = a->base + 6 + 4 * (gpc_u32)a->count + 4 * index;
    return a->data_start + rd32(t);
}

const gpc_u8 *gpc_archive_entry_data(const GpcArchive *a, int index)
{
    gpc_u32 off = gpc_archive_entry_offset(a, index);
    if (off > a->size) return NULL;
    return a->base + off;
}

gpc_u32 gpc_archive_entry_size(const GpcArchive *a, int index)
{
    gpc_u32 start = gpc_archive_entry_offset(a, index);
    gpc_u32 best = a->size;         /* end of file unless a later entry exists */
    int i;

    for (i = 0; i < (int)a->count; i++) {
        gpc_u32 o = gpc_archive_entry_offset(a, i);
        if (o > start && o < best) best = o;
    }
    return (start <= a->size) ? best - start : 0;
}

/* ------------------------------------------------------------------ */
/* shape header and pixels                                             */
/* ------------------------------------------------------------------ */
const gpc_u8 gpc_ega_palette[16][3] = {
    {0,0,0},{0,0,170},{0,170,0},{0,170,170},{170,0,0},{170,0,170},{170,85,0},{170,170,170},
    {85,85,85},{85,85,255},{85,255,85},{85,255,255},{255,85,85},{255,85,255},{255,255,85},{255,255,255}
};

const gpc_u8 gpc_cga_palette[4][3] = {
    {0,0,0},{85,255,255},{255,85,255},{255,255,255}
};

int gpc_shape_parse(GpcShapeHeader *h, const gpc_u8 *d, gpc_u32 avail, int cga)
{
    int i;
    gpc_u32 need;

    memset(h, 0, sizeof(*h));
    if (avail < GPC_SHAPE_HEADER_SIZE) return GPC_ERR_TRUNCATED;

    h->row_bytes = rd16(d + 0);
    h->height    = rd16(d + 2);
    h->unk4      = rd16(d + 4);
    h->unk6      = rd16(d + 6);
    h->x         = rd16(d + 8);
    h->y         = rd16(d + 10);
    for (i = 0; i < 4; i++) {
        h->plane_map[i]  = d[12 + i];
        h->hi_nibbles[i] = (gpc_u8)(d[12 + i] >> 4);
    }
    h->layer_info = rd32(d + 12);
    h->is_cga = cga ? 1 : 0;
    h->plane_size = (gpc_u32)h->row_bytes * (gpc_u32)(h->height & 0xFF);

    if (cga) {
        h->num_planes = 1;
    } else {
        int rgb;
        int max_mapped = -1;
        for (rgb = 0; rgb < 4; rgb++) {
            gpc_u32 mask = 1u << rgb;
            for (i = 0; i < 4; i++) {
                if (((h->layer_info >> (i * 8)) & mask) == mask) {
                    if (i > max_mapped) max_mapped = i;
                }
            }
        }
        h->num_planes = max_mapped + 1;
    }

    need = GPC_SHAPE_HEADER_SIZE + (gpc_u32)h->num_planes * h->plane_size;
    if (h->row_bytes == 0 || (h->height & 0xFF) == 0) {
        /* a header-only shape (rb/height may be tiny but non-zero) is fine,
         * zero dimensions are not */
        return GPC_ERR_BADFORMAT;
    }
    if (need > avail) return GPC_ERR_TRUNCATED;
    return GPC_OK;
}

int gpc_shape_is_mask(const GpcShapeHeader *h)
{
    return !h->is_cga && h->num_planes == 1 && (h->plane_map[0] & 0x0F) == 0x0F;
}

int gpc_shape_to_indexed(const GpcShapeHeader *h, const gpc_u8 *data,
                         gpc_u32 avail, gpc_u8 *dst)
{
    gpc_u32 width  = GPC_SHAPE_WIDTH(h);
    gpc_u32 height = GPC_SHAPE_HEIGHT(h);
    gpc_u32 need   = GPC_SHAPE_HEADER_SIZE + (gpc_u32)h->num_planes * h->plane_size;
    gpc_u32 x, y;
    const gpc_u8 *planes_data = data + GPC_SHAPE_HEADER_SIZE;

    if (need > avail) return GPC_ERR_TRUNCATED;
    memset(dst, 0, (size_t)(width * height));

    if (h->is_cga) {
        gpc_u32 mode = h->layer_info & 0xFFFF0000u;
        const gpc_u8 *plane = planes_data;

        if (mode == 0x00000000u) {
            /* CGA non-interlaced horiz-first */
            for (y = 0; y < height; y++) {
                gpc_u32 row_off = y * (width >> 2);
                gpc_u32 dst_row = y * width;
                for (x = 0; x < width; x++) {
                    unsigned shift = 6 - 2 * (x & 3);
                    dst[dst_row + x] = (gpc_u8)((plane[row_off + (x >> 2)] >> shift) & 3);
                }
            }
        } else if (mode == 0x00100000u) {
            /* CGA non-interlaced vert-first */
            for (x = 0; x < width; x++) {
                unsigned shift = 6 - 2 * (x & 3);
                gpc_u32 col_off = (x >> 2) * height;
                for (y = 0; y < height; y++)
                    dst[y * width + x] = (gpc_u8)((plane[col_off + y] >> shift) & 3);
            }
        } else if (mode == 0x00200000u) {
            /* CGA interlaced vert-first */
            for (x = 0; x < width; x++) {
                unsigned shift = 6 - 2 * (x & 3);
                gpc_u32 col = (x >> 2);
                for (y = 0; y < height; y++) {
                    gpc_u32 new_offset = (gpc_u32)abs((int)(height % 2) - (int)(y % 2)) * (height / 2);
                    gpc_u8 b = plane[new_offset + col * height + (y / 2)];
                    dst[y * width + x] = (gpc_u8)((b >> shift) & 3);
                }
            }
        } else if (mode == 0x00300000u) {
            /* CGA interlaced vert-first, alternate bytes between first and second half */
            for (x = 0; x < width; x++) {
                unsigned shift = 6 - 2 * (x & 3);
                gpc_u32 col = (x >> 2);
                for (y = 0; y < height; y++) {
                    gpc_u32 new_offset = (y % 2) * width * (height + (height % 2)) / 8;
                    gpc_u32 corrected_height = height + (1 - (y % 2) * 2) * (height % 2);
                    gpc_u8 b = plane[new_offset + (col * corrected_height + y) / 2];
                    dst[y * width + x] = (gpc_u8)((b >> shift) & 3);
                }
            }
        } else {
            /* fallback for unknown types */
            memset(dst, 0, (size_t)(width * height));
        }
        return GPC_OK;
    } else {
        /* EGA 16 colours */
        int color_mask[4];
        int is_vert[4];
        int rgb, p;
        gpc_u8 bg = (gpc_u8)((h->layer_info >> 12) & 0x0F);
        gpc_u32 row_bytes = width >> 3;

        for (p = 0; p < 4; p++) {
            color_mask[p] = 0;
            is_vert[p] = (h->layer_info & ((1u << p) << 20)) ? 1 : 0;
        }

        for (rgb = 0; rgb < 4; rgb++) {
            int mask = 1 << rgb;
            int m = -1;
            for (p = 0; p < 4; p++) {
                if (((h->layer_info >> (p * 8)) & (gpc_u32)mask) == (gpc_u32)mask)
                    m = p;
            }
            if (m != -1)
                color_mask[m] |= mask;
        }

        for (p = 0; p < h->num_planes; p++) {
            int cmask = color_mask[p];
            const gpc_u8 *plane;
            int vert;

            if (!cmask) continue;
            plane = planes_data + (gpc_u32)p * h->plane_size;
            vert = is_vert[p];

            for (y = 0; y < height; y++) {
                gpc_u32 dst_row = y * width;
                for (x = 0; x < width; x++) {
                    gpc_u32 col = x >> 3;
                    gpc_u32 idx = vert ? (col * height + y) : (col + y * row_bytes);
                    if (plane[idx] & (0x80 >> (x & 7)))
                        dst[dst_row + x] |= (gpc_u8)cmask;
                }
            }
        }

        if (bg != 0) {
            gpc_u32 total_px = width * height;
            gpc_u32 i;
            for (i = 0; i < total_px; i++)
                dst[i] ^= bg;
        }
        return GPC_OK;
    }
}

int gpc_mask_image_conflicts(const gpc_u8 *mask, const gpc_u8 *img, int w, int h)
{
    int i, n = w * h, bad = 0;
    for (i = 0; i < n; i++)
        if (mask[i] != 0 && img[i] != 0) bad++;
    return bad;
}

void gpc_blit_indexed(gpc_u8 *dst, int dst_pitch, int dst_w, int dst_h,
                      int x, int y, int w, int h,
                      const gpc_u8 *mask, const gpc_u8 *img)
{
    int sx, sy;

    for (sy = 0; sy < h; sy++) {
        int dy = y + sy;
        if (dy < 0 || dy >= dst_h) continue;
        for (sx = 0; sx < w; sx++) {
            int dx = x + sx;
            gpc_u8 *d;
            if (dx < 0 || dx >= dst_w) continue;
            d = dst + dy * dst_pitch + dx;
            if (mask) *d = (gpc_u8)((*d & mask[sy * w + sx]) | img[sy * w + sx]);
            else      *d = img[sy * w + sx];
        }
    }
}

/* ------------------------------------------------------------------ */
/* standings (.STM)                                                    */
/* ------------------------------------------------------------------ */
static void copy_cstr(char *dst, const gpc_u8 *src, int max)
{
    int i;
    for (i = 0; i < max && src[i]; i++) dst[i] = (char)src[i];
    dst[i] = '\0';
}

int gpc_standings_parse(GpcStandings *s, const gpc_u8 *d, gpc_u32 size)
{
    int i;

    memset(s, 0, sizeof(*s));
    if (size != GPC_STM_SIZE) return GPC_ERR_BADFORMAT;

    copy_cstr(s->tag, d, 10);
    for (i = 0; i < GPC_STM_RECORDS; i++) {
        const gpc_u8 *r = d + 10 + 28 * i;
        copy_cstr(s->rec[i].car, r, 4);
        s->rec[i].points = rd32(r + 4);
        copy_cstr(s->rec[i].name, r + 8, 20);
    }
    memcpy(s->tail, d + 290, 24);
    return GPC_OK;
}