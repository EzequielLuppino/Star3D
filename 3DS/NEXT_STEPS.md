# Next steps (2026-12-18)

The current state, what is closed, and the order of the next experiments.
Baselines live in MULTICORE_PLAN.md; the testing loop is in README.md
("Testing on a console over the network"). This file is the short list.

## HANDING THE CONSOLE TO THE USER (control handoff)

When the user asks to control the game themselves, the spot-load / bench script
must be released first or it keeps pinning the camera and the player:

- `spot load <name>` (bench_3ds.c `spot_load` / `bench_frame`) sets
  `s_spot_ready` + `s_freeze = true`, and while frozen `bench_frame` writes
  `timeStop = 1` and `cam_write(&s_cam)` EVERY frame — the camera and the
  player position are held, so the user's stick/camera input does nothing.
- To hand control back: send `freeze 0` (cmd.txt). That clears `s_freeze`
  (bench_3ds.c `bench_freeze_cmd`), which stops the `timeStop = 1` /
  `cam_write` loop; the scene goes live and the user can drive.
- Verify the handoff landed: the log should show `freeze off`, and the
  `where player ...` / `fur player ...` lines should start moving again
  (a frozen scene stops updating the player position).
- Do NOT re-send `spot load` or any `cam_write`/position command while the
  user is driving — it re-grabs the camera.

## PAUSED: water-tess eyeball (resume here)

Was mid-way through the water-tessellation visual comparison (section 6 below).
State when paused:

- Goal: pick the lowest `S3D_WATER_TESS` that still looks right, make it the
  default. Priced: 16 -> 2 saves ~5.8 ms frame / ~5.9 ms GPU at the hub.
- A saved spot exists: `spot water` (sdmc:/3ds/star3d/spots/water.txt), the
  user's chosen view, player ~-5254 -778 -2719, water active (vidx_water
  ~75k/frame, water_tess_hits 11/frame). Reload with `spot load water`.
- The user drove to the spot themselves and saved it. They control the game;
  I capture positions.
- Two findings from the pause:
  1. `freeze 1` (timeStop=1) pins the water ripple (scene updates stop), so the
     ripple animation freezes. For a VISUAL comparison keep the scene LIVE
     (freeze 0), not frozen. The water ripple is driven by osGetTime() in
     wave_params (gx_render.c), but the freeze stops the scene updates that feed
     it. So: eyeball with freeze 0.
  2. The user reported a PRE-EXISTING visual bug: the water REFLECTION looks
     wrong (always there, not new). -> became the detour (see below).
- To resume: reload `spot water`, freeze 0, walk S3D_WATER_TESS 16/8/4/2 with
  the user, pick the default. The A/B entry S3D_WATER_TESS_AB exists (16/8/4/2/1).

## DETOUR (RESOLVED 2026-12-19): water reflection visual bug

FIXED and verified on hardware (build 1138CF02). Root cause: the fold's
`au[1] = -0.9375` sign and the transposed copy's reversed-column layout cancel
exactly, so the screen sample equals the texgen output `(S, T)`. The FlipY
matrix's `scaleT = -0.5` lands `T` on the vertex's OWN screen row (feedback =
"stretched, repeated Fox") instead of `1 - sv0` (the mirror the bug 32 floor's
`+0.5` matrix gets for free through the same fold). Fix: `upload_unit_texmtx`
gained a `mirror_v` argument that replaces the u-vector's rows[1] term with
`rows[2] - rows[1]`, turning the sample row into `240 - y_own`. `s_ws_mirror`
is set in `water_split_prepare` (FlipY signature on unit 0), applied by
`upload_texmtx`, re-applied by `draw_water_pass2`'s restore, and re-applied on
steady frames in `gx_render_prepare`'s early return. See OPEN_BUGS.md bug 28
(2026-12-19 addendum). History below.

User report: "there is a visual bug on the reflection that makes the water
reflection look wrong (was always there, not new)." Wrong orientation/offset at
the hub pond. This is a correctness bug, not perf. Find it, fix it, verify.

