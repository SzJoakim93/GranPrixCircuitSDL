/*
 * gpc_assets.h - Grand Prix Circuit (Accolade / Distinctive Software, 1988)
 *                asset container formats and loader API.
 *
 * Derived from analysis of the DOS executable (16-bit real mode).
 * Ghidra function names used in the project are given in [brackets]
 * so every routine here can be traced back to the original code.
 *
 * Portability notes (SDL 1.2 / retro targets):
 *   - C89, no SDL dependency in this layer.
 *   - All multi-byte values in the files are LITTLE-ENDIAN (x86).  They are
 *     always read byte-by-byte, never by overlaying a struct on the buffer,
 *     so the code is endian- and alignment-safe (big-endian PPC/68k OK).
 *
 * Confidence legend used in comments:
 *   [VERIFIED]    read directly from the disassembly of the loader
 *   [INFERRED]    deduced from how the original code consumes the data
 *   [UNKNOWN]     seen but purpose not yet determined
 */
#ifndef GPC_ASSETS_H
#define GPC_ASSETS_H

#include <stddef.h>

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 199901L
#include <stdint.h>
typedef uint8_t  gpc_u8;
typedef uint16_t gpc_u16;
typedef uint32_t gpc_u32;
#else
typedef unsigned char  gpc_u8;
typedef unsigned short gpc_u16;
typedef unsigned long  gpc_u32;     /* 32 bits on every pre-C99 target we care about */
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Error codes                                                         */
/* ------------------------------------------------------------------ */
enum {
    GPC_OK = 0,
    GPC_ERR_IO = -1,        /* fopen/fread failed                      */
    GPC_ERR_NOMEM = -2,
    GPC_ERR_TRUNCATED = -3, /* header or stream ends early             */
    GPC_ERR_BADFORMAT = -4, /* header fields make no sense             */
    GPC_ERR_NOTFOUND = -5,  /* shape name not in archive directory     */
    GPC_ERR_UNSUPPORTED = -6
};

/* A memory block owned by the caller (free with gpc_buffer_free). */
typedef struct GpcBuffer {
    gpc_u8 *data;
    gpc_u32 size;
} GpcBuffer;

void gpc_buffer_free(GpcBuffer *b);

/* ------------------------------------------------------------------ */
/* Level 1: whole-file I/O                                             */
/* ------------------------------------------------------------------ */

/* Load a file verbatim.                      [gpc_load_raw   1000:7b92] */
int gpc_read_file(const char *path, GpcBuffer *out);

/*
 * Packed file ("DSI packer") on-disk layout:           [VERIFIED]
 *
 *   off  size  field
 *   ---  ----  ---------------------------------------------------------
 *    0    4    unpacked_size   u32  final size in bytes
 *                              (read by gpc_get_unpacked_paragraphs 6a6e)
 *    4    4    stream_len      u32  length of the compressed stream that
 *                              follows the header (stage-1 input length
 *                              for 2-stage files, else stage-2 input)
 *    8    1    flags           bit7 set  -> single stage (stage 2 only)
 *                              bit7 clear-> stage 1, then stage 2
 *                              bits0-6   -> n = number of "special" bytes
 *    9    n    special[n]      the stage-2 code table, see below
 *  9+n    ...  stream
 *
 * Stage 1 [gpc_unpack_stage1_escape_rle 1000:7ae8]
 *   One escape byte E = file[10] (== special[1]).  Other bytes are copied.
 *   On E:   E <pattern bytes...> E <count>
 *   emits the pattern <count> times.
 *
 * Stage 2 [gpc_unpack_stage2_codetable_rle 1000:7a22]
 *   Byte special[k] gets code k+1.  Bytes with no code are literals.
 *     code 1 : S <cnt8>  <val>   -> val x cnt8
 *     code 3 : S <cnt16> <val>   -> val x cnt16   (cnt16 little endian)
 *     other  : S <val>           -> val x (code-1)   (code 2 = one literal,
 *                                   i.e. the way to emit a special byte)
 *
 * The original unpacks in place inside a DOS paragraph buffer; the port
 * uses separate heap buffers.
 */
int gpc_unpack(const gpc_u8 *file, gpc_u32 file_size, GpcBuffer *out);

/* read + unpack.                             [gpc_load_packed 1000:7bc2] */
int gpc_load_packed(const char *path, GpcBuffer *out);

