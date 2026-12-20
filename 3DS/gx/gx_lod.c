// Distance level of detail for cached display lists: an index buffer with
// fewer triangles over a segment's own vertices (perf loop round 3,
// MULTICORE_PLAN.md: half detail beyond view distance 800 measured -6.3 ms of
// frame at the 3D hub).
//
// Plain C, no 3DS dependencies (host-testable: tools/native/lod_test.c).
//
// Quadric error half-edge collapses, the same idea as tools/native/meshsimp.c
// (the build-time reducer), on the decoded vertices of one cached segment:
// a vertex moves onto a neighbour, so every output index is an input vertex
// and no vertex data is added. The cache records every GX strip with its own
// vertex records, so identical records (same position and attribute key) are
// merged first. Vertices are then grouped by exact position; a position with
// records that differ (texture/colour seam) is locked, as is every vertex on
// a non-manifold edge or a border corner. A vertex on an open border (exactly
// two border edges) may only slide along the border onto a border neighbour,
// and only where the border is straight, so the border's shape never changes
// (no cracks against the next segment or map block). A
// collapse must keep the manifold (link condition) and must not flip a
// triangle. It stops at the target triangle count or when the next collapse
// would cost more than the error limit.

#include "gx_lod.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    float q[10];  // Symmetric 4x4: aa ab ac ad bb bc bd cc cd dd
} Quadric;

typedef struct {
    float cost;
    uint32_t u, v, ver;
} Cand;

typedef struct {
    uint32_t nv, ng, nt;
    const float* pos;  // Per vertex record
    uint32_t* grp;     // Vertex -> position group
    uint32_t* grep;    // Group -> one vertex (its position)
    uint8_t* locked;   // Per group: 0 free, 1 locked, 2 on a border (slides along it only)
    uint32_t* bn;      // Per group: two border neighbours (bn[2g], bn[2g+1])
    uint8_t* bcount;   // Per group: border edges (saturates at 3)
    uint8_t* dead;     // Per group (collapsed away)
    uint32_t* ver;     // Per group
    uint32_t* corner;  // Per triangle corner: vertex record
    uint32_t* cg;      // Per triangle corner: group
    uint8_t* talive;
    int32_t* head;     // Per group: first incident corner
    int32_t* next;     // Per corner: next incident corner of the same group
    Quadric* Q;
    uint32_t* stamp;   // Per group, for neighbour sets
    uint32_t stamp_gen;
    Cand* heap;
    uint32_t heap_n, heap_cap;
} Mesh;

static const float* gpos(const Mesh* M, uint32_t g) { return &M->pos[M->grep[g] * 3]; }

static void quad_plane(Quadric* Q, float a, float b, float c, float d, float w) {
    float* q = Q->q;
    q[0] += w * a * a; q[1] += w * a * b; q[2] += w * a * c; q[3] += w * a * d;
    q[4] += w * b * b; q[5] += w * b * c; q[6] += w * b * d;
    q[7] += w * c * c; q[8] += w * c * d;
    q[9] += w * d * d;
}

static float quad_eval2(const Quadric* A, const Quadric* B, const float* p) {
    float q[10];
    for (int i = 0; i < 10; i++) q[i] = A->q[i] + B->q[i];
    float x = p[0], y = p[1], z = p[2];
    float e = q[0] * x * x + 2 * q[1] * x * y + 2 * q[2] * x * z + 2 * q[3] * x + q[4] * y * y + 2 * q[5] * y * z +
              2 * q[6] * y + q[7] * z * z + 2 * q[8] * z + q[9];
    return e < 0.0f ? 0.0f : e;
}

static void cross3(const float* a, const float* b, const float* c, float* n) {
    float u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
    float v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
    n[0] = u[1] * v[2] - u[2] * v[1];
    n[1] = u[2] * v[0] - u[0] * v[2];
    n[2] = u[0] * v[1] - u[1] * v[0];
}