**What the user's Luma screenshots show (2026-12-18 17:04, hub pond, sunset):**
- The reflection is **stretching and repeating FOX himself** (the user's exact
  words: "it's stretching and repeating fox, not the stone bridge"). The water
  shows a tiled/stretched copy of Fox's own image instead of a mirror of the
  scene above the water (bridge, sky, rocks).
- Same in both eyes (left and right), so NOT stereo-specific.
- The water also carries a green tint that does not match the sunset sky.
- Screenshots: /tmp/opencode/luma/ (2026-12-18_17-04-38 top + top_right, the
  pond_zoom and cmp_L/cmp_R crops show it best).

**Leading hypothesis (screen-space fake mirror degenerates onto the viewer):**
The reflection is a screen-space Y-flip fake mirror: the water samples the
just-copied screen (the EFB grab, which CONTAINS Fox) through a Y-flipped
position texgen. On the GameCube this reads the scene above the water because
the water is below the camera and the flip maps each water pixel up to the
scene. If the port's Y-flip matrix, the screen->copy mapping (gx_copy.c au/av),
or the projection divide lands the coords on Fox's OWN screen-space image (the
bottom-centre of the screen, where Fox is drawn), the water tiles/repeats Fox.
Fox is the most saturated, highest-contrast thing on screen, so his image
dominates the smeared reflection. This is a coordinate-mapping/orientation bug
in the water reflection path, not the black-water bug (COPY bindings are
correct).