/* ------------------------------------------------------------------ */
/* Level 2: archive directory ("shape file")                           */
/* ------------------------------------------------------------------ */
/*
 * Layout of an (unpacked) archive:                      [VERIFIED]
 *
 *   off     size   field
 *   ------  -----  --------------------------------------------------
 *    0       4     archive_size u32 == total unpacked size [VERIFIED on data]
 *    4       2     count        u16  number of entries (N)
 *    6       4*N   name[i]      4 ASCII bytes, space or NUL padded
 *    6+4N    4*N   offset[i]    u32, relative to data_start
 *    6+8N    ...   entry data   data_start = 6 + 8*N
 *
 * Lookup [gpc_locate_shape 1000:7d95]: the requested name is space-padded
 * to 4 bytes; an entry matches if all 4 bytes are equal, or if the first
 * differing byte is NUL in the directory and ' ' in the request.
 * The directory stores start offsets only; sizes are derived from the next
 * entry (see gpc_archive_entry_size).
 *
 * Note: the original loop runs one iteration too many (it also compares
 * the first offset as if it were a name).  Harmless; not reproduced.
 */
typedef struct GpcArchive {
    const gpc_u8 *base;      /* start of the archive (not owned)        */
    gpc_u32 size;
    gpc_u16 count;
    gpc_u32 data_start;      /* 6 + 8 * count                           */
} GpcArchive;

int gpc_archive_open(GpcArchive *a, const gpc_u8 *data, gpc_u32 size);

/* name: up to 4 chars. Returns index or negative GPC_ERR_NOTFOUND. */
int gpc_archive_find(const GpcArchive *a, const char *name);

void gpc_archive_entry_name(const GpcArchive *a, int index, char out[5]);
gpc_u32 gpc_archive_entry_offset(const GpcArchive *a, int index); /* abs. */
gpc_u32 gpc_archive_entry_size(const GpcArchive *a, int index);
const gpc_u8 *gpc_archive_entry_data(const GpcArchive *a, int index);

/* ------------------------------------------------------------------ */
/* Level 3: shape (bitmap) header and pixel data                       */
/* ------------------------------------------------------------------ */
/*
 * Verified against CAR1.PES, F1SELECT.PES, XTRACKA.PES (106/106 entries
 * have exactly the size predicted below) and visually: F1SELECT "all_"
 * renders as the "Choose Game Type" screen, CAR1 "dash" as the cockpit.
 *
 * File extension selects the video mode the art was made for:
 *   .PES = EGA, 16 colours, 4 bit-planes        (decoded by this library)
 *   .PCS = CGA, 4 colours, 2 bits per pixel     (decoded, see below)
 * A game directory has both; the original picks one per video mode.
 *
 * 16-byte header (little endian):
 *   off  size  field
 *    0    2    row_bytes   bytes per pixel row of one plane (width / 8 EGA,
 *                          width / 4 CGA)
 *    2    2    height      only the low byte is used
 *    4    2    unk4        anchor / hot-spot X
 *    6    2    unk6        anchor / hot-spot Y
 *    8    2    x           DEFAULT SCREEN POSITION in pixels (dash: 0,111;
 *                          BEND: 32,101). The blitters read it directly
 *   10    2    y           (x>>3 = byte column, x&7 = bit shift, y = row)
 *   12    4    plane_map[4] / layer_info (u32 little endian)
 *
 * EGA data (.PES, 16 colours):
 *   The 32-bit layer_info word (offset 12) encodes plane mapping, layout,
 *   and background color across its nibbles:
 *     bits  0..3   color plane(s) fed by layer 0
 *     bits  4..7   not used
 *     bits  8..11  color plane(s) fed by layer 1
 *     bits 12..15  background color (XORed with final color index)
 *     bits 16..19  color plane(s) fed by layer 2
 *     bits 20..23  plane orientation bitmask (bit 20+p set -> plane p is
 *                  column-major / vertical, else row-major / horizontal)
 *     bits 24..27  color plane(s) fed by layer 3
 *     bits 28..31  not used
 *   Stored planes (num_planes = max mapped layer + 1) follow the header.
 *   Each plane is row_bytes*height bytes.
 *
 * CGA data (.PCS, 4 colours):
 *   A single plane of row_bytes*height bytes. layer_info & 0xFFFF0000 defines
 *   the pixel storage order:
 *     0x00000000: horizontal row-major
 *     0x00100000: vertical column-major
 *     0x00200000: interlaced vertical column-major
 *     0x00300000: interlaced vertical column-major, alternate half-images
 *
 * Mask pairs (transparent sprites): the archive holds an UPPER-case mask
 * shape and a lower-case colour image with the same size, e.g. BEND/bend,
 * LMIR/lmir, RMIR/rmir, gnab/gnob, helM/helm. In XTRACKA the masks
 * mskA..mskH are shared by the pre-scaled sign series 050a..050h,
 * 100a..100h and 150a..150h. A mask is a 1-plane shape with
 * (plane_map[0] & 0x0F) == 0x0F. Draw with:
 *      screen = (screen AND mask) OR image
 * (mask bit 1 keeps the background, bit 0 is replaced by the sprite).
 */
