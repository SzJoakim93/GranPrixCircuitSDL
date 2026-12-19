/*
 * gpc_exe.h - read the runtime image of GPEGA.EXE and extract the track data
 *
 * The 8 circuits are NOT stored in separate files.  Their layout is static
 * data inside the executable (the per-race .PES/.PCS archives only hold the
 * scenery strips and the minimap picture).  GPEGA.EXE is packed with
 * Microsoft EXEPACK, so the file on disk is not the memory image; this module
 * unpacks it first.  C89, no SDL dependency, little-endian reads by hand.
 *
 * What is verified (against the executable and by reconstructing the circuits):
 *
 *  EXEPACK header (16 bytes at the packer stub, paragraph = MZ CS):
 *      u16 real_ip, real_cs, mem_start, exepack_size, real_sp, real_ss,
 *          dest_len (paragraphs of the unpacked image), skip_len
 *  Records are read BACKWARDS from the end of the packed data, each is
 *      [value or data...][len_lo][len_hi][opcode]
 *      opcode 0xB0/0xB1 : fill  `len` bytes with `value`
 *      opcode 0xB2/0xB3 : copy  `len` literal bytes
 *      bit 0 of the opcode marks the last record.
 *  (Ghidra's view of the file is the packed image: the code region is a single
 *  literal run shifted by +0x0C, so code addresses stay consistent, but the data
 *  segment is NOT where the file puts it.)
 *
 *  Data segment: DS = paragraph loaded by "MOV AX,imm16 / MOV DS,AX" (0x108F in
 *  GPEGA.EXE), i.e. image offset DS*16.  All offsets below are DS offsets.
 *
 *    DS:005A  u16[8]   pointers to the circuit names, in race order:
 *                      Brazilian, Monaco, Canadian, Detroit, British, German,
 *                      Italian, Japanese
 *    DS:12FE  u16[8]   pointers to the minimap polylines (x,y byte pairs, in
 *                      the 88x37 minimap picture "map_"); polyline t ends where
 *                      polyline t+1 starts, the last one ends at DS:1F2C
 *    DS:1F2C  u16[16]  per race: [2r] = start of block A, [2r+1] = start of B
 *    DS:1F4C  u16[8]   per race: start of block C
 *    DS:1F5C  piece table, 65 entries x 4 bytes (see GpcPiece)
 *
 *  Block A (length = B - A) is the road: one byte per position, each byte an
 *  index into the piece table.  The game starts reading at A + 0x14.
 *  Block B is a copy of A's first bytes followed by 0xFF: look-ahead padding so
 *  that reading past the end needs no wrap test.  Block C is a further per-track
 *  array (nibble pairs, probably the AI/speed data) that is NOT decoded yet.
 *
 *  Piece entry (4 bytes at DS:1F5C + 4*i):
 *      +0 tag (0xFF for road pieces, 0 for the unused tail)
 *      +1 curve   signed; +1..+20 right, -1..-20 left, one step = 2*pi/1024 rad
 *                 of heading change per position (a lap sums to +-1024, a
 *                 figure-eight (Japanese) to 0)                 [VERIFIED]
 *      +2 type    0x20 bit = rumble strips / kerb; 5 = start grid(?);
 *                 0x4D..0x4F = end/finish markers (the car stops/crashes when it
 *                 reads >= 0x4D)
 *      +3 flags   0x08/0x09/0x0A/0x0C/0x0D/0x0E (pieces 43..48) and 4, 0x60:
 *                 hill / tunnel style profiles, meaning NOT decoded yet
 *
 *  Positive curve = turn right: Brazilian and Detroit sum to -1024 (anticlockwise
 *  circuits), Canadian, British, Italian to +1024, Japanese to 0.
 *  Monaco (+1023) and German (+1018) lose a little turning: some contribution
 *  is still undecoded.
 */
#ifndef GPC_EXE_H
#define GPC_EXE_H

#include "gpc_assets.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GPC_RACES        8
#define GPC_PIECES      65
#define GPC_TRACK_START  0x14        /* first position the game reads        */
#define GPC_TIMING_LINE  33
#define GPC_CURVE_UNIT_RAD (6.283185307179586 / 1024.0)
#define GPC_RPM_NEEDLE_POINTS 222
#define GPC_WHEEL_DOT_POINTS 60

typedef struct GpcPiece {
    gpc_u8 tag;
    int    curve;                    /* signed                               */
    gpc_u8 type;
    gpc_u8 flags;
} GpcPiece;

typedef struct GpcRaceTrack {
    char    name[16];
    int     length;                  /* bytes in block A (incl. first 0x14)  */
    gpc_u8 *index;                   /* length bytes, piece index per position */
    int     minimap_points;
    gpc_u8 *minimap;                 /* minimap_points * 2 bytes (x, y)      */
} GpcRaceTrack;

typedef struct GpcExeData {
    GpcPiece     piece[GPC_PIECES];
    GpcRaceTrack race[GPC_RACES];
    int          ds_paragraph;       /* data segment found in the image      */
    gpc_u16      rpm_needle[GPC_RPM_NEEDLE_POINTS]; /* DS:58A6, packed x/y */
    gpc_u8       wheel_dot_x[GPC_WHEEL_DOT_POINTS]; /* DS:5DAE */
    gpc_u8       wheel_dot_y[GPC_WHEEL_DOT_POINTS]; /* DS:5DEA */
    int          wheel_center_x, wheel_center_y;   /* DS:57A0/57A2 + 13 */
} GpcExeData;

/* EXEPACK: expand a packed MZ file into its runtime memory image (image[0] is
 * the first byte after the MZ header).  Returns GPC_OK or an error code. */
int gpc_exepack_unpack(const gpc_u8 *file, gpc_u32 size, GpcBuffer *image);

/* Unpack GPEGA.EXE (path) and decode the pieces and the 8 circuits. */
int gpc_exe_load(const char *exe_path, GpcExeData *out);
void gpc_exe_free(GpcExeData *d);

/* Net turning of one lap in curve units (+-1024 = one full circle). */
int gpc_track_net_turn(const GpcExeData *d, int race);

#ifdef __cplusplus
}
#endif
#endif
