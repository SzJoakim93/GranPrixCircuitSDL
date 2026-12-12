/*
 * gpc_assets_demo.c - sprite/archive inspection tool and self-test.
 *
 *   gpc_assets_demo --selftest
 *   gpc_assets_demo [-p] [-o out.bin] [-b bmp_dir] [-x ppm_dir] <file>
 *                  -p  file is packed (DSI packer), else raw
 *                  -o  also write the unpacked archive
 *                  -b  export every shape as a BMP (default: Out beside exe)
 *                  -x  export every shape as a PPM image into ppm_dir
 *                  (.PCS = CGA, anything else = EGA)
 *   gpc_assets_demo --stm <N.STM>      print championship standings
 *   gpc_assets_demo --audit [-p] <file.PES>   report mask/image pairs that conflict
 *
 * Prints the archive directory (names, offsets, sizes) and, for each entry
 * that parses as a shape header, its fields.
 */
#include "gpc_assets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define gpc_mkdir(path) _mkdir(path)
#else
#define gpc_mkdir(path) mkdir(path, 0777)
#endif
#include <SDL/SDL.h>

/* ------------------------------------------------------------------ */
static int is_cga_name(const char *path)
{
    size_t n = strlen(path);
    return n >= 4 && (path[n-4] == '.') &&
           (path[n-3] == 'P' || path[n-3] == 'p') &&
           (path[n-2] == 'C' || path[n-2] == 'c');       /* .PCS */
}

static void write_ppm(const char *path, const gpc_u8 *idx, int w, int h, int cga)
{
    FILE *f = fopen(path, "wb");
    int i, n = w * h;
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (i = 0; i < n; i++) {
        const gpc_u8 *c = cga ? gpc_cga_palette[idx[i] & 3] : gpc_ega_palette[idx[i] & 15];
        fwrite(c, 1, 3, f);
    }
    fclose(f);
}

static const char *base_name(const char *p)
{
    const char *s1 = strrchr(p, '/');
    const char *s2 = strrchr(p, '\\');
    const char *s = !s1 || (s2 && s2 > s1) ? s2 : s1;
    return s ? s + 1 : p;
}

static int executable_out_dir(const char *argv0, char *out, size_t out_size)
{
    const char *s1 = strrchr(argv0, '/');
    const char *s2 = strrchr(argv0, '\\');
    const char *s = !s1 || (s2 && s2 > s1) ? s2 : s1;
    int n;

    if (!s) n = snprintf(out, out_size, "Out");
    else n = snprintf(out, out_size, "%.*s%cOut",
                      (int)(s - argv0), argv0, *s);
    return n >= 0 && (size_t)n < out_size;
}

static int ensure_directory(const char *path)
{
    struct stat st;

    if (stat(path, &st) == 0) return (st.st_mode & S_IFMT) == S_IFDIR;
    if (gpc_mkdir(path) == 0) return 1;
    if (stat(path, &st) == 0) return (st.st_mode & S_IFMT) == S_IFDIR;
    return 0;
}

static int write_bmp(const char *path, const gpc_u8 *idx, int w, int h, int cga)
{
    SDL_Surface *surface;
    int x, y, rc = 1;

    surface = SDL_CreateRGBSurface(SDL_SWSURFACE, w, h, 32, 0, 0, 0, 0);
    if (!surface) {
        fprintf(stderr, "cannot create BMP surface: %s\n", SDL_GetError());
        return 1;
    }
    if (SDL_MUSTLOCK(surface) && SDL_LockSurface(surface) != 0) {
        fprintf(stderr, "cannot lock BMP surface: %s\n", SDL_GetError());
        SDL_FreeSurface(surface);
        return 1;
    }

    for (y = 0; y < h; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)surface->pixels + y * surface->pitch);
        for (x = 0; x < w; x++) {
            const gpc_u8 *color = cga
                ? gpc_cga_palette[idx[y * w + x] & 3]
                : gpc_ega_palette[idx[y * w + x] & 15];
            row[x] = SDL_MapRGB(surface->format, color[0], color[1], color[2]);
        }
    }
    if (SDL_MUSTLOCK(surface)) SDL_UnlockSurface(surface);

    if (SDL_SaveBMP(surface, path) != 0)
        fprintf(stderr, "cannot write %s: %s\n", path, SDL_GetError());
    else
        rc = 0;
    SDL_FreeSurface(surface);
    return rc;
}

