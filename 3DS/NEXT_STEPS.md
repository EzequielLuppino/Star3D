# Next steps (2026-12-18)

The current state, what is closed, and the order of the next experiments.
Baselines live in MULTICORE_PLAN.md; the testing loop is in README.md
("Testing on a console over the network"). This file is the short list.

## Session 2026-12-18 (night): what the queue produced

Ran the queue autonomously against the console (build 278B335F, an
instrumented build of b57ed46 + the bench/diag tooling below). Hub spot,
frozen, user's settings, stereo, New 3DS XL.

### 1. The VRAM question (S3D_DL_VRAM) — CLOSED, it is a small win, never a loss

Instrumentation added first (commit b7c2f70): the bench now logs `gpu.ppf_us`
and `gpu.psc_us` per round (gx_init.c keeps them next to p3d), and diag_3ds.c
gains a `S3D_DL_VRAM_AB` entry. The open question was about ppf (display
transfers and texture copies), which the p3d-only column never showed.

A/B at the hub spot (90f x 3 and 120f x 4 rounds), `S3D_DL_VRAM 1 0`:

| | DL_VRAM=1 | DL_VRAM=0 |
|---|---|---|
| frame | **45.3-45.7 ms** | 45.9-46.5 ms |
| gpu (p3d) | **40.8-41.1** | 41.3-41.9 |
| ppf | 2.6-2.9 | 2.6-2.9 |
| lists in VRAM | 340-718 KB (26-47% idx) | 0 |

**DL_VRAM=1 was faster in every single round (~-0.6 ms frame, -0.6 gpu) and
ppf was identical** — the lists' VRAM residency does not cost transfer time.
The 2026-12-10 worry (lists grab 92%, ppf doubles to 5.3) did not reproduce:
the lists settle at 26-47% here and ppf stays ~2.7. `S3D_DL_VRAM_RESERVE_KB`
0 vs 384 made no difference (both reach 718 KB / 47%) — the reserve is not the
binding constraint at this spot. Verdict: **S3D_DL_VRAM=1 stays on; it never
makes a frame longer and is a small consistent win.** The question is closed.

### 2. Core-0 offload — premise is stale, do NOT do it as written

Measured the render thread with the probe sampler (S3D_PROBE=2) at the hub.
The old concentrated targets from the FAR2-era profile are gone:

- `gx.prepare` (state setup per list) is now **~1.2 ms** (was ~7.4).
- draw submission (`gx.draw.update` + `gx.draw.submit`) is now **~1.4 ms**
  (was ~8.3) — the c3d fast paths and dedup already took it.
- The render thread's time is **spread thin**: gx.dl.uncached 4.8 (star field),
  c3d.uniforms 3.9, GXCopyTex 3.1, gx.draw 2.9, gx.dl.segment 2.7, dl.lookup
  2.0, state delta 1.9, gather16 1.9, ... and it has **~6 ms of slack**
  (gx_gpu_wait_previous 4.6 + rt:idle 1.5).

The wall structure now: **GPU ~45 ms busy (p3d 41.7 + ppf 2.6 + psc 0.65) is
the tightest item against a 46.8 ms frame**, with the render thread (~40 ms of
real work) right behind and the game thread fence-bound (15 ms fence wait).
Moving render-thread CPU work to core 0 would not cut the frame — there is no
concentrated CPU block left to move, and the GPU is the limit. **The F-Zero X
"overlap, not cheaper GPU work" precedent does not apply here: the overlap is
already in (step 4), and the GPU is now the wall.** Skip step 2 as written.

### 3. FAR2 — unchanged, still reverted (verdict filed above)

### 4. Star field — priced, switch added (commit bb5b242)

The render thread's biggest single item at the hub was `gx.dl.uncached`
(~4.8 ms): the 92 star display lists. They are **static** geometry (built
once in `initSkyStars`, `foxhollow/game/src/main/skystars.c`), but
`drawSkyStars` randomises each list's TEV colour and point size every frame
(`randomGetRange` per list), so the dlcache's state hash never matches and the
lists are re-decoded + point-expanded every frame (`dl.dynamic` 92/frame).

Added `S3D_STARS` (default on) gating `drawSkyStars` in
`patches/main/lightmap.c.sed` (`port_stars_enabled`, gx_init.c), plus a
`S3D_STARS_AB` entry. Hub A/B (90f x 3, frozen):

| | stars on | stars off | Δ |
|---|---|---|---|
| frame | 46.09 ms | 44.55 ms | **−1.5 ms** |
| gpu (p3d) | 41.60 | 40.30 | −1.3 ms |
| draws | 557 | 466 | −91 |

Stars are a **night sky** — at the daytime hub they are essentially invisible,
so off is a clean ~1.5 ms there, but at night they are visible. Decision: the
switch **defaults on** (no visual change anywhere); it is a priced lever that
can be cut per scene (or gated by time of day later, reusing the game's own
`setStarsHidden` / sun-position alpha). Not a blanket default-off.

