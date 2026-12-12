/*
 * gpc_tracks.c - extract the circuits from GPEGA.EXE.
 *
 *   gpc_tracks GPEGA.EXE                 print a summary
 *   gpc_tracks GPEGA.EXE --json out.json write pieces + tracks as JSON
 *   gpc_tracks GPEGA.EXE --image out.bin write the unpacked memory image
 *
 * JSON layout:
 *   { "curve_unit_rad": 0.00613592,
 *     "start": 20,
 *     "pieces": [ {"curve":0,"type":0,"flags":0}, ... 65 entries ],
 *     "tracks": [ {"name":"Brazilian","net_turn":-1024,
 *                  "index":[...piece index per position...],
 *                  "minimap":[x0,y0,x1,y1,...]}, ... 8 entries ] }
 * A position's piece is pieces[index[i]]; heading += curve * curve_unit_rad;
 * positive curve turns right.
 */
#include "gpc_exe.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int write_json(const GpcExeData *d, const char *path)
{
    FILE *f = fopen(path, "w");
    int i, r;
    if (!f) return 1;
    fprintf(f, "{\n  \"curve_unit_rad\": %.10f,\n  \"start\": %d,\n  \"pieces\": [\n",
            GPC_CURVE_UNIT_RAD, GPC_TRACK_START);
    for (i = 0; i < GPC_PIECES; i++)
        fprintf(f, "    {\"curve\":%d,\"type\":%u,\"flags\":%u}%s\n", d->piece[i].curve,
                (unsigned)d->piece[i].type, (unsigned)d->piece[i].flags,
                i + 1 < GPC_PIECES ? "," : "");
    fprintf(f, "  ],\n  \"tracks\": [\n");
    for (r = 0; r < GPC_RACES; r++) {
        const GpcRaceTrack *t = &d->race[r];
        fprintf(f, "    {\"name\":\"%s\",\"net_turn\":%d,\n      \"index\":[", t->name,
                gpc_track_net_turn(d, r));
        for (i = 0; i < t->length; i++) fprintf(f, "%s%u", i ? "," : "", (unsigned)t->index[i]);
        fprintf(f, "],\n      \"minimap\":[");
        for (i = 0; i < t->minimap_points * 2; i++)
            fprintf(f, "%s%u", i ? "," : "", (unsigned)t->minimap[i]);
        fprintf(f, "]}%s\n", r + 1 < GPC_RACES ? "," : "");
    }
    fprintf(f, "  ]\n}\n");
    fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    GpcExeData d;
    int r, rc;

    if (argc < 2) {
        fprintf(stderr, "usage: %s GPEGA.EXE [--json out.json] [--image out.bin]\n", argv[0]);
        return 2;
    }

    if (argc >= 4 && strcmp(argv[2], "--image") == 0) {
        GpcBuffer file, im;
        FILE *o;
        if (gpc_read_file(argv[1], &file) != GPC_OK) { fprintf(stderr, "cannot read %s\n", argv[1]); return 1; }
        rc = gpc_exepack_unpack(file.data, file.size, &im);
        gpc_buffer_free(&file);
        if (rc != GPC_OK) { fprintf(stderr, "EXEPACK unpack failed (%d)\n", rc); return 1; }
        o = fopen(argv[3], "wb");
        if (!o || fwrite(im.data, 1, im.size, o) != im.size) { fprintf(stderr, "cannot write %s\n", argv[3]); return 1; }
        fclose(o);
        printf("wrote %lu bytes\n", (unsigned long)im.size);
        gpc_buffer_free(&im);
        return 0;
    }

    rc = gpc_exe_load(argv[1], &d);
    if (rc != GPC_OK) { fprintf(stderr, "%s: cannot load tracks (%d)\n", argv[1], rc); return 1; }

    printf("data segment paragraph 0x%04X\n", d.ds_paragraph);
    printf("%-10s %6s %8s %8s\n", "circuit", "length", "net turn", "minimap");
    for (r = 0; r < GPC_RACES; r++)
        printf("%-10s %6d %8d %5d pts\n", d.race[r].name, d.race[r].length,
               gpc_track_net_turn(&d, r), d.race[r].minimap_points);

    if (argc >= 4 && strcmp(argv[2], "--json") == 0) {
        if (write_json(&d, argv[3]) != 0) { fprintf(stderr, "cannot write %s\n", argv[3]); gpc_exe_free(&d); return 1; }
        printf("wrote %s\n", argv[3]);
    }
    gpc_exe_free(&d);
    return 0;
}