**The path (from states.txt state #770, the caustic water TEV):**
- unit0 = tc3 (mtx 33 = gCameraLightPerspectiveFlipYMatrix, the Y-flip "fake
  reflection"), unit1 = tc0 (mtx 30, refraction). Both sample the 320x240 screen
  copy (gNewShadowReflectionTexture), COPY-bound (correct, not the black-water
  bug 38). Translated to "pica 2 stages" (the water split).
- The reflection is a screen-space Y-flip fake mirror: the water samples the
  just-copied screen through a position texgen (GX_TG_MTX3x4 of GX_TG_POS).
- The smear/offset points at the screen->copy coordinate mapping (gx_copy.c
  au/av), the projection mode (GPU_TEX_PROJECTION on unit 0, water.v.pica), or
  the flip matrix. Bug 28 fixed the black wedge + wrong reflection with
  water.v.pica (projective unit 0) + edge fill; this looks like a residual
  mapping/offset error in the same path.
- Debug knobs: S3D_DBG_REFL_BOOST (default 1), S3D_DBG_REFL_PV (0 = projective,
  1 = per-vertex A/B). S3D_WATER_PROJ, S3D_COPY_EDGE, S3D_WATER_SPLIT.

**What the code review established (2026-12-18):**
- PICA wrap bits: 0 = GPU_CLAMP_TO_EDGE (libctru 3ds/gpu/enums.h). The port's
  screen-copy textures are created with only GPU_TEXTURE_MODE (gx_copy.c
  alloc_tex), so they CLAMP, not tile. The "repeating" is therefore NOT wrap
  tiling — it is the projection sampling a stretched/wrong region of the copy
  (clamp makes out-of-range reads smear the edge, which can read as repeats).
- The reflection is the game's own: setupWaterCausticTev (intersect_render.c
  4440) sets tc0 = GX_TG_MTX3x4 of GX_TG_POS through TEXMTX0 (refraction,
  gCameraLightPerspectiveScaledMatrix 0.4) and the FlipY matrix (camera.c:
  C_MTXLightPerspective(fovY, aspect, 0.5, -0.5, 0.5, 0.5)) is the Y-flipped
  "reflection". The port consumes these via the texgen; the orientation comes
  from the game's matrices (correct on GameCube), so the fault is in the
  port's translation: water.v.pica's per-fragment projective divide, the
  screen->copy au/av mapping (gx_copy.c), or the stereo parallax offset the
  water shader applies (the `stereo` uniform).
- Bug 28 (2026-10-18) fixed the BLACK wedge + wrong reflection with water.v.pica
  (projective unit 0) + edge fill and was verified on hardware (EBA4E4C4). This
  is a residual in the same path (or a stereo-specific one), not a regression of
  the black-water fix (COPY bindings are correct in the capture).

**Isolation plan (needs the game up; it was down at 8080 when last checked):**
1. ~~Confirm mono vs stereo~~ DONE: the user confirms the smear shows in MONO
   too. So it is NOT the stereo parallax offset in water.v.pica (suspect ruled
   out). It is in the base reflection path: the projective divide, the
   screen->copy au/av mapping, or the flip-matrix orientation.
2. A/B on hardware at the pond: S3D_WATER_PROJ=0 (per-vertex divide) vs 1
   (projective); S3D_COPY_EDGE=0 vs 1; S3D_DBG_REFL_PV=1 vs 0. Whichever flips
   the smear names the culprit.
3. Capture with S3D_CAP_COPIES=1 to see what the water actually samples (the
   copy contents) vs the on-screen scene. Also pull the water state's texgen
   matrices (mtx33 = FlipY) and check their orientation against the GameCube.

**DIAGNOSIS CONVERGED (2026-12-19, three independent methods agree):**
- Debug builds add S3D_DBG_WATER_MTX dumps: `wmtx` (texgen rows + au/av + the
  composed u/v vectors), `wview` (position matrix rows 0-2), `wvert` (the first
  water vertices' object positions + their position-matrix rows). The water pos
  is OBJECT-space; the water's position matrix (mtx 0) EQUALS the view matrix.
- The screen copy is CORRECT: copy5.ppm (the 640x480 EFB grab the water samples)
  is upright and matches the live screen. Not a copy-content bug.
- The game's matrices are reproduced EXACTLY: FlipY*C_MTXLightPerspective(60deg,
  aspect=4/3, 0.5, -0.5, 0.5, 0.5) composed over the dumped view matrix
  reconstructs the dumped reflection rows (coord 3) to 4 decimals; rows[2] =
  -view[2]. The matrix composition is NOT the bug.
- THE BUG, quantified: for on-screen water vertices the REFLECTION samples the
  copy OUTSIDE [0,1] (copy_u ~ +2.6..+4.2, copy_v ~ -2.4..-4.6 at one camera
  pairing) -> clamp-to-edge smears. The REFRACTION samples INSIDE [0,1]
  (copy_u ~ +0.66, copy_v ~ +0.90), which is why it looks fine.
- Image forensics on the real copy5 (two passes): the reflection's effective
  screen->copy map is copy_u = 0.8*x (horizontal CORRECT, no flip) but
  copy_v = y (vertical IDENTITY - NO MIRROR). A correct reflection needs the
  vertical axis mirrored about the waterline (copy_v ~ 2*WL - y). The water reads
  its OWN screen row (Fox's) instead of the mirrored row (bridge/sky).
- AXIS RESOLUTION (the copy is stored ROTATED in the 256x512 texture): the
  water's copy_u axis (au-driven, au[1]=-0.9375, carries the FlipY Y-flip via
  rows[1]) maps to the texture COLUMN -> the PPM row -> the SCREEN VERTICAL
  direction. copy_v (av-driven, av[1]=0, NO Y-flip) maps to the texture ROW ->
  the PPM column -> the SCREEN HORIZONTAL. So the forensics' "broken vertical
  axis" IS the water's copy_u (the Y-flip axis). Both methods flag the SAME axis.
- MECHANISM: the FlipY negative Y-scale flips rows[1], which feeds copy_u (the
  screen-vertical sample). But the result lands OUT of range / unmirrored instead
  of a clean Y-mirror: the au/av offset (au[2]=0.9375) does not compensate for
  the flip, so the screen-vertical sample inverts/displaces onto Fox's own row.
  The +0.5/+0.5 Krazoa floor (bug 32, same projective path) WORKS because it has
  NO Y-flip; the water's -0.5 FlipY is the differentiator.
- FIX DIRECTION: make the reflection sample the Y-flipped screen EXACTLY ONCE.
  Either compensate the au/av for the flipped rows[1] on the reflection coord, or
  correct the sign/offset in the reflection's u-vector composition
  (upload_unit_texmtx, gx_render.c ~3065), or flip the water split's reflection
  texgen. The matrix itself needs no change. PENDING: the exact one-line change
  (matrix subagent working the algebra).

## Session 2026-12-18 (night): what the queue produced