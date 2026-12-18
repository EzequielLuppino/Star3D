# Next steps (2026-12-18)

The current state, what is closed, and the order of the next experiments.
Baselines live in MULTICORE_PLAN.md; the testing loop is in README.md
("Testing on a console over the network"). This file is the short list.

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

## DETOUR (current): water reflection visual bug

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
1. Confirm mono vs stereo: does the smear appear with 3D off? (The Luma shots
   were stereo. If mono is clean, it is the stereo parallax offset in
   water.v.pica shifting the screen-projected reflection per eye.)
2. A/B on hardware at the pond: S3D_WATER_PROJ=0 (per-vertex divide) vs 1
   (projective); S3D_COPY_EDGE=0 vs 1; S3D_DBG_REFL_PV=1 vs 0. Whichever flips
   the smear names the culprit.
3. If it is the stereo offset: the water shader's `mad r13.x, r3, stereo.x,
   r13.x` parallax is applied to the clip position BEFORE the texgen divide, so
   it shifts the reflection sample per eye — likely the bug in stereo.
4. Capture with S3D_CAP_COPIES=1 to see what the water actually samples (the
   copy contents) vs the on-screen scene.

## Session 2026-12-18 (night): what the queue produced