### 5. Time-of-day star gate — built, default, verified (c23e618, c366286)

`S3D_STARS` gained a night-only mode, now the default (mode 2). It reads the
game's own clock — `gSkyState->timeOfDay` (offset 0x20C) — and draws stars only
in the game's own night window, the exact one `getSunPos`
(`foxhollow/game/src/dlls/engine/5/5.c`) uses: `timeOfDay >= 75600 (21:00) ||
< 18000 (05:00)`. Modes: `0` off, `1` on every frame, `2` night-only (default).
`S3D_STARS_AB` cycles 1 / 2 / 0.

Verified on hardware (build 466F2C69, hub spot, New 3DS XL):

| S3D_STARS | frame | gpu (p3d) | draws |
|---|---|---|---|
| 1 (on) | 47.20 ms | 42.57 | ~552 |
| 2 (night-only, daytime) | **45.27 ms** | **41.17** | ~460 |
| 0 (off) | 45.26 ms | 41.13 | ~460 |

Mode 2 matches mode 0 in the daytime (stars skipped, the full ~1.9 ms win) and
draws at night (verified: at 23:08 the draw count rises to ~550 and
`dl.dynamic` to 92/frame; drift past 05:00 drops it back to ~460). So the gate
keeps the night sky and still banks the daytime win.

**Testing gotcha:** the bench freeze loop calls `cam_write` every frame, which
rewrites `gSkyState->timeOfDay` from the saved spot — so a remote `tod <sec>`
while frozen is clobbered the next frame and the scene stays pinned to the
spot's time. To test a different time of day, `freeze 0` first (then re-freeze
or reload the spot afterwards). The `where` log's `time` field reads the same
offset, so it shows the pin too.

### 6. Water tessellation — the biggest GPU lever found (S3D_WATER_TESS A/B)

The GPU is the wall (`p3d` ~41-46 ms) and the plan already established it is
**vertex-bound** (low resolution did not help, per-draw state is cheap). The
`gx.vidx_*` counters at the hub show where the vertex load is: `vidx_lit`
~148k indices/frame and `vidx_water` ~147k — **water tessellation is ~half of
it**. Water tessellation (`gx/gx_render.c water_tess_level`, `S3D_WATER_TESS`,
default 16) is the ripple stand-in's vertex grid: the PICA lacks the game's
indirect texturing, so the water warp offsets are moved per vertex, and each
water triangle is cut into an N x N barycentric grid (tris = n*n). It is a pure
vertex multiplier, so cutting it cuts `p3d` directly.

Added a `S3D_WATER_TESS_AB` entry (16 / 8 / 4 / 2 / 1) and ran it at the hub
(90f x 2, frozen, build 6B526C41):

| S3D_WATER_TESS | frame | gpu (p3d) | idx/f |
|---|---|---|---|
| 16 (default) | 45.53 ms | 41.38 | 115669 |
| 8 | 44.24 ms | 40.02 | 114954 |
| 4 | 41.27 ms | 37.02 | 93653 |
| 2 | 39.75 ms | 35.48 | 81972 |
| 1 | **39.21 ms** | **34.93** | 79046 |

**16 -> 2 saves ~5.8 ms frame / ~5.9 ms GPU (21.7 -> 25.1 fps)** — bigger than
the whole star lever, and it scales smoothly with no draws added or removed
(draws stay ~463; only indices drop). `ppf`/`psc` are flat, so it is purely
vertex work. The trade is visual: the level is the ripple grid's resolution, so
low levels coarsen the water's indirect-texture stand-in (tess=1 is a flat
plane, no per-vertex warp). The right default is a visual call — needs a look
at the water at 16 vs 8 vs 4 on hardware — not a blind perf cut. The lever and
its price are now on the record; the decision is the user's.

### What the data points at instead (for the next session)

The GPU is the wall and the biggest single render-thread item is the star
field. Candidate levers, by what the numbers suggest:
- **Star field**: 92 dynamic lists decoded every frame (`gx.dl.uncached`
  ~4.8 ms render-thread) + 710 quads expanded. They write CP/XF matrices (the
  field rotates with the camera) so they are genuinely dynamic, but the point
  positions are static. `S3D_POINT_CULL` already drops 3890 of 4600 points.
  Worth checking whether the stars are even visible at the daytime hub spot
  (behind the sky backdrop) — if not, a visibility gate is a free cut.
- **GPU vertex load**: the GPU is vertex-bound in stereo (the second eye
  doubles it). This is the FAR2 family of ideas, but the built version's
  composite tax ate the saving; a revisit needs a cheaper composite.
- Do NOT re-chase per-draw CPU costs (dedup/memo/c3d-fast already thinned
  them) or the render thread in isolation (it has slack).

## Where we are

