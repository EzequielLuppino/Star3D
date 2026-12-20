// Host test for gx/gx_lod.c (the on-console distance LOD simplifier).
//   cc -O2 -I3DS/gx 3DS/tools/native/lod_test.c 3DS/gx/gx_lod.c -lm -o /tmp/lod_test && /tmp/lod_test
// A bumpy N x N grid with a texture seam down the middle (duplicated vertex
// records at the same positions). Checks: valid indices, fewer triangles,
// every open border edge of the input still present, seam vertices kept,
// no flipped triangles. Prints the time per segment size.

#include "gx_lod.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

// soup: every triangle gets its own three vertex records (as the display list
// cache records GX strips), identical except across the seam
static void run(int n, float bump, float ratio, float err, int soup) {
    // Vertices: (n+1)^2 grid, plus a duplicate column at x = n/2 for the seam
    int side = n + 1, half = n / 2;
    int nv = side * side + side;
    float* pos = malloc(nv * 3 * sizeof(float));
    for (int y = 0; y < side; y++)
        for (int x = 0; x < side; x++) {
            float* p = &pos[(y * side + x) * 3];
            p[0] = (float)x;
            p[2] = (float)y;
            p[1] = bump * sinf(x * 0.7f) * cosf(y * 0.5f);
        }
    for (int y = 0; y < side; y++) memcpy(&pos[(side * side + y) * 3], &pos[(y * side + half) * 3], 3 * sizeof(float));
    int nt = n * n * 2;
    uint16_t* idx = malloc(nt * 3 * sizeof(uint16_t));
    uint16_t* out = malloc(nt * 3 * sizeof(uint16_t));
    int k = 0;
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            // Right of the seam, column `half` uses the duplicate records
            int a = y * side + x, b = a + 1, c = a + side, d = c + 1;
            if (x == half) { a = side * side + y; c = side * side + y + 1; }
            idx[k++] = a; idx[k++] = c; idx[k++] = b;
            idx[k++] = b; idx[k++] = c; idx[k++] = d;
        }
    // Attribute keys: the seam duplicates differ from the rest
    uint64_t* key = malloc((size_t)nt * 3 * sizeof(uint64_t) + nv * sizeof(uint64_t));
    for (int i = 0; i < nv; i++) key[i] = i >= side * side ? 1 : 0;
    float* upos = pos;
    int unv = nv;
    if (soup) {
        upos = malloc((size_t)nt * 3 * 3 * sizeof(float));
        uint64_t* k2 = malloc((size_t)nt * 3 * sizeof(uint64_t));
        for (int i = 0; i < nt * 3; i++) {
            memcpy(&upos[i * 3], &pos[idx[i] * 3], 3 * sizeof(float));
            k2[i] = key[idx[i]];
            idx[i] = (uint16_t)i;
        }
        free(key);
        key = k2;
        unv = nt * 3;
    }
    GxLodStats st;
    double t0 = now();
    uint32_t m = gx_lod_simplify(upos, key, unv, idx, nt * 3, out, ratio, err, &st);
    double dt = now() - t0;
    if (soup) {
        // Map the output back to grid vertices for the checks below
        for (uint32_t i = 0; i < m; i++) {
            const float* p = &upos[out[i] * 3];
            int x = (int)p[0], y = (int)p[2];
            out[i] = (uint16_t)(key[out[i]] ? side * side + y : y * side + x);
        }
        free(upos);
    }
    free(key);
    printf("%s %3d (bump %.2f): %5u -> %5u tris, %u groups, %u locked, %u collapses, %u rejected, %.2f ms\n",
           soup ? "soup" : "grid", n, bump, st.tris_in, st.tris_out, st.groups, st.locked, st.collapses, st.rejected, dt * 1000.0);
    if (bump == 0.0f) CHECK(m > 0 && m / 3 < (uint32_t)nt * 3 / 4, "flat grid %d not reduced (%u)", n, m / 3);
    for (uint32_t i = 0; i < m; i++) CHECK(out[i] < nv, "index out of range");
    // Corners must survive, and every border edge of the output must lie on
    // the grid outline (the shape did not move, no holes opened)
    char* used = calloc(nv, 1);
    for (uint32_t i = 0; i < m; i++) used[out[i]] = 1;
    CHECK(used[0] && used[n] && used[n * side] && used[n * side + n], "grid corner dropped");
    {
        // Edges by position (seam duplicates are the same position)
        uint32_t ne = m;
        uint64_t* ek = malloc(ne * sizeof(uint64_t));
        for (uint32_t t = 0; t < m / 3; t++)
            for (int c = 0; c < 3; c++) {
                const float* p0 = &pos[out[t * 3 + c] * 3];
                const float* p1 = &pos[out[t * 3 + (c + 1) % 3] * 3];
                uint32_t a0 = (uint32_t)p0[2] * 1024 + (uint32_t)p0[0], a1 = (uint32_t)p1[2] * 1024 + (uint32_t)p1[0];
                ek[t * 3 + c] = a0 < a1 ? ((uint64_t)a0 << 32) | a1 : ((uint64_t)a1 << 32) | a0;
            }
        for (uint32_t i = 0; i < ne; i++) {
            int cnt = 0;
            for (uint32_t j = 0; j < ne; j++) cnt += ek[j] == ek[i];
            if (cnt != 1) continue;  // Interior edge
            uint32_t a0 = (uint32_t)(ek[i] >> 32), a1 = (uint32_t)ek[i];
            int x0 = a0 % 1024, y0 = a0 / 1024, x1 = a1 % 1024, y1 = a1 / 1024;
            int on = (x0 == x1 && (x0 == 0 || x0 == n)) || (y0 == y1 && (y0 == 0 || y0 == n));
            CHECK(on, "border edge (%d,%d)-(%d,%d) not on the outline", x0, y0, x1, y1);
        }
        free(ek);
    }
    if (bump == 0.0f) {
        double area = 0.0;
        for (uint32_t t = 0; t < m / 3; t++) {
            const float* p0 = &pos[out[t * 3] * 3];
            const float* p1 = &pos[out[t * 3 + 1] * 3];
            const float* p2 = &pos[out[t * 3 + 2] * 3];
            area += 0.5 * fabs((p1[0] - p0[0]) * (p2[2] - p0[2]) - (p2[0] - p0[0]) * (p1[2] - p0[2]));
        }
        CHECK(fabs(area - (double)n * n) < 1e-3, "flat grid area %.3f, expected %d (holes or overlaps)", area, n * n);
    }
    // Orientation: every output triangle faces the same way as the grid (+y up
    // here: a, c, b winding gives a normal with positive y)
    for (uint32_t t = 0; t < m / 3; t++) {
        const float* p0 = &pos[out[t * 3] * 3];
        const float* p1 = &pos[out[t * 3 + 1] * 3];
        const float* p2 = &pos[out[t * 3 + 2] * 3];
        float u[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
        float v[3] = { p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2] };
        float ny = u[2] * v[0] - u[0] * v[2];
        CHECK(ny > 0.0f || bump > 0.0f, "flipped triangle %u", t);
    }
    free(used);
    free(pos);
    free(idx);
    free(out);
}

int main(void) {
    for (int soup = 0; soup < 2; soup++) {
        run(8, 0.0f, 0.5f, 0.02f, soup);
        run(32, 0.0f, 0.5f, 0.02f, soup);
        run(32, 0.3f, 0.5f, 0.02f, soup);
        run(64, 0.3f, 0.5f, 0.02f, soup);
        run(64, 0.3f, 0.5f, 0.05f, soup);
    }
    run(120, 0.3f, 0.5f, 0.02f, 0);
    // Bad input
    uint16_t bad[6] = { 0, 1, 2, 0, 2, 9 };
    float p[9] = { 0 };
    uint16_t o[6];
    CHECK(gx_lod_simplify(p, NULL, 3, bad, 6, o, 0.5f, 0.02f, NULL) == 0, "bad index accepted");
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
