# Water reflection variants (bug 28 follow-up)

Eleven candidate configurations for the hub-pond water reflection, to A/B on the
console. v1-v10 run on ONE build (`S3D_WATER_FADE_AT` became a runtime uniform
in 4ad7eb0; `S3D_WATER_MIRROR_Y` and `S3D_WATER_REFL_BLUR` were already live),
so a variant is just a few `set` commands fired through the net server — no
rebuild, no restart. v11 needs the newer build noted below.

## The three knobs

- `S3D_WATER_FADE_AT` (1000x, water.v.pica's fadeconst): the reflection's copy
  sample `s/q` is faded to the water base (alpha 0) once it passes this. Higher
  = more reflection kept (more rainbow risk near the camera); 2000 = off.
- `S3D_WATER_REFL_BLUR` (mip levels on the screen copy): the reflection copy is
  256x512 with 2 mip levels, so 0/1/2. Higher = softer (less magnification
  striping), blurrier reflection.
- `S3D_WATER_MIRROR_Y` (screen row the reflection mirrors about): lower lifts
  the reflection toward the trees/sky above the pond; higher keeps it near the
  near bank. The hub pond wants ~70-90.

## Firing a variant

Each variant is a cmd.txt script. Fire it with the game in-game and the pond on
screen (or `spot load water` + `freeze 0` first):

    curl -X PUT --data-binary @3DS/water_variants/vN.txt http://192.168.1.11:8080/cmd.txt

The game runs the `set` lines once (cmd.txt is deleted after reading) and the
water re-renders with the new values on the next frame.

If the console is down / the game was relaunched, `recover.sh` pushes the current
build, restarts, loads the water spot, releases the freeze and fires v1:

    3DS/water_variants/recover.sh [console-ip]

To capture all variants for comparison (one at a time, with a pause between each
so the config churn does not pile up), `capture_all.sh` loads the spot, fires
each variant, marks a capture and saves a 2x PNG per variant:

    3DS/water_variants/capture_all.sh [console-ip] [outdir] [pause-secs]

**Fire ONE variant at a time, with a few seconds between.** Each `set` bumps the
config generation, which invalidates the water-tessellation cache (the grid
regenerates); rapid-fire in a loop (10 in 15 s) crashed the console on
2026-12-20 (both net servers went down, the 3DS stayed pingable but idle). The
exact cause is unconfirmed (no log - both servers were down); the individual
knob changes are cheap (the blur knob only re-picks the bound mip level, it does
not reallocate the copy), so this reads as churn/stress rather than a normal-use
bug. Individual fires with a pause are fine — v1/v5/v8 were each verified
rendering on hardware.

## The variants

| # | file | fade | blur | mirror | what it tests |
|---|------|------|------|--------|---------------|
| 1 | v1_baseline.txt | 900 | 2 | 70 | the tuned default (user: "better, tiny bit off") |
| 2 | v2_nofade.txt | 2000 | 2 | 70 | fade off: how much rainbow the blur alone hides |
| 3 | v3_aggressive_fade.txt | 700 | 2 | 70 | fade harder: kill more of the near-water reflection |
| 4 | v4_soft_fade.txt | 1100 | 2 | 70 | fade later: keep more reflection, trust the blur |
| 5 | v5_noblur.txt | 900 | 0 | 70 | no blur: the raw magnification striping |
| 6 | v6_blur1.txt | 900 | 1 | 70 | half-res blur: between raw and quarter-res |
| 7 | v7_mirror80.txt | 900 | 2 | 80 | mirror lifted less: reflection nearer the bank |
| 8 | v8_mirror60.txt | 900 | 2 | 60 | mirror lifted more: reflection onto the trees |
| 9 | v9_blur2_fade700_m80.txt | 700 | 2 | 80 | combine the two fixes: hard fade + lifted mirror |
| 10 | v10_softest.txt | 1200 | 2 | 75 | most reflection kept, max blur, mid mirror |
| 11 | v11_fade_reflect_only.txt | 900 | 2 | 70 | + reflection-only fade (needs the build with S3D_WATER_FADE_REFLECT_ONLY) |

**v11 needs a newer build** than the one that crashed: it sets
`S3D_WATER_FADE_REFLECT_ONLY`, which decouples the refraction (pass 2) from the
reflection fade so the faded near water keeps its base colour. That switch is in
the build after the crash (md5 `74eddbe0...`), not yet on the console. Push it
when the console is back, then fire v11.

## Reading the results

At the pond (top-down) most variants look similar — the rainbow only appears at
**grazing / odd camera angles** (the user's original report). To compare fairly,
stand at the same spot and tilt the camera down toward the water's edge so the
reflection is seen at a steep angle, then fire each variant and note:

- rainbow / colour stripes on the near water (want: gone),
- whether the trees/sky still reflect (want: yes, not Fox),
- whether the reflection looks too blurry / washed out (want: subtle).

Record the winner's three values and bake them in as the code defaults.
