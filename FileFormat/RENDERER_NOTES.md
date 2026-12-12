# GPC reverse-engineering notes – Step 2 (3D rendering)

Status: architecture and straight-road projection tables located; curves and
scenery are not yet fully decoded. Everything below was read from
the Ghidra decompilation of the DOS executable. Addresses are `1000:xxxx`
(Ghidra names in brackets). `DS:` addresses are the raw offsets the code uses
(Ghidra's data view does not map them cleanly, so they could not be looked up
directly).

## Program structure (verified)

    gpc_championship_loop  1c2c   8 races (DS:0288 = race index), 10 cars,
                                  28-byte records at DS:0160 (same layout as .STM)
      standings screen     2274
      race select          1d98
      gpc_race_load_assets_and_run 20b2   loads the per-race files, then calls
        gpc_race_main_loop 0004   <-- the frame loop
      post-race results    29e4   awards 9/6/4/3/2/1 points

Per frame, in order (`gpc_race_main_loop`):

    654c  gpc_car_collision_update   car-vs-car (parallel arrays, 10 cars)
    618c, 61d2                       not yet read
    4ce8                             not yet read (0x1A7 bytes)
    5f88                             dashboard/cockpit: mask blit (8d1e) +
                                     image blit (bba2), two pairs
    571c, 5662, 584f, 579a           HUD pieces (5662 uses blitter a6d0)
    8afc                             frame timing, result kept in DS:5EDC
    state = DS:5EF0 & 0xF            0 racing, 1/2/3/4/7 other modes (crash,
                                     finish, ...) – only partly understood

## Renderer (verified structure)

    gpc_draw_world_strips 5afa  painter's algorithm over 20 depth strips,
                                 index 0x26 (far) down to 2 (near), step 2.
        gpc_draw_road_spans 5c61   road as a chain of horizontal spans
        per strip: type/flag bytes (DS:747E, DS:74D2), scenery sprite list
                   (DS:0B8E), clip bottom (DS:0A1A) and the sprite draw
                   (8cea + bb6e) that picks one of the PRE-SCALED sprite
                   sizes (050a..050h etc.)
    gpc_span_fill_ega 4a4f      fills pixels from previous x (DS:07F0) to x in AX
                                 on EGA planes, colours from DS:6C10..6C18,
                                 8-pixel phase in DS:6C42, end-of-row handler
                                 called indirectly through DS:07EE

Meaning: a scanline/strip pseudo-3D engine with sprite scenery at fixed scales,
not polygons. Cars (`88-3`..`88-7` etc.) are likewise 5 pre-scaled sprites per
car, chosen by distance.

Sprite blitters (all 2D, same 16-byte shape header):
    8d1e AND/mask   bba2 OR/image   a6d0 replace

## Straight-road projection

The road setup routine at unpacked image offset `0xFFC8` uses the road position
at `DS:5EBE` and builds projected road positions. `DS:742C` is a table of
16-bit screen rows: entries 1 through 40 correspond to the car's current piece
and the next 39 pieces. The first rows are 111, 104, 99, 95, 92; the last is
72. The half-width table at `DS:04C0`, indexed by screen row, gives
`6 * (row - 70)` pixels for these rows (246 at row 111, 12 at row 72).
The horizontal center of a straight road is x=160.

The SDL renderer uses these depth and width values instead of the
JavaScript-derived field of view and camera pitch. Gameplay uses the original
road-relative construction at `0xFFF3`: `X[0]` is lateral `DS:5ED2`, the angle
starts at heading `DS:5FDA`, each piece adds `curve * 64` (clamped to
`+-0x5800`), and `X[n] = X[n-1] + sin(angle) * DS:0500[n]`. The angle's high
byte indexes the degree sine table at `DS:5D52`. The screen centre is
`160 + X * DS:0560[row] / 65536`; `DS:0560[row] * (depth + 1347)` is
approximately 19,404,000 for the drawn slots, so steering pans the vanishing
point without bending a straight road. The port interpolates fractional
positions and uses continuous sine; hills, roadside scenery placement, and the DOS
scanline/sprite drawing are still not exact ports.

For fractional movement, the first visible piece contributes
`curve * 64 * (1 - fraction)` to the angle. Adding its full turn even while its
remaining depth approaches zero caused a horizontal jump each time the car
crossed a piece boundary. The fractional contribution tends to zero there,
so a fixed point ahead projects continuously across both left and right bends.
Physics adds each departed piece's whole curve to `[5FDA]` per step, while a
tick covers a fractional distance. The view therefore interpolates
`heading - gpc_road_turn(pos)` between ticks and adds the fractional turn back,
so curve steps are not spread over the tick as a 10 Hz wobble.
Integer-position projection remains unchanged.

## Cockpit and rear view

The cockpit uses the original CAR dashboard and XTRACKA wheel/hand sprites.
`585B` selects wheel states from the steering high byte and advances one frame
toward the target. `58BF` positions the rim marker using `DS:5DAE/5DEA` about
`(DS:57A0, DS:57A2 + 13)`. `5957` indexes packed RPM needle endpoints at
`DS:58A6` with `rpm >> 6`. `5A3A` draws lost health at `(136,114)`.

Circuit scenery strips are composed into a horizontally wrapping panorama,
bottom-aligned at the horizon and panned by absolute heading. The rear view
reverses piece order and curve signs, reverses lateral/heading, and reflects the
rendered image into the dashboard mirror openings. Track-object indices and
board sides are reversed as well. Panorama mapping and mirror viewport scaling
are new SDL implementations, not verified ports of the original scanline code.

## Still unknown / needed to implement Step 2

1. How the per-strip road edge positions (the x values passed in AX to 4a4f) are
   derived from the track curvature/height data. These come from register
   arguments the decompiler hides; the next step is to read the disassembly of
   5c61 and the routines feeding it (4b76, 4380, 470f, 4631, 4303, 43f5, 422f).
2. Hills, tunnel profiles, and how the decoded track pieces feed the per-strip
   arrays (including DS:74D2 and DS:747E).
3. The CGA path: the same renderer has a non-EGA branch (DS check on the video
   segment); not analysed.
