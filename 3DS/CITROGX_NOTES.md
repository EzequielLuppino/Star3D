# CitroGX: field notes for Star 3D

Source: https://github.com/EstebanPdN/CitroGX (EstebanPdN, MIT), version 1.0
with the developer manual (docs/book). Read 2026-12-31 at commit ba93822.

CitroGX is a C++20 renderer that writes PICA200 command lists itself, from
the Twilight Princess port. It is not a GX translator: the game calls its own
API (`camera()`, `mesh()`, `batch()`, materials as C++ constant expressions)
with models and textures in its own format. A second thread builds the
lists from the record of the step before. The book breaks real frames down
one draw at a time and gives measured costs on a New 3DS.

## 1. Not adopted as our renderer

- Using it means rewriting the game's draw code (decomp code in foxhollow)
  against its API, plus a model and texture converter. We keep the GX layer
  (gx_rec, gx_render, gx_tev) on citro3d.
- What it has we mostly have already: a recording game thread and a render
  thread on core 1 (MULTICORE_PLAN.md), and the same chip limits (6 stages,
  3 textures, 20 matrices). It caps lights at 2 per surface.
- Not useful to us now: 60 pictures from 30 game steps (needs the game to
  hand over two poses per joint), and bloom and corner shade (more GPU work,
  and in 3D the GPU is our wall).
- Its software PICA200 (host/) does not model fragment lighting, so it would
  not have helped with the per-pixel lighting bug.

We copied no code. The four items below are our own code after ideas and
measurements from the book (credited in README.md).

## 2. Four lights in one register (chapter 23)

The book stores one quantity of four lights in each register (x of four
lights, then y, then z, ...), so one instruction does the work of four.
Their table: 3 lights 80 -> 70 instructions per vertex, 5 lights 106 -> 83,
5 with cones 173 -> 83.

**Our numbers first** (Azahar, counters `gx.vidx_l0`..`gx.vidx_l4p`, lit
indices per frame by the lights the shader evaluates): hub with Fox,
38-49k with 0 lights, **none with 1**, 1.5k with 2, 3.1k with 3, none with
4+. Every light we evaluate comes from a 2- or 3-light draw, where packing
wins most. Most lit draws have no light at all.

**Done** (gx/default.v.pica, gx_render.c `upload_lighting`):
- `lightdata[36]`: two groups of four lights, 18 vectors each (position
  x/y/z, spot direction x/y/z, a0/a1/a2, k0/k1/k2, specular flag, diffuse
  clamp flag, then one rgba color per light with the color and alpha masks
  folded in). Replaces lightpos/lightdir/lightcol/lighta/lightk[7].
- `lightgroup` proc: ~54 instructions for four lights, where `onelight` was
  ~45 for one. `lightgrp[2]` bools (b3-b4) skip a group without lights.
- With no light at all the normal is no longer transformed.
- All 8 GX lights fit now (the old layout had 7 because of the stereo
  uniform; STEREO_PLAN.md). `S3D_VLIGHT_MAX` (live, debug) caps the lights.
- Shader code: 505 of 512 words, 46 operand descriptors (old: 61).

**Checked on Azahar** (full render captures, same frozen spot, old build
c38fab6 against the new one): the lighting pass (`light.bmp`, vertex
lighting only) is equal except at Fox's edges, which move with his animation
in the ID pass too. The game's lit 32x32 offscreen renders (copy2/3/8: two
specular lights in the color channel, a clamped spot light in the alpha
channel), which then light Fox, are equal within 1/255.

**Console boot benchmark (build F90B7537):** 1 / 2 / 4 / 8 lights = 0.347 /
0.347 / 0.347 / 0.480 us per vertex (unlit 0.211, lit with lighting off
0.227 on the same boot). 2 lights -13%, 4 lights -43%, 8 lights -53%; 1 light
+16% (no hub draw has exactly one in Azahar). Still to do: the frozen 3D
hub against the old build. Earlier plan for reference: the boot benchmark (`vertex shaders`
lines, `S3D_BENCH`) against build 039826F3 (1 / 2 / 4 / 8 lights: 0.298 /
0.400 / 0.611 / 1.032 us per vertex). Expected: 1-4 lights about the same as
the old 1 light, 8 lights about two groups. Then the frozen 3D hub against
the old build. Estimate, not measured: about -1 ms of GPU from the 2- and
3-light draws, maybe as much again from skipping the normal of the 0-light
draws.

**Azahar only, old build:** at the hub spot the old build showed two big
translucent green streaks in front of the camera that the new build does
not. They are not lighting (they stay with `S3D_DBG_NOLIGHT=1`, and the
lighting pass matches) and the user never saw them on the console. Not
followed further.

## 3. Textures in VRAM (chapter 19)

The book: 1 KB of texels from main memory costs as much as 232 pixels; one
Twilight Princess frame went from 1.99 MB to 0.36 MB of texels from main
memory with 95 of 103 large textures in VRAM.

