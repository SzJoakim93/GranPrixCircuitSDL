/*
 * gpc_objects.h - objects standing on / beside the track
 *
 *   * distance boards (150 / 100 / 50) before the corners   (sprites)
 *   * the FINISH gantry at the timing line                  (vector object)
 *   * the chequered band right after the line               (painted on the road)
 *
 * Where the original gets them from (all read from GPEGA.EXE):
 *
 *  PIECE FLAGS      Every road piece of the circuits has a flags byte (piece table,
 *                   gpc_exe.h).  Used by the strip loop 5AFA / 4178:
 *                     flags & 8     a distance board stands at this piece   [VERIFIED]
 *                     flags & 3     board kind: 2 = "150", 1 = "100", 0 = "50".  The
 *                                   boards come as a countdown 150,100,50 with 11
 *                                   pieces between them (flags 0E,0D,0C or 0A,09,08).
 *                                   Kind 3 never occurs.        [kind->number INFERRED
 *                                   from the countdown order and the sprite names]
 *                     flags & 4     the corner ahead turns RIGHT; clear = LEFT
 *                                   (57 of 61 boards in the 8 circuits)    [VERIFIED]
 *                     flags == 4    the FINISH gantry (piece 49, always at position 33 =
 *                                   0x21, the timing line of the lap logic)  [VERIFIED]
 *                   Piece type 5 (piece 50, six pieces right after the line) paints a
 *                   chequered band across the road (5C61).                   [VERIFIED]
 *                   Piece flags 0x60 (piece 59, groups of 4, twice per lap) is probably
 *                   the pit lane; it is NOT drawn here.
 *
 *  BOARD SPRITES    470F picks (mask, image) from a table indexed by (flags & 3) * 64 +
 *                   size * 8: 8 pre-scaled sizes a..h per kind, drawn mask-AND then
 *                   image-OR (the shapes 050a..050h, 100a..100h, 150a..150h and the
 *                   shared masks mskA..mskH of XTRACKA.PES).             [VERIFIED]
 *                   The original picks the size from the strip (distance); this port
 *                   picks the size whose height best matches the projected height.
 *
 *  FINISH LETTERS   46C1 draws a list of 20 line segments at DS:754A: the letters
 *                   F, I, N, I, S, H.  4631 fills the white beam and the two posts.
 *
 *  NOT RECOVERABLE  The per-strip screen x of the boards (tables [BP+71E0] and
 *                   [BP+7330]) are runtime tables in the stack segment, never stored
 *                   in the executable.  Their side is therefore a ASSUMPTION:
 *                   boards stand on the OUTSIDE of the corner (right turn -> left
 *                   side).  Flip it with GpcObjects.sign_outside.  Their distance from
 *                   the road and their world height are chosen here.
 *
 * C89, no SDL dependency (uses gpc_render / gpc_assets).
 */
#ifndef GPC_OBJECTS_H
#define GPC_OBJECTS_H

#include "gpc_render.h"
#include "gpc_exe.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GPC_SIGN_KINDS 3          /* 50, 100, 150                     */
#define GPC_SIGN_SIZES 8          /* sprites a..h, small -> large     */

typedef struct GpcSprite {
    int w, h;
    int anchor_x;                 /* column of the post in the image  */
    gpc_u8 *img;                  /* w*h colour indices               */
    gpc_u8 *mask;                 /* w*h, may be NULL (draw opaque)   */
} GpcSprite;

typedef struct GpcObjects {
    GpcSprite sign[GPC_SIGN_KINDS][GPC_SIGN_SIZES];   /* [0]=50 [1]=100 [2]=150 */
    int    sign_outside;          /* 1 = outside of the corner (default)            */
    double sign_height;           /* world height of a board, default 130           */
    double sign_offset;           /* post distance from the centre line in road
                                     half-widths, default 1.45                      */
    int    loaded;
} GpcObjects;

/* Decode the board sprites from the (packed, EGA) archive XTRACKA.PES. */
int  gpc_objects_load(GpcObjects *o, const char *xtrack_pes_path);
void gpc_objects_free(GpcObjects *o);

/* Everything the hook needs. */
typedef struct GpcObjectContext {
    const GpcObjects   *obj;
    const GpcTrack     *track;    /* ring track: segment i <-> piece (i-1) % length */
    const GpcRaceTrack *race;
    const GpcPiece     *pieces;   /* the 65-entry piece table                       */
    int reverse;                 /* reverse piece order and board side             */
} GpcObjectContext;

/* Pass this to gpc_draw_road_range_hook() with a GpcObjectContext as `user`. */
void gpc_objects_segment_hook(void *user, GpcCanvas *c, const GpcCamera *cam, int seg);

#ifdef __cplusplus
}
#endif
#endif