static int dump(const char *path, int packed, const char *outpath,
                const char *xdir, const char *bmpdir)
{
    GpcBuffer b;
    GpcArchive a;
    int rc, i;
    int cga = is_cga_name(path);

    rc = packed ? gpc_load_packed(path, &b) : gpc_read_file(path, &b);
    if (rc != GPC_OK) {
        fprintf(stderr, "%s: load failed (%d)\n", path, rc);
        return 1;
    }
    printf("%s: %lu bytes%s\n", path, (unsigned long)b.size,
           packed ? " (unpacked)" : "");
    if (outpath) {
        FILE *o = fopen(outpath, "wb");
        if (!o || fwrite(b.data, 1, b.size, o) != b.size) {
            fprintf(stderr, "cannot write %s\n", outpath);
            if (o) fclose(o);
            gpc_buffer_free(&b);
            return 1;
        }
        fclose(o);
    }

    rc = gpc_archive_open(&a, b.data, b.size);
    if (rc != GPC_OK) {
        printf("not an archive (rc=%d); first bytes:", rc);
        for (i = 0; i < 16 && (gpc_u32)i < b.size; i++) printf(" %02x", b.data[i]);
        printf("\n");
        gpc_buffer_free(&b);
        return 0;
    }
    printf("archive: %u entries, data_start=%lu, mode=%s\n", (unsigned)a.count,
           (unsigned long)a.data_start, cga ? "CGA" : "EGA");

    if (!ensure_directory(bmpdir)) {
        fprintf(stderr, "cannot create or access output directory %s\n", bmpdir);
        gpc_buffer_free(&b);
        return 1;
    }

    for (i = 0; i < (int)a.count; i++) {
        char nm[5];
        GpcShapeHeader h;
        gpc_u32 sz = gpc_archive_entry_size(&a, i);
        const gpc_u8 *d = gpc_archive_entry_data(&a, i);

        gpc_archive_entry_name(&a, i, nm);
        printf("%3d  %-4s  off=%-8lu size=%-7lu", i, nm,
               (unsigned long)gpc_archive_entry_offset(&a, i), (unsigned long)sz);
        if (d && gpc_shape_parse(&h, d, sz, cga) == GPC_OK) {
            gpc_u32 w = GPC_SHAPE_WIDTH(&h), ht = GPC_SHAPE_HEIGHT(&h);
            printf("  %lux%lu planes=%d map=%02x%02x%02x%02x%s%s",
                   (unsigned long)w, (unsigned long)ht, h.num_planes,
                   h.plane_map[0], h.plane_map[1], h.plane_map[2], h.plane_map[3],
                   gpc_shape_is_mask(&h) ? " MASK" : "",
                   (GPC_SHAPE_HEADER_SIZE + (gpc_u32)h.num_planes * h.plane_size == sz)
                       ? "" : " (size mismatch)");
            {
                gpc_u8 *px = (gpc_u8 *)malloc((size_t)(w * ht));
                char fn[1024];
                char safe_name[5];
                int j, n;
                char separator = strchr(bmpdir, '\\') ? '\\' : '/';

                if (!px) {
                    fprintf(stderr, "cannot allocate pixels for %s entry %d\n", path, i);
                    gpc_buffer_free(&b);
                    return 1;
                }
                if (gpc_shape_to_indexed(&h, d, sz, px) != GPC_OK) {
                    fprintf(stderr, "cannot decode %s entry %d\n", path, i);
                    free(px);
                    gpc_buffer_free(&b);
                    return 1;
                }
                for (j = 0; j < 4; j++)
                    safe_name[j] = (isalnum((unsigned char)nm[j]) || nm[j] == '-')
                        ? nm[j] : '_';
                safe_name[4] = '\0';
                n = snprintf(fn, sizeof(fn), "%s%c%s_%03d_%s.bmp",
                             bmpdir, separator, base_name(path), i, safe_name);
                if (n < 0 || (size_t)n >= sizeof(fn) ||
                    write_bmp(fn, px, (int)w, (int)ht, cga) != 0) {
                    if (n < 0 || (size_t)n >= sizeof(fn))
                        fprintf(stderr, "BMP output path is too long\n");
                    free(px);
                    gpc_buffer_free(&b);
                    return 1;
                }
                printf("  -> %s\n", fn);
                if (xdir) {
                    char ppm_path[1024];
                    n = snprintf(ppm_path, sizeof(ppm_path), "%s/%s_%03d_%s.ppm",
                                 xdir, base_name(path), i, safe_name);
                    if (n >= 0 && (size_t)n < sizeof(ppm_path))
                        write_ppm(ppm_path, px, (int)w, (int)ht, cga);
                }
                free(px);
            }
        }
        printf("\n");
    }
    gpc_buffer_free(&b);
    return 0;
}

