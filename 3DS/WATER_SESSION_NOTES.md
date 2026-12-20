# Water reflection session notes (2026-12-20, unattended overnight)

## What changed this session

1. **The reflection fade threshold is now a runtime uniform** (`S3D_WATER_FADE_AT`,
   1000x, default 900). It was a compile-time `.constf` (a 0.3 diagnostic) in
   water.v.pica; it is now a `.fvec` uniform (`fadeconst`) declared in all four
   shader variants, resolved through `gx_render_set_shader`, and uploaded by
   `upload_ws_fade()` from both the dirty (`water_split_prepare`) and the
   steady-frame re-apply paths, so a `set`/env change re-uploads live.
   - The fade stays flat (mad + cmp + ifc): the 512-instruction vertex-shader
     budget leaves no room for a runtime off-guard, so "off" is a threshold
     above every real `s/q` (2000).
   - Commits `4ad7eb0` (shader + wiring), on top of `4f6231c` (the blur `<=`
     fix + MAX_SWITCHES 224).

2. **Ten variant presets** (`3DS/water_variants/`): cmd.txt scripts that A/B the
   fade threshold, the copy blur and the mirror line on ONE build (all three
   knobs are live). README maps each variant to what it tests. Commit `6db8500`.

## The console crashed (2026-12-20 ~05:24)

Firing all ten presets in a loop (1.5 s apart) took the console down: after v1
(OK), v2-v10 all left 8080 and ftpd 5000 closed while the 3DS stayed pingable
and idle. It did not recover over ~5 minutes of waiting. The user is asleep, so
it could not be power-cycled.

**Likely cause (not confirmed - no log, both servers down):** each `set` bumps
the config generation, which invalidates the water-tessellation cache (the grid
regenerates). The individual knob changes are cheap - the blur knob only re-picks
which mip level is bound at draw time, it does NOT reallocate the copy (that
path keys on the game's own blur, not `S3D_WATER_REFL_BLUR`) - so ten rapid
changes read as churn/stress (repeated ~12k-triangle grid regeneration in a few
seconds) rather than a specific bug. **Individual** preset fires were each
verified rendering on hardware earlier (v1 baseline, v5 no-blur, v8 mirror-60),
so this is an artificial stress, not a normal-use bug. The presets README now
says: fire one at a time, with a pause.

**Follow-up (not done, needs the console):** confirm the crash is the rapid-fire
churn and not a real hazard (e.g. water-tess pool pressure under repeated
regeneration); the exact cause is unknown because no log could be pulled.

## A lead on the "tiny bit off" residual (not attempted)

The fade zeroes the water vertex's alpha (`outclr.w`) past the threshold. That
vertex alpha feeds BOTH split passes: pass 1 (reflection) uses it as the blend
factor, and pass 2 (refraction + konst) reads PRIMARY_COLOR (the vertex colour)
in its alpha combiner. So a hard alpha-zero fade may suppress the refraction too
in the faded region, not just the reflection - the water there could go flat /
lose its base colour rather than just dropping the reflection. With the old
diagnostic fade at 0.3 that region was most of the near water, which could be
exactly the "tiny bit off" the user saw.

A better fade would attenuate only the reflection (pass 1) and leave the
refraction (pass 2) intact. That needs the two passes to weight the fade
differently - a combiner/shader change (e.g. scale the reflection by the fade in
pass 1's combiner instead of zeroing the shared vertex alpha, or give pass 2 a
fade-independent alpha). Not attempted blind: it touches the shared combiner and
can't be verified on hardware with the console down. Worth trying first tomorrow
if the preset sweep doesn't find a satisfying fade/blur/mirror combination.

## State when the session ended

- Console: DOWN (pingable, no servers). Build `72DFCD40` was last running: the
  runtime-fade build, water spot loaded, freeze off, baseline config
  (fade 900 / blur 2 / mirror 70) fired via v1.
- Repo: all committed (`4f6231c`, `4ad7eb0`, `6db8500`). Working tree clean
  except these notes.
- The user's console env.txt (before the crash) had `S3D_WATER_MIRROR_Y=70` and
  `S3D_WATER_REFL_BLUR=2`.

## To resume tomorrow

1. Power-cycle / relaunch the game on the console.
2. Push the current build if needed (`make -C 3DS code NO_CIA=1 NO_GAMEDATA=1`,
   then PUT /app.3dsx + GET /restart, or FTP when the app is down).
3. `spot load water`, wait for the settle, `freeze 0` to hand control back.
4. Walk the variants: `curl -X PUT --data-binary @3DS/water_variants/vN.txt
   http://192.168.1.11:8080/cmd.txt`, ONE at a time with a pause, at the pond and
   at a grazing angle. Pick the winner; bake its three values in as defaults.