**Done** (gx_tex.c, the same mechanism as the display lists' VRAM copies in
gx_dlcache.c): build-time converted textures bound in 4 frames get a GX
transfer copy of their whole mip chain at the next render frame begin, and
are sampled from VRAM once the copy's frame is done (fence). Up to 8 copies
and 256 KB per frame, 1 KB to 256 KB per texture, cold copies (60 frames)
make room. Switches, all live:
- `S3D_TEX_VRAM` (1): 0 drops every copy.
- `S3D_TEX_VRAM_KB` (1024): cap.
- `S3D_TEX_VRAM_RESERVE_KB` (384): VRAM kept free, on top of the render
  targets still owed (`gx_vram_pending_targets`).
- `S3D_TEX_VRAM_FIRST` (1): a texture without room takes VRAM from the least
  recently drawn display list copies (`gx_dlcache_vram_yield`, at most once
  every 3 frames). Without it the lists took all VRAM first (2,458 "no room"
  in the first 600 frames at boot, and none came back after 0 -> 1).
- Counters `tex.vram_kb`, `tex.bound_kb`, `tex.bound_vram_kb`,
  `tex.vram_copies`; a `texvram` log line every 600 frames.

**Checked on Azahar:** hub with Fox, 26 textures (140 KB) in VRAM, 140 of the
145 KB bound per frame from VRAM; the display lists went from 1254 to 1118 KB
in VRAM (89% -> ~80% of cached indices from VRAM). `S3D_TEX_VRAM` 1 -> 0 -> 1:
pixel-identical captures. The logged part of a 21-warp tour: no failed
allocation.

**Console (build F90B7537, New 3DS XL, 2026-12-31),** `spot load hub`, 4
rounds of 90 frames:

| S3D_TEX_VRAM | 3D frame | 3D GPU | 2D frame | 2D GPU |
|---|---:|---:|---:|---:|
| 0 | 42.17 ms | 35.52 ms | 34.29 ms | 24.81 ms |
| 1 | 36.98 ms | 28.87 ms | 34.08 ms | 20.68 ms |

-5.2 ms of frame in 3D (23.7 -> 27.0 fps), though the display lists fall from
~23% to ~7% of indices drawn from VRAM: textures gain far more from VRAM
than vertices. 2D stays CPU-bound. 43 textures (261 KB) in VRAM, 261 of 273
KB bound per frame from VRAM. `S3D_TEX_VRAM_FIRST` 0 / 1 once the textures
were in: 36.00 / 35.94 ms (no difference, it only matters while they move
in). The user saw nothing wrong in play.

## 4. Console-only faults (chapter 36)

Two PICA rules from the book's fault list that Azahar does not model.
Neither is confirmed on our console yet (HARDWARE_DEBUG.md, Azahar blind
spots).

**Three raster inputs after stage 0 ("Brown soil").** A combiner stage after
stage 0 whose function reads three different inputs from the vertex color
and the textures reads only two of them and gets the previous stage's
result for the third (their hardware test: 1,613 of 1,620 such squares
wrong, 0 of 7,798 with two or fewer). Done (gx_tev.c `split_ras3`, runs on
every compile): such a stage is split. A new stage in front of it moves the
third input into the previous result (REPLACE with the same operand), the
stage reads it from there, buffer latches move with their stages. One more
PICA stage; skipped (`tev.ras3_unfixed`) when there is no free stage or a
latch at stage 3 would have to move. `S3D_TEV_RAS3` (boot, 1); 0 = count
only. Counters `tev.ras3_stages`, `tev.ras3_split`, `tev.ras3_programs`, and
a `three raster inputs after stage 0` warning with the GX stages for the
first `S3D_TEV_RAS3_LOG` (8) programs. Azahar: none at the hub, the attract
scene or map 54.

**Texels past 32,768 ("Streaks on a bridge").** The chip counts the texels
of a level with 16 bits: past texel 32,768 the coordinate stops changing and
the pixels near the camera show streaks. Done: a check only, `S3D_DBG_UV=1`
(live, costs a pass over each cached draw's indices). For each affine slot
that samples the vertex texcoords it scales the draw's coordinate range to
texels: counters `gx.uv_over_draws` and `gx.uv_over_fixable` (the range
itself is shorter, so one integer shift of the whole draw through its
texture matrix would fix it), and `texels past 32768` warnings for the first
`S3D_DBG_UV_LOG` (8) draws. Azahar: none at the hub. A fix only if the check
finds such draws on the console.

**Mip spikes** (small levels picking up the texture's last row): does not
apply while mipmapping stays off (`S3D_TEX_MIPS=0`).

## 5. Their cost formula (chapter 10)

From 3,539 draws on a New 3DS. Useful to rank our ideas before building:

| Work | Costs as much as |
|---|---:|
| One triangle | 27 pixels |
| One vertex with a 130-instruction program | 49 pixels |
| One command list | 11,000 pixels |
| 1 KB of texels from main memory | 232 pixels |