Hub spot (frozen, `spot load hub`, user's settings), New 3DS XL, stereo:

| | frame | GPU | scene/render thread |
|---|---|---|---|
| current build (b57ed46) | 50.6 ms (19.7 fps) | 41.5 | 22.3 (own 17.6) |

- The render thread is the wall at this spot (`rt.replay` ~51 ms in profile
  terms; the frozen scene keeps it near the GPU). The GPU is close behind.
  Cuts on either side alone stop paying at ~1 ms; the wins have to hit both
  or move work off a busy core.
- The FAR2 experiment (distance drawn once per stereo frame) was built,
  hardware A/B'd and **reverted**: at threshold 2000 it saves ~0.8 ms GPU but
  costs +2.7 ms frame (+5.8 ms render-thread/scene) — the frame-late
  composite's CPU cost outweighs the stereo vertex saving. Filed as
  "measured, not worth it at this threshold", not "broken".
- Durable fact from that round: citro3d requires power-of-two texture
  dimensions (checkTexSize), so any VRAM texture must be pow2 with a
  sub-window if needed (the gx_copy.c pattern). See POCKETPORT_NOTES.md §1.

## Queue, in order

### 1. The VRAM question (S3D_DL_VRAM), priced first

Open since 2026-12-10: cached lists in VRAM vs gx_copy.c's screen-copy
textures compete for the same 6 MiB; whichever allocates first wins. The
lists got 340 KB (24%) in one run and 1.5 MB (92%) in another, and with 92%
`gpu.ppf_us` was 5.3 ms instead of ~2.6 — suspected transfer cost, never
measured cleanly.

Experiment (no code needed): frozen hub spot, slider up **from boot** vs
raised later, `bench 90 3 S3D_DL_VRAM 1 0` in both. Read frame, `gpu.p3d_us`,
`gpu.ppf_us`, and the dlcache VRAM KB per value. Rule from POCKETPORT_NOTES
§2.4 (required-first budgeting): required textures (screen copies, targets)
must fit before optional residency (cached lists). If DL_VRAM=1 never makes
a frame longer under both slider schedules, the question is closed and the
reserve can stay as is; if it does, the fix is a reservation for the copies
before the lists claim VRAM.

### 2. Move render-thread work to core 0

The game thread idles ~12 ms/frame at the hub (waits for the render thread);
core 2 is the limit. Candidates by size in the frozen profile:

- state setup per list (`gx.prepare` / TEV+bindtex) ~7.4 ms,
- cached draw submission ~8.3 ms,
- uniforms ~3.0 ms.

Precedent (POCKETPORT_NOTES §3): F-Zero X / G-Diffuser — the win comes from
CPU/GPU *overlap*, not from making GPU work cheaper. The first step is
measurement, not a move: which of these zones can run on core 0 without
reading game memory the game thread is about to rewrite (the render fence
already orders that), and what it costs to hand state over. A wrong split
just moves the wall.

### 3. Only then: FAR2 revisited, differently

The 2026-12-10 pricing said up to ~9-10 ms GPU if the whole distance were
drawn once (FAR2=1: GPU 47.6 -> 31.5). The built version's composite tax ate
the saving at threshold 2000 (only 29 draws routed). A revisit would need
either a much cheaper composite (texture copy instead of re-drawn quads) or
a threshold that routes most of the scene — and step 2's overlap work first,
since the composite lands on the same crowded core. Not queued now.

## Housekeeping (done 2026-12-18)

- Reverted build pushed to `/3ds/star3d.3dsx` (size-verified); env.txt
  cleaned (`S3D_FAR2=2000` removed; it persisted across restarts). The
  console boots the normal build next time the game launches.
- `S3D_DBG_FAR2` (the committed measurement probe) stays — it is not part of
  the reverted feature.
- Working tree clean at c5590db (docs only on top of b57ed46).

## Test-loop reminder (README has the details)

- Build: `docker run --rm --network host --user "$(id -u):$(id -g)" -v "$PWD:/workspace" --entrypoint /bin/sh star3d-builder -c 'cd /workspace && make -C 3DS code NO_CIA=1 NO_GAMEDATA=1 -j$(nproc)'`
  -> `3DS/build/us_3ds/star3d.3dsx`.
- Push: game running -> `3DS/tools/push_3ds.sh 192.168.1.11 <3dsx> --restart`;
  game off -> FTP `curl --upload-file` to `ftp://192.168.1.11:5000/3ds/star3d.3dsx`
  (ftpd caches file contents; the user launches from Homebrew Launcher).
- Always `curl --noproxy '*'` for the net server; PUT uploads need
  `-X PUT -H 'Expect:'`.
- Bench: `spot load hub` -> `freeze 1` -> `bench 90 3 KEY V1 V2` -> read the
  `S3D_...=V round N:` lines from `GET /log`; `freeze 0` after.
- The user keeps their own object-distance settings; never regress perf
  defaults while testing.