static void heap_push(Mesh* M, Cand c) {
    if (M->heap_n == M->heap_cap) {
        uint32_t cap = M->heap_cap ? M->heap_cap * 2 : 256;
        Cand* h = realloc(M->heap, cap * sizeof(Cand));
        if (!h) return;  // Drop the candidate: costs a missed collapse only
        M->heap = h;
        M->heap_cap = cap;
    }
    uint32_t i = M->heap_n++;
    while (i) {
        uint32_t p = (i - 1) / 2;
        if (M->heap[p].cost <= c.cost) break;
        M->heap[i] = M->heap[p];
        i = p;
    }
    M->heap[i] = c;
}

static Cand heap_pop(Mesh* M) {
    Cand top = M->heap[0], last = M->heap[--M->heap_n];
    uint32_t i = 0, n = M->heap_n;
    for (;;) {
        uint32_t l = 2 * i + 1, r = l + 1, m = i;
        float mc = last.cost;
        if (l < n && M->heap[l].cost < mc) { m = l; mc = M->heap[l].cost; }
        if (r < n && M->heap[r].cost < mc) m = r;
        if (m == i) break;
        M->heap[i] = M->heap[m];
        i = m;
    }
    if (n) M->heap[i] = last;
    return top;
}

// Corner of triangle t that belongs to group g, or -1
static int tri_corner(const Mesh* M, uint32_t t, uint32_t g) {
    for (int c = 0; c < 3; c++)
        if (M->cg[t * 3 + c] == g) return c;
    return -1;
}