typedef struct GpcShapeHeader {
    gpc_u16 row_bytes;
    gpc_u16 height;           /* raw word; use (height & 0xFF) */
    gpc_u16 unk4;
    gpc_u16 unk6;
    gpc_u16 x;
    gpc_u16 y;
    gpc_u8  plane_map[4];     /* raw bytes 12..15 */
    gpc_u32 layer_info;       /* 32-bit little-endian word at 12..15 */
    int     num_planes;       /* EGA: stored planes; CGA: 1               */
    gpc_u8  hi_nibbles[4];    /* plane_map[i] >> 4                        */
    gpc_u32 plane_size;       /* row_bytes * (height & 0xFF)              */
    int     is_cga;
} GpcShapeHeader;

#define GPC_SHAPE_HEADER_SIZE 16

/* Parse an EGA (.PES) / CGA (.PCS) shape header; checks that the data fits. */
int gpc_shape_parse(GpcShapeHeader *h, const gpc_u8 *data, gpc_u32 avail, int cga);

/* Pixel size helpers */
#define GPC_SHAPE_WIDTH(h)  ((gpc_u32)(h)->row_bytes * ((h)->is_cga ? 4u : 8u))
#define GPC_SHAPE_HEIGHT(h) ((gpc_u32)((h)->height & 0xFFu))

/* 1 if this is a 1-plane all-colour-bits mask (see "Mask pairs"). */
int gpc_shape_is_mask(const GpcShapeHeader *h);

/*
 * Expand to 8-bit chunky colour indices, width*height bytes
 * (EGA: 0..15, CGA: 0..3).  Works for both modes.
 */
int gpc_shape_to_indexed(const GpcShapeHeader *h, const gpc_u8 *data,
                         gpc_u32 avail, gpc_u8 *dst);

/*
 * Draw a decoded shape into an 8-bit surface with clipping.
 * mask may be NULL (opaque copy).  Per pixel:  dst = (dst & mask) | img
 * (mask and img are w*h arrays from gpc_shape_to_indexed).
 */
void gpc_blit_indexed(gpc_u8 *dst, int dst_pitch, int dst_w, int dst_h,
                      int x, int y, int w, int h,
                      const gpc_u8 *mask, const gpc_u8 *img);

/*
 * Consistency check for a mask/image pair of equal size (both w*h arrays
 * from gpc_shape_to_indexed): counts pixels where the mask keeps the
 * background (non-zero) yet the image also draws something.  For sprite
 * pairs such as the signs this must be 0; the four defective sign sprites
 * return 31..76.  Smoke (SMK0-2/smk0-2), BEND/bend and INL1/inl1 also report
 * non-zero values and are probably legitimate overlays (different
 * convention), so treat the number as a hint, not as an error.
 */
int gpc_mask_image_conflicts(const gpc_u8 *mask, const gpc_u8 *img, int w, int h);

/* Palettes as RGB triples. EGA = standard 16-colour palette.
 * CGA = mode 4 palette 1, high intensity (black, cyan, magenta, white). */
extern const gpc_u8 gpc_ega_palette[16][3];
extern const gpc_u8 gpc_cga_palette[4][3];

/* ------------------------------------------------------------------ */
/* Championship standings (N.STM, raw, not packed)                     */
/* ------------------------------------------------------------------ */
/*
 * 314 bytes, little endian.  [INFERRED from two samples, consistent]
 *    0   10   tag "314abc159\0"   [UNKNOWN] same in both files
 *   10  280   10 records of 28 bytes; record 0 is the player, 1..9 the
 *             AI drivers, in championship order:
 *               +0  char car_number[4]  ASCII, NUL padded ("88","27","4")
 *               +4  u32  points
 *               +8  char name[20]       NUL padded (player: space padded)
 *  290   24   tail: 8 x u16 + 2 x u16 + ...  [UNKNOWN] looks like
 *             per-driver values (0x180,0x20C,0x19C,0x180,0x164 x4)
 *             followed by two small u16 (8, 1)
 */
#define GPC_STM_SIZE 314
#define GPC_STM_RECORDS 10

typedef struct GpcStandingRec {
    char    car[5];
    gpc_u32 points;
    char    name[21];
} GpcStandingRec;

typedef struct GpcStandings {
    char           tag[11];
    GpcStandingRec rec[GPC_STM_RECORDS];   /* rec[0] = player */
    gpc_u8         tail[24];
} GpcStandings;

int gpc_standings_parse(GpcStandings *s, const gpc_u8 *data, gpc_u32 size);

#ifdef __cplusplus
}
#endif
#endif /* GPC_ASSETS_H */