static int dump_stm(const char *path)
{
    GpcBuffer b;
    GpcStandings s;
    int i;

    if (gpc_read_file(path, &b) != GPC_OK) { fprintf(stderr, "read failed\n"); return 1; }
    if (gpc_standings_parse(&s, b.data, b.size) != GPC_OK) {
        fprintf(stderr, "%s: not a %d byte standings file\n", path, GPC_STM_SIZE);
        gpc_buffer_free(&b);
        return 1;
    }
    printf("tag \"%s\"\n", s.tag);
    for (i = 0; i < GPC_STM_RECORDS; i++)
        printf("%s car %-3s %3lu pts  %s\n", i == 0 ? "player" : "      ",
               s.rec[i].car, (unsigned long)s.rec[i].points, s.rec[i].name);
    gpc_buffer_free(&b);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Mask/image consistency audit (EGA archives).                        */
/* Pairs: UPPERCASE name + lowercase twin (BEND/bend), and the sign     */
/* masks mskA..mskH with 050x/100x/150x.  A pair is suspicious when the */
/* image draws pixels where the mask keeps the background.              */
/* ------------------------------------------------------------------ */
static int audit_pair(const GpcArchive *a, const char *mname, const char *iname)
{
    int mi = gpc_archive_find(a, mname), ii = gpc_archive_find(a, iname);
    GpcShapeHeader mh, ih;
    gpc_u8 *mp, *ip;
    int w, h, bad = 0;

    if (mi < 0 || ii < 0) return 0;
    if (gpc_shape_parse(&mh, gpc_archive_entry_data(a, mi), gpc_archive_entry_size(a, mi), 0) != GPC_OK ||
        gpc_shape_parse(&ih, gpc_archive_entry_data(a, ii), gpc_archive_entry_size(a, ii), 0) != GPC_OK)
        return 0;
    if (mh.row_bytes != ih.row_bytes || GPC_SHAPE_HEIGHT(&mh) != GPC_SHAPE_HEIGHT(&ih)) {
        printf("  %-4s / %-4s: sizes differ, skipped\n", mname, iname);
        return 0;
    }
    w = (int)GPC_SHAPE_WIDTH(&mh);
    h = (int)GPC_SHAPE_HEIGHT(&mh);
    mp = (gpc_u8 *)malloc((size_t)(w * h));
    ip = (gpc_u8 *)malloc((size_t)(w * h));
    if (mp && ip &&
        gpc_shape_to_indexed(&mh, gpc_archive_entry_data(a, mi), gpc_archive_entry_size(a, mi), mp) == GPC_OK &&
        gpc_shape_to_indexed(&ih, gpc_archive_entry_data(a, ii), gpc_archive_entry_size(a, ii), ip) == GPC_OK) {
        bad = gpc_mask_image_conflicts(mp, ip, w, h);
        if (bad)
            printf("  %-4s / %-4s: %d of %d pixels conflict\n", mname, iname, bad, w * h);
    }
    free(mp);
    free(ip);
    return bad ? 1 : 0;
}

static int audit_archive(const char *path, int packed)
{
    GpcBuffer b;
    GpcArchive a;
    int i, j, flagged = 0, rc;

    if (is_cga_name(path)) { printf("%s: audit applies to EGA (.PES) archives only\n", path); return 0; }
    rc = packed ? gpc_load_packed(path, &b) : gpc_read_file(path, &b);
    if (rc != GPC_OK || gpc_archive_open(&a, b.data, b.size) != GPC_OK) {
        fprintf(stderr, "%s: cannot open archive\n", path);
        if (rc == GPC_OK) gpc_buffer_free(&b);
        return 1;
    }
    printf("%s: mask/image audit\n", path);
    for (i = 0; i < (int)a.count; i++) {
        char nm[5], lo[5];
        int has_lower = 0, has_upper = 0;

        gpc_archive_entry_name(&a, i, nm);
        for (j = 0; j < 4; j++) {
            if (nm[j] >= 'a' && nm[j] <= 'z') has_lower = 1;
            if (nm[j] >= 'A' && nm[j] <= 'Z') has_upper = 1;
        }
        if (nm[0] == 'm' && nm[1] == 's' && nm[2] == 'k' && nm[3] >= 'A' && nm[3] <= 'H') {
            static const char *pre[3] = { "050", "100", "150" };
            for (j = 0; j < 3; j++) {
                sprintf(lo, "%s%c", pre[j], nm[3] - 'A' + 'a');
                flagged += audit_pair(&a, nm, lo);
            }
        } else if (has_upper && !has_lower) {
            for (j = 0; j < 4; j++) lo[j] = (nm[j] >= 'A' && nm[j] <= 'Z') ? (char)(nm[j] + 32) : nm[j];
            lo[4] = '\0';
            if (strcmp(lo, nm) != 0) flagged += audit_pair(&a, nm, lo);
        }
    }
    printf("%s: %d suspicious pair(s)\n", path, flagged);
    gpc_buffer_free(&b);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Independent encoders written from the format description.           */
/* ------------------------------------------------------------------ */
static void put32(gpc_u8 *p, gpc_u32 v)
{
    p[0] = (gpc_u8)v; p[1] = (gpc_u8)(v >> 8);
    p[2] = (gpc_u8)(v >> 16); p[3] = (gpc_u8)(v >> 24);
}

/* stage-2 encoder: specials = {0xF0 (code1: 8-bit run), 0xF1 (code2: literal esc),
 *                              0xF2 (code3: 16-bit run), 0xF3 (code4: run of 3)} */
static unsigned enc_stage2(const gpc_u8 *in, unsigned n, gpc_u8 *out)
{
    unsigned i = 0, o = 0;
    while (i < n) {
        unsigned run = 1;
        gpc_u8 v = in[i];
        while (i + run < n && in[i + run] == v && run < 65535) run++;
        if (run >= 300) {
            out[o++] = 0xF2; out[o++] = (gpc_u8)run; out[o++] = (gpc_u8)(run >> 8);
            out[o++] = v; i += run;
        } else if (run >= 5) {
            out[o++] = 0xF0; out[o++] = (gpc_u8)run; out[o++] = v; i += run;
        } else if (run >= 3) {
            out[o++] = 0xF3; out[o++] = v; i += 3;
        } else {
            if (v >= 0xF0 && v <= 0xF3) { out[o++] = 0xF1; out[o++] = v; }
            else out[o++] = v;
            i++;
        }
    }
    return o;
}

/* stage-1 encoder with escape byte 0xF1: pattern "ab" x 5 etc. */
static unsigned enc_stage1(const gpc_u8 *in, unsigned n, gpc_u8 esc, gpc_u8 *out)
{
    unsigned i = 0, o = 0;
    while (i < n) {
        /* look for a 2-byte pattern repeated >= 3 times */
        unsigned reps = 1;
        if (i + 1 < n && in[i] != esc && in[i + 1] != esc) {
            while (i + 2 * (reps + 1) <= n &&
                   in[i + 2 * reps] == in[i] && in[i + 2 * reps + 1] == in[i + 1] &&
                   reps < 200) reps++;
        }
        if (reps >= 3) {
            out[o++] = esc; out[o++] = in[i]; out[o++] = in[i + 1];
            out[o++] = esc; out[o++] = (gpc_u8)reps;
            i += 2 * reps;
        } else {
            if (in[i] == esc) { printf("test data contains escape\n"); exit(2); }
            out[o++] = in[i++];
        }
    }
    return o;
}

static int selftest(void)
{
    static gpc_u8 plain[4000];
    static gpc_u8 s2[8000], s1[8000], file[9000];
    gpc_u8 *tmp;
    GpcBuffer out;
    unsigned i, n2, n1;
    int fails = 0, rc;

    /* build test data: runs, patterns, and the special bytes themselves */
    for (i = 0; i < sizeof(plain); i++) plain[i] = (gpc_u8)(i * 7 + (i >> 5));
    memset(plain + 100, 0x55, 1000);                 /* 16-bit run  */
    memset(plain + 1200, 0x33, 20);                  /* 8-bit run   */
    memset(plain + 1300, 0x44, 3);                   /* run of 3    */
    plain[1400] = 0xF0; plain[1401] = 0xF1; plain[1402] = 0xF2; plain[1403] = 0xF3;
    for (i = 0; i < 40; i += 2) { plain[2000 + i] = 0x12; plain[2001 + i] = 0x34; }
    for (i = 0; i < sizeof(plain); i++)              /* keep 0xF1 out of stage-1 input */
        if (plain[i] == 0xF1 && !(i >= 1400 && i <= 1403)) plain[i] = 0xF4;

    /* ---- single stage (flags = 0x80 | 4) ---- */
    n2 = enc_stage2(plain, sizeof(plain), s2);
    put32(file + 0, sizeof(plain));
    put32(file + 4, n2);
    file[8] = 0x84;
    file[9] = 0xF0; file[10] = 0xF1; file[11] = 0xF2; file[12] = 0xF3;
    memcpy(file + 13, s2, n2);
    rc = gpc_unpack(file, 13 + n2, &out);
    if (rc != GPC_OK || out.size != sizeof(plain) ||
        memcmp(out.data, plain, sizeof(plain)) != 0) {
        printf("FAIL single-stage rc=%d\n", rc); fails++;
    } else printf("ok   single-stage (%u -> %u bytes)\n", n2, (unsigned)out.size);
    gpc_buffer_free(&out);

    /* ---- two stages (flags = 4, escape = special[1] = 0xF1) ----
     * stage-1 escape bytes must not appear in the stage-1 *input*, but the
     * stage-1 output is then fed to stage 2 which has 0xF1 as a special, so
     * encode order is: plain -> stage2 encode -> stage1 encode. */
    n2 = enc_stage2(plain, sizeof(plain), s2);
    tmp = s2;
    /* stage 1 input is the stage-2 stream; it contains 0xF1 only as the
     * literal-escape code, so use a different stage-1 escape for the test
     * would break the "escape == special[1]" rule.  Instead make the
     * stage-2 stream free of 0xF1 by re-encoding without that data. */
    {
        static gpc_u8 plain2[3000];
        for (i = 0; i < sizeof(plain2); i++) plain2[i] = (gpc_u8)((i * 5 + 1) & 0x7F);
        for (i = 0; i < 60; i += 2) { plain2[500 + i] = 0x21; plain2[501 + i] = 0x43; }
        memset(plain2 + 900, 0x66, 700);
        n2 = enc_stage2(plain2, sizeof(plain2), s2);
        tmp = s2;
        n1 = enc_stage1(tmp, n2, 0xF1, s1);
        put32(file + 0, sizeof(plain2));
        put32(file + 4, n1);
        file[8] = 0x04;
        file[9] = 0xF0; file[10] = 0xF1; file[11] = 0xF2; file[12] = 0xF3;
        memcpy(file + 13, s1, n1);
        rc = gpc_unpack(file, 13 + n1, &out);
        if (rc != GPC_OK || out.size != sizeof(plain2) ||
            memcmp(out.data, plain2, sizeof(plain2)) != 0) {
            printf("FAIL two-stage rc=%d\n", rc); fails++;
        } else printf("ok   two-stage    (%u -> %u -> %u bytes)\n", n1, n2, (unsigned)out.size);
        gpc_buffer_free(&out);
    }

    /* ---- archive lookup ---- */
    {
        static gpc_u8 arc[6 + 8 * 3 + 40];
        GpcArchive a;
        memset(arc, 0, sizeof(arc));
        arc[4] = 3;                                  /* 3 entries */
        memcpy(arc + 6,  "dash", 4);
        memcpy(arc + 10, "ab\0\0", 4);               /* NUL padded name */
        memcpy(arc + 14, "SM00", 4);
        put32(arc + 18, 0);  put32(arc + 22, 16);  put32(arc + 26, 24);
        if (gpc_archive_open(&a, arc, sizeof(arc)) != GPC_OK ||
            gpc_archive_find(&a, "dash") != 0 ||
            gpc_archive_find(&a, "ab") != 1 ||
            gpc_archive_find(&a, "SM00") != 2 ||
            gpc_archive_find(&a, "nope") != GPC_ERR_NOTFOUND ||
            gpc_archive_entry_offset(&a, 2) != 30 + 24 ||
            gpc_archive_entry_size(&a, 1) != 8) {
            printf("FAIL archive\n"); fails++;
        } else printf("ok   archive lookup\n");
    }

    /* ---- shape decode: 16x2 EGA, planes 1,2,4,8, column-major ---- */
    {
        gpc_u8 sh[16 + 4 * 4], px[16 * 2];
        GpcShapeHeader h;
        int ok;
        memset(sh, 0, sizeof(sh));
        sh[0] = 2; sh[2] = 2;                      /* row_bytes=2 height=2 */
        sh[12] = 1; sh[13] = 2; sh[14] = 0xF4; sh[15] = 8; /* 0xF4 sets vertical flags (bits 20..23) */
        /* plane 0: pixel (x=0,y=0) and (x=9,y=1); column-major idx = xb*h+y */
        sh[16 + 0 * 4 + 0 * 2 + 0] = 0x80;
        sh[16 + 0 * 4 + 1 * 2 + 1] = 0x40;
        /* plane 3: pixel (x=0,y=0) */
        sh[16 + 3 * 4 + 0] = 0x80;
        ok = gpc_shape_parse(&h, sh, sizeof(sh), 0) == GPC_OK &&
             h.num_planes == 4 &&
             gpc_shape_to_indexed(&h, sh, sizeof(sh), px) == GPC_OK &&
             px[0] == 9 && px[1 * 16 + 9] == 1 && px[5] == 0;
        if (!ok) { printf("FAIL EGA shape\n"); fails++; }
        else printf("ok   EGA shape decode\n");
    }
    {
        gpc_u8 sh[16 + 2 * 2], px[8 * 2];
        GpcShapeHeader h;
        memset(sh, 0, sizeof(sh));
        sh[0] = 2; sh[2] = 2;
        sh[13] = 0x10;                             /* 0x00100000: vertical CGA */
        sh[16 + 0] = 0xE4;                         /* col 0,row 0: 3 2 1 0 */
        sh[16 + 3] = 0x1B;                         /* col 1,row 1: 0 1 2 3 */
        if (gpc_shape_parse(&h, sh, sizeof(sh), 1) != GPC_OK ||
            gpc_shape_to_indexed(&h, sh, sizeof(sh), px) != GPC_OK ||
            px[0] != 3 || px[1] != 2 || px[2] != 1 || px[3] != 0 ||
            px[8 + 4] != 0 || px[8 + 7] != 3) {
            printf("FAIL CGA shape\n"); fails++;
        } else printf("ok   CGA shape decode\n");
    }

    printf(fails ? "SELFTEST FAILED\n" : "all tests passed\n");
    return fails != 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--selftest") == 0) return selftest();
    {
        int packed = 0, i = 1;
        const char *o = NULL, *x = NULL, *bmpdir = NULL;
        char default_bmpdir[1024];
        if (argc >= 3 && strcmp(argv[1], "--stm") == 0) return dump_stm(argv[2]);
        if (argc >= 3 && strcmp(argv[1], "--audit") == 0) return audit_archive(argv[argc - 1], strcmp(argv[2], "-p") == 0);
        while (i < argc - 1) {
            if (strcmp(argv[i], "-p") == 0) { packed = 1; i++; }
            else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc - 1) { o = argv[i + 1]; i += 2; }
            else if (strcmp(argv[i], "-x") == 0 && i + 1 < argc - 1) { x = argv[i + 1]; i += 2; }
            else if (strcmp(argv[i], "-b") == 0 && i + 1 < argc - 1) { bmpdir = argv[i + 1]; i += 2; }
            else break;
        }
        if (i == argc - 1) {
            if (!bmpdir) {
                if (!executable_out_dir(argv[0], default_bmpdir, sizeof(default_bmpdir))) {
                    fprintf(stderr, "cannot determine default output directory\n");
                    return 1;
                }
                bmpdir = default_bmpdir;
            }
            return dump(argv[i], packed, o, x, bmpdir);
        }
    }
    fprintf(stderr, "usage: %s --selftest | --stm file.STM | --audit [-p] file |\n"
                    "       [-p] [-o unpacked.bin] [-b bmp_dir] [-x ppm_dir] file\n", argv[0]);
    return 2;
}