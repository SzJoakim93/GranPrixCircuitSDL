# GPC reverse-engineering notes – Step 2 (3D rendering)

Status: architecture located, **not yet decoded**. Everything below was read from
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

## Still unknown / needed to implement Step 2

1. **Track geometry files.** The loader builds file names at run time
   (buffers at DS:9112..9134), so no track file name appears in the strings.
   I need the game directory listing and the non-image files (anything that is
   not .PES/.PCS/.STM), plus the track name table near DS:005A.
2. How the per-strip road edge positions (the x values passed in AX to 4a4f) are
   derived from the track curvature/height data. These come from register
   arguments the decompiler hides; the next step is to read the disassembly of
   5c61 and the routines feeding it (4b76, 4380, 470f, 4631, 4303, 43f5, 422f).
3. The track data structure itself (segment list: curve, slope, type byte at
   DS:74D2, flags at DS:747E) and how it is copied into those per-strip arrays
   as the car advances (DS:066C/066E, DS:5EBE look like position counters).
4. The CGA path: the same renderer has a non-EGA branch (DS check on the video
   segment); not analysed.
