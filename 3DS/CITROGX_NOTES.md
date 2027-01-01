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

**Mip spikes** (small levels picking up the texture's last row): mipmapping
is on again since section 6, capped at level 1, where a shape has to reach
the image's edge at half size to show it. Not seen yet.

## 5. Their cost formula (chapter 10)

From 3,539 draws on a New 3DS. Useful to rank our ideas before building:

| Work | Costs as much as |
|---|---:|
| One triangle | 27 pixels |
| One vertex with a 130-instruction program | 49 pixels |
| One command list | 11,000 pixels |
| 1 KB of texels from main memory | 232 pixels |

## 6. Second pass (2027-01-01, commit 69a0e33 of CitroGX)

Three more items from the book, built and checked in Azahar. The console
numbers are still to take.

**4-bit textures stay in linear memory (chapter 19).** In their Wind Waker
port the New 3DS GPU hung in one room with 58 ETC1 and 13 L4 textures in
VRAM, with a correct command list, and ran on with them in linear memory.
The cause is unknown. gx_tex.c now keeps ETC1, L4 and A4 out of the VRAM
copies: `S3D_TEX_VRAM_4BIT` (live, default 0; 1 = the old behavior, 0 drops
the 4-bit copies at once). Counter `tex.vram_4bit_kept`. Cost in Azahar at
the Fox spot: 75 of 193 KB bound per frame from VRAM, against 185 of 193 KB
with 4-bit textures allowed. The console A/B decides how much of the 3D gain
(-5.2 ms) is left. We never saw the hang ourselves.

VRAM copies are now sized from the stored mip chain (`e->levels`), not from
`tex.maxLevel`: the bind path rewrites maxLevel (0 with mips off), so the
copies held level 0 only, and mips switched on later would have read past
the VRAM block.

**Mipmaps, capped (chapter 10, rule 3: "use the small levels").** Mipmapping
has been off since 2026-11-25 (OPEN_BUGS 23): Ice Mountain's rock, a 256x64
texture with a thin snow band, blended into dark triangles at levels 2-3.
`S3D_TEX_MIPS` is live now (bench A/B), and `S3D_TEX_MIP_MAX` (live, default
1) is the smallest level sampled: level 1 halves the texels a minified
surface reads and stays away from levels 2-3; -1 = the whole chain. Counter
`gx.tex_mip_binds`. Azahar, Fox spot: off / capped at 1 / whole chain look
the same at screen size (489 and 1,038 of 96,000 pixels differ by more than
3%, the frozen scene's own noise is 196). An 8-stop warp tour with mips on
showed nothing wrong. On by default since the console benches below (the
user's choice, 2027-01-01); Ice Mountain still to look at on the console.

**Shadows (chapter 25).** The book's main advice, a simple model for the
shadow picture, is already in the game: `objRenderShadow` draws a model's
own shadow display lists when the model file has them. What we changed is
3D: the 3D profile (stereo_auto_3ds.c) used to turn shadows off; it now
drops them to Low, the one-quad decals (`S3D_STEREO_SHADOWS`, default 1; 2 =
High, 0 = Off; never above the 2D setting). Azahar, Fox spot, 2D: High adds
30 draws (324 -> 354) and ~2,850 triangles (21,160 -> 24,000) per frame; the
caster picture of Fox is redrawn about every other frame
(`shadow.tex_drawn`). Not done: their depth offsets against shadow
flicker (we have no report of it) and the PICA's depth shadow maps (not in
CitroGX 1.0 either).

Found on the way, older than this work (the GitHub build 3fcd39f does the
same): in Azahar, Shadows High draws no visible shadow under Fox at the Fox
and hub spots, where Low does. At the warp statue High shows Fox's detailed
shadow. To check on the console.

**Console (New 3DS XL, 2027-01-01), frozen hub spot, 90-frame rounds.**
The same spot on two boots drifts by up to ~1 ms, so compare within a table.

GitHub build 3fcd39f against this build (BD0FAFFB, defaults: 4-bit textures
out of VRAM, mips off, Low shadows in 3D where the old build had none):

| | 3D frame | 3D GPU | 2D frame | 2D GPU |
|---|---:|---:|---:|---:|
| 3fcd39f | 45.39 ms | 38.55 ms | 36.74 ms | 27.15 ms |
| BD0FAFFB | 39.04 ms | 31.14 ms | 35.89 ms | 23.24 ms |
| + mips (capped at 1) | 38.09 ms | 30.19 ms | 35.66 ms | 22.10 ms |
| + mips + 4-bit in VRAM | 37.83 ms | 30.54 ms | 36.18 ms | 22.10 ms |

3D: 22.0 -> 25.6 fps with the defaults. 2D stays CPU-bound (the GPU drops
by 4 ms, the frame by less than 1 ms). Single-switch benches on the earlier
boot: `S3D_TEX_VRAM_4BIT` 0 / 1 = 39.72 / 37.47 ms in 3D (the second boot
gave 1.0 ms), 36.29 / 36.24 ms in 2D; `S3D_TEX_MIPS` 0 / 1 = 40.42 / 38.90
ms in 3D, 36.46 / 35.88 ms in 2D.

Shadows (`S3D_SHADOW_MODE` 0 / 1 / 2 = Off / Low / High):

| | Off | Low | High |
|---|---:|---:|---:|
| 3D frame | 40.02 ms | 39.86 ms | 46.72 ms |
| 2D frame | 31.48 ms | 32.43 ms | 36.17 ms |

Low is free in 3D and 1 ms in 2D. High costs 6.7 ms in 3D and 3.7 ms in
2D, the largest 2D cost found in this pass.

User's choice after these numbers: mipmaps on by default (capped at level
1), 4-bit textures stay out of VRAM (`S3D_TEX_VRAM_4BIT=0`).
Build 1B0C6811 (these defaults): the user saw no visual bugs on the console.
