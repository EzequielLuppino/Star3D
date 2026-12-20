#ifndef GX_LOD_H
#define GX_LOD_H

// Distance level of detail: fewer triangles over the same vertices (gx_lod.c)

#include <stdint.h>

typedef struct {
    uint32_t tris_in, tris_out, groups, locked, collapses, rejected;
} GxLodStats;

// pos: nv vertex positions (x, y, z). vkey: per vertex, a hash of its other
// attributes (records with the same position and key are merged; NULL = all
// records distinct, so every shared position is a seam). idx: ni triangle-list indices into
// them. Writes at most ni indices to out (never more than the input) and
// returns how many, or 0 when the segment is not worth reducing (or bad
// input, or out of memory). ratio: target fraction of the triangles kept
// (0.5 = half). err_rel: largest allowed error as a fraction of the half
// diagonal of the bounds (quadric distance). Thread-safe (no globals).
uint32_t gx_lod_simplify(const float* pos, const uint64_t* vkey, uint32_t nv, const uint16_t* idx, uint32_t ni,
                         uint16_t* out, float ratio, float err_rel, GxLodStats* st);

#endif