// Is border vertex u on the straight line from v to w (sine below 1%)?
static int straight(const Mesh* M, uint32_t u, uint32_t v, uint32_t w) {
    const float *pu = gpos(M, u), *pv = gpos(M, v), *pw = gpos(M, w);
    float a[3] = { pw[0] - pv[0], pw[1] - pv[1], pw[2] - pv[2] };
    float b[3] = { pu[0] - pv[0], pu[1] - pv[1], pu[2] - pv[2] };
    float c[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
    float aa = a[0] * a[0] + a[1] * a[1] + a[2] * a[2], bb = b[0] * b[0] + b[1] * b[1] + b[2] * b[2];
    float cc = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
    float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    return aa > 0.0f && d > 0.0f && bb < aa && cc <= 1e-4f * aa * bb;  // Between v and w
}

// Best collapse of group u onto a neighbour
static void push_best(Mesh* M, uint32_t u) {
    if (M->locked[u] == 1 || M->dead[u]) return;
    if (M->locked[u] == 2) {
        // Along the border only, where it is straight
        for (int k = 0; k < 2; k++) {
            uint32_t v = M->bn[2 * u + k], w = M->bn[2 * u + 1 - k];
            if (!M->dead[v] && straight(M, u, v, w))
                heap_push(M, (Cand){ quad_eval2(&M->Q[u], &M->Q[v], gpos(M, v)), u, v, M->ver[u] });
        }
        return;
    }
    float best = INFINITY;
    uint32_t bv = 0;
    for (int32_t k = M->head[u]; k >= 0; k = M->next[k]) {
        uint32_t t = (uint32_t)k / 3;
        if (!M->talive[t]) continue;
        for (int c = 0; c < 3; c++) {
            uint32_t v = M->cg[t * 3 + c];
            if (v == u) continue;
            float cost = quad_eval2(&M->Q[u], &M->Q[v], gpos(M, v));
            if (cost < best) { best = cost; bv = v; }
        }
    }
    if (best < INFINITY) heap_push(M, (Cand){ best, u, bv, M->ver[u] });
}

// Can u collapse onto v? On success *vrec is the vertex record of v that u's
// corners take (the one the triangles on edge u-v use; all must agree)
static int collapse_ok(Mesh* M, uint32_t u, uint32_t v, uint32_t* vrec) {
    if (M->locked[u] == 1) return 0;
    if (M->locked[u] == 2) {
        uint32_t b0 = M->bn[2 * u], b1 = M->bn[2 * u + 1];
        if (v != b0 && v != b1) return 0;
        if (!straight(M, u, v, v == b0 ? b1 : b0)) return 0;
    }
    // Neighbours of u
    if (++M->stamp_gen == 0) {
        memset(M->stamp, 0, M->ng * sizeof(uint32_t));
        M->stamp_gen = 1;
    }
    uint32_t sg = M->stamp_gen;
    int shared = 0;
    int have_rec = 0;
    for (int32_t k = M->head[u]; k >= 0; k = M->next[k]) {
        uint32_t t = (uint32_t)k / 3;
        if (!M->talive[t]) continue;
        int cv = tri_corner(M, t, v);
        if (cv >= 0) {
            shared++;
            uint32_t r = M->corner[t * 3 + cv];
            if (have_rec && r != *vrec) return 0;  // Edge u-v lies on a seam of v
            *vrec = r;
            have_rec = 1;
        }
        for (int c = 0; c < 3; c++) M->stamp[M->cg[t * 3 + c]] = sg;
    }
    if (shared < 1 || shared > 2) return 0;
    // Link condition: u and v may share only the opposite corners of the
    // triangles on their edge
    int common = 0;
    for (int32_t k = M->head[v]; k >= 0; k = M->next[k]) {
        uint32_t t = (uint32_t)k / 3;
        if (!M->talive[t]) continue;
        for (int c = 0; c < 3; c++) {
            uint32_t w = M->cg[t * 3 + c];
            if (w != u && w != v && M->stamp[w] == sg) {
                M->stamp[w] = sg - 1;  // Count once
                common++;
            }
        }
    }
    if (common != shared) return 0;
    // No triangle of u that survives may flip or collapse to nothing
    const float* pv = gpos(M, v);
    for (int32_t k = M->head[u]; k >= 0; k = M->next[k]) {
        uint32_t t = (uint32_t)k / 3;
        if (!M->talive[t] || tri_corner(M, t, v) >= 0) continue;
        const float* p[3];
        const float* q[3];
        for (int c = 0; c < 3; c++) {
            uint32_t g = M->cg[t * 3 + c];
            p[c] = gpos(M, g);
            q[c] = g == u ? pv : p[c];
        }
        float n0[3], n1[3];
        cross3(p[0], p[1], p[2], n0);
        cross3(q[0], q[1], q[2], n1);
        float d = n0[0] * n1[0] + n0[1] * n1[1] + n0[2] * n1[2];
        float l0 = n0[0] * n0[0] + n0[1] * n0[1] + n0[2] * n0[2];
        float l1 = n1[0] * n1[0] + n1[1] * n1[1] + n1[2] * n1[2];
        if (d <= 0.0f || l1 < l0 * 1e-4f) return 0;
        if (d * d < 0.25f * l0 * l1) return 0;  // Turns by more than 60 degrees
    }
    return 1;
}

static void collapse(Mesh* M, uint32_t u, uint32_t v, uint32_t vrec, uint32_t* alive) {
    // Triangles on edge u-v die; the rest of u's move to v
    int32_t k = M->head[u];
    while (k >= 0) {
        int32_t nk = M->next[k];
        uint32_t t = (uint32_t)k / 3;
        if (M->talive[t]) {
            if (tri_corner(M, t, v) >= 0) {
                M->talive[t] = 0;
                (*alive)--;
            } else {
                M->cg[k] = v;
                M->corner[k] = vrec;
                M->next[k] = M->head[v];
                M->head[v] = k;
            }
        }
        k = nk;
    }
    if (M->locked[u] == 2) {
        // The border now runs v - w
        uint32_t w = M->bn[2 * u] == v ? M->bn[2 * u + 1] : M->bn[2 * u];
        for (int k = 0; k < 2; k++) {
            if (M->bn[2 * v + k] == u) M->bn[2 * v + k] = w;
            if (M->bn[2 * w + k] == u) M->bn[2 * w + k] = v;
        }
    }
    M->head[u] = -1;
    M->dead[u] = 1;
    for (int i = 0; i < 10; i++) M->Q[v].q[i] += M->Q[u].q[i];
    // v and its neighbours have new costs
    for (k = M->head[v]; k >= 0; k = M->next[k]) {
        uint32_t t = (uint32_t)k / 3;
        if (!M->talive[t]) continue;
        for (int c = 0; c < 3; c++) {
            uint32_t w = M->cg[t * 3 + c];
            M->ver[w]++;
        }
    }
    for (k = M->head[v]; k >= 0; k = M->next[k]) {
        uint32_t t = (uint32_t)k / 3;
        if (!M->talive[t]) continue;
        for (int c = 0; c < 3; c++) {
            uint32_t w = M->cg[t * 3 + c];
            if (M->stamp[w] != M->stamp_gen + 1) {  // Once per neighbour
                M->stamp[w] = M->stamp_gen + 1;
                push_best(M, w);
            }
        }
    }
    M->stamp_gen++;
}

// Edge table for boundary / non-manifold detection (open addressing)
typedef struct {
    uint64_t* key;
    uint32_t* cnt;
    uint32_t cap;
} EdgeMap;

static uint64_t mix64(uint64_t x) {
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    return x;
}

static void edge_add(EdgeMap* E, uint32_t a, uint32_t b) {
    if (a > b) { uint32_t t = a; a = b; b = t; }
    uint64_t key = ((uint64_t)a << 32) | b;
    uint32_t i = (uint32_t)mix64(key) & (E->cap - 1);
    while (E->cnt[i] && E->key[i] != key) i = (i + 1) & (E->cap - 1);
    E->key[i] = key;
    E->cnt[i]++;
}

uint32_t gx_lod_simplify(const float* pos, const uint64_t* vkey, uint32_t nv, const uint16_t* idx, uint32_t ni,
                         uint16_t* out, float ratio, float err_rel, GxLodStats* st) {
    if (st) memset(st, 0, sizeof(*st));
    uint32_t nt = ni / 3;
    if (!pos || !idx || !out || nv < 3 || nt < 2) return 0;

    Mesh M;
    memset(&M, 0, sizeof(M));
    M.nv = nv;
    M.nt = nt;
    M.pos = pos;
    uint32_t ret = 0;
    EdgeMap E = { 0 };
    uint32_t* hkey = NULL;  // Position hash table (vertex ids + 1)
    uint32_t* rkey = NULL;  // Record hash table (position + attribute key; vertex ids + 1)
    uint32_t* canon = NULL; // Vertex -> first identical record

    M.grp = malloc(nv * sizeof(uint32_t));
    M.grep = malloc(nv * sizeof(uint32_t));
    M.locked = calloc(nv, 1);
    M.bn = malloc(nv * 2 * sizeof(uint32_t));
    M.bcount = calloc(nv, 1);
    M.dead = calloc(nv, 1);
    M.ver = calloc(nv, sizeof(uint32_t));
    M.stamp = calloc(nv, sizeof(uint32_t));
    M.head = malloc(nv * sizeof(int32_t));
    M.Q = calloc(nv, sizeof(Quadric));
    M.corner = malloc(nt * 3 * sizeof(uint32_t));
    M.cg = malloc(nt * 3 * sizeof(uint32_t));
    M.next = malloc(nt * 3 * sizeof(int32_t));
    M.talive = calloc(nt, 1);
    uint32_t hcap = 16;
    while (hcap < nv * 2) hcap <<= 1;
    hkey = calloc(hcap, sizeof(uint32_t));
    rkey = calloc(hcap, sizeof(uint32_t));
    canon = malloc(nv * sizeof(uint32_t));
    uint8_t* gcount = calloc(nv, 1);
    E.cap = 16;
    while (E.cap < nt * 6) E.cap <<= 1;
    E.key = malloc(E.cap * sizeof(uint64_t));
    E.cnt = calloc(E.cap, sizeof(uint32_t));
    if (!M.grp || !M.grep || !M.locked || !M.bn || !M.bcount || !M.dead || !M.ver || !M.stamp || !M.head || !M.Q || !M.corner || !M.cg ||
        !M.next || !M.talive || !hkey || !rkey || !canon || !gcount || !E.key || !E.cnt)
        goto done;

    // Group vertex records by exact position; bounds for the error limit
    float lo[3] = { INFINITY, INFINITY, INFINITY }, hi[3] = { -INFINITY, -INFINITY, -INFINITY };
    for (uint32_t i = 0; i < nv; i++) {
        const float* p = &pos[i * 3];
        uint32_t b[3];
        memcpy(b, p, sizeof(b));
        for (int c = 0; c < 3; c++) {
            if (b[c] == 0x80000000u) b[c] = 0;  // -0 == +0
            if (p[c] < lo[c]) lo[c] = p[c];
            if (p[c] > hi[c]) hi[c] = p[c];
        }
        uint64_t ph = mix64(((uint64_t)b[0] << 32) ^ ((uint64_t)b[1] << 16) ^ b[2]);
        uint64_t key = vkey ? vkey[i] : i;
        // Identical record seen before?
        uint32_t rh = (uint32_t)mix64(ph ^ key) & (hcap - 1);
        canon[i] = i;
        for (;;) {
            uint32_t s = rkey[rh];
            if (!s) {
                rkey[rh] = i + 1;
                break;
            }
            uint32_t o = s - 1;
            if ((vkey ? vkey[o] : o) == key && !memcmp(&pos[o * 3], p, 3 * sizeof(float))) {
                canon[i] = o;
                break;
            }
            rh = (rh + 1) & (hcap - 1);
        }
        uint32_t h = (uint32_t)ph & (hcap - 1);
        for (;;) {
            uint32_t s = hkey[h];
            if (!s) {
                hkey[h] = i + 1;
                M.grp[i] = M.ng;
                M.grep[M.ng++] = i;
                break;
            }
            if (!memcmp(&pos[(s - 1) * 3], p, 3 * sizeof(float))) {
                M.grp[i] = M.grp[s - 1];
                break;
            }
            h = (h + 1) & (hcap - 1);
        }
    }
    // Distinct records per position: more than one is a seam
    for (uint32_t i = 0; i < nv; i++)
        if (canon[i] == i && gcount[M.grp[i]] < 2) gcount[M.grp[i]]++;
    for (uint32_t i = 0; i < nv; i++)
        if (gcount[M.grp[i]] > 1) M.locked[M.grp[i]] = 1;

    float ext2 = 0.0f;
    for (int c = 0; c < 3; c++) ext2 += (hi[c] - lo[c]) * (hi[c] - lo[c]);
    float max_err = err_rel * err_rel * ext2 * 0.25f;  // (err_rel * half diagonal)^2

    // Triangles; degenerate ones (repeated position) are dropped, as are
    // corners out of range
    for (uint32_t g = 0; g < M.ng; g++) M.head[g] = -1;
    uint32_t alive = 0;
    for (uint32_t t = 0; t < nt; t++) {
        uint32_t a = idx[t * 3], b = idx[t * 3 + 1], c = idx[t * 3 + 2];
        if (a >= nv || b >= nv || c >= nv) goto done;
        a = canon[a];
        b = canon[b];
        c = canon[c];
        uint32_t ga = M.grp[a], gb = M.grp[b], gc = M.grp[c];
        if (ga == gb || gb == gc || ga == gc) continue;
        uint32_t r[3] = { a, b, c }, g[3] = { ga, gb, gc };
        for (int k = 0; k < 3; k++) {
            M.corner[t * 3 + k] = r[k];
            M.cg[t * 3 + k] = g[k];
            M.next[t * 3 + k] = M.head[g[k]];
            M.head[g[k]] = (int32_t)(t * 3 + k);
        }
        M.talive[t] = 1;
        alive++;
        edge_add(&E, ga, gb);
        edge_add(&E, gb, gc);
        edge_add(&E, gc, ga);
        float n[3];
        const float *pa = gpos(&M, ga), *pb = gpos(&M, gb), *pc = gpos(&M, gc);
        cross3(pa, pb, pc, n);
        float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l > 0.0f) {
            float a_ = n[0] / l, b_ = n[1] / l, c_ = n[2] / l;
            float d = -(a_ * pa[0] + b_ * pa[1] + c_ * pa[2]);
            float w = l * 0.5f;  // Area weighted
            quad_plane(&M.Q[ga], a_, b_, c_, d, w);
            quad_plane(&M.Q[gb], a_, b_, c_, d, w);
            quad_plane(&M.Q[gc], a_, b_, c_, d, w);
        }
    }
    uint32_t start = alive;
    // Non-manifold edges (more than two triangles) lock their ends; open
    // edges (one triangle) make border vertices: exactly two border edges
    // slide along the border, anything else is a corner and locked
    for (uint32_t i = 0; i < E.cap; i++) {
        if (!E.cnt[i]) continue;
        uint32_t a = (uint32_t)(E.key[i] >> 32), b = (uint32_t)E.key[i];
        if (E.cnt[i] > 2) {
            M.locked[a] = M.locked[b] = 1;
        } else if (E.cnt[i] == 1) {
            if (M.bcount[a] < 2) M.bn[2 * a + M.bcount[a]] = b;
            if (M.bcount[b] < 2) M.bn[2 * b + M.bcount[b]] = a;
            if (M.bcount[a] < 3) M.bcount[a]++;
            if (M.bcount[b] < 3) M.bcount[b]++;
        }
    }
    for (uint32_t g = 0; g < M.ng; g++) {
        if (M.locked[g] || !M.bcount[g]) continue;
        M.locked[g] = M.bcount[g] == 2 ? 2 : 1;
    }

    uint32_t target = (uint32_t)((float)start * ratio);
    for (uint32_t g = 0; g < M.ng; g++) push_best(&M, g);
    uint32_t collapses = 0;
    while (alive > target && M.heap_n) {
        Cand c = heap_pop(&M);
        if (M.dead[c.u] || M.dead[c.v] || c.ver != M.ver[c.u]) continue;
        if (c.cost > max_err) break;
        uint32_t vrec = 0;
        if (!collapse_ok(&M, c.u, c.v, &vrec)) {
            if (st) st->rejected++;
            continue;
        }
        collapse(&M, c.u, c.v, vrec, &alive);
        collapses++;
    }

    if (st) {
        st->tris_in = nt;
        st->tris_out = alive;
        st->groups = M.ng;
        st->collapses = collapses;
        for (uint32_t g = 0; g < M.ng; g++) st->locked += M.locked[g] == 1;
    }
    // Worth it only if it saves at least a tenth of the triangles
    if (alive * 10 > nt * 9) goto done;
    uint32_t n = 0;
    for (uint32_t t = 0; t < nt; t++) {
        if (!M.talive[t]) continue;
        for (int k = 0; k < 3; k++) out[n++] = (uint16_t)M.corner[t * 3 + k];
    }
    ret = n;

done:
    free(M.grp); free(M.grep); free(M.locked); free(M.bn); free(M.bcount); free(M.dead); free(M.ver); free(M.stamp); free(M.head);
    free(M.Q); free(M.corner); free(M.cg); free(M.next); free(M.talive); free(M.heap);
    free(hkey); free(rkey); free(canon); free(gcount); free(E.key); free(E.cnt);
    return ret;
}
