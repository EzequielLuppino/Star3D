# PocketPort Anything — field notes for Star 3D

Source: https://github.com/Alexispher/pocketport-anything (Alexispher, MIT). Read 2026-12-18;
re-read 2026-12-20 at v0.6.0 (commit 3c76ef9), see section 6.
PPA is an AI-assisted framework for adapting games to Nintendo 3DS: investigation, route
planning, scoped translation, asset pipelines, performance tooling, and evidence-gated
validation. We are not running their CLI; what matters here is the methodology and the
hardware/perf guidance, checked against what we already measured on our New 3DS XL.

The repo is honest about its own limits: "anything" is the scope of *investigation*, not a
compatibility promise. Most of its tools are host-side analyzers over CSV telemetry; the
porting patterns are contracts to implement, not drop-in code.

## 1. What it confirms about our setup

- **VRAM is the shared 6 MiB budget** and textures, render targets and GPU surfaces compete
  for it (docs/HARDWARE.md). Matches our probe: 4044 KB free at hub boot, and every VRAM
  allocation has to fight the DLcache reserve and the screen copies.
- **Citro3d core texture helpers accept power-of-two dimensions, 8..1024** (HARDWARE.md,
  sourced from citro3d's own texture.c). This is the constraint that killed the FAR2 240x400
  target and forced the 256x512 + window fix — independently documented by PPA. Durable fact:
  any VRAM texture we allocate must be pow2; pad and sub-window (the gx_copy.c pattern).
- **Stereo multiplies rendering work; top screen is 400x240 per eye.** Same wall we hit:
  anything that halves per-eye work pays a fixed mono-composite cost on the CPU side.
- **Draw-call overhead, state changes, CPU geometry conversion, texture uploads, vertex
  transforms and alpha overdraw are the usual bottlenecks; profile on device.** That is
  exactly our situation (DRAWCALL_PLAN.md: the cost is CPU time per draw, not pixel work).
- **Test Old and New models separately; screen capture can influence performance.** We only
  have New 3DS XL; keep that scope explicit in any perf claims.

## 2. Perf guidance that maps onto our open problems

### 2.1 Adjacent draw coalescing (pp_perf.h/.c) — DIRECTLY relevant

PPA ships an order-preserving adjacent draw-range coalescer: merge runs of draws only when
the **complete state keys match**, ranges are contiguous, and an explicit merge-safe flag
is set. Never reorders; topology and state semantics must permit merging.

This is the "sharing a vertex buffer between DLs" idea from DRAWCALL_PLAN.md Phase 4, but
with a stricter contract: compare *full* state keys (matrix, TEV, texture, blend, cull),
not texture identity. Worth adopting the contract shape when we do DL sharing: the failure
mode PPA is guarding against is merging draws whose state diverges mid-run, which is
exactly the grass/fur case (they change texture/matrix/TEV every pass, so they would fail
the key check and stay unmerged — correct behavior).

### 2.2 Bounded prefetch planning — relevant to map loading

PPA's `pp_plan_stream`-style selection: required jobs (collision-critical, progression)
are scheduled first and must fit; optional jobs (decoration, far detail) fill the rest by
priority; if required bytes don't fit, no schedule is returned (fail closed). Priority =
smaller number first, ties keep input order. No I/O of its own — caller integrates with
the real SD reader and a loading gate.

Useful contract for our streaming/spot-load paths and any future world streaming: never
let optional prefetch steal bytes from required-to-play data, and gate progression until
collision-critical data is resident.

### 2.3 Frame-phase contract (PORT_ENGINEERING_PATTERNS.md §B)

Their per-frame phases: `input -> simulation -> visibility -> prepare -> streaming_apply
-> render_submit -> gpu_wait -> audio_housekeeping`. Rules that match our practice:

- Per-phase timings may overlap; **never sum them** into a frame estimate.
- Missing measurements stay missing — never invent numbers.
- A stable average FPS with violent loading hitches is a *failed* streaming test: track
  p50/p95/p99/worst and long stalls, not the flattering mean. (Our bench already reports
  frame/gpu/scene per round; the percentile discipline is the takeaway.)
- Failure budgeting scenarios: quiet area, dense geometry, particle-heavy encounter,
  traversal, menu UI, save/load, map transition. Our hub spot + freeze + bench covers the
  static case; a traversal/multi-spot round would catch hitches the frozen hub hides.

### 2.4 Memory ownership rules (§B)

Every resource pool needs: strict cap, owner, eviction protocol, refcount or generation
token, OOM behavior, shutdown path. Distinguish heap / linear / VRAM explicitly. Don't
infer usable RAM from the console model — measure the grant.

Two of our live issues are ownership problems in their vocabulary:

- **Bug 6 (SOAK_PLAN.md)**: dlcache slots run out over a long session (1024/1024 pinned,
  `full` climbs to ~283k/frame, FPS follows). That is a cache-eviction/ownership defect:
  entries stay valid/pinned instead of being recycled. PPA's rule — eviction protocol plus
  generation token per pool — is the shape of fix: map generations should invalidate old
  slots on map change, and the cap should force recycling, not degrade to uncached draws.
- **DLcache-vs-VRAM question (MULTICORE_PLAN.md "Next")**: cached lists in VRAM competing
  with screen-copy textures for the 6 MiB is the "texture payload budget" problem. PPA's
  texture-budget planner estimates payload with pow2 padding and required-first selection —
  the same arithmetic we did for the FAR2 target. The open S3D_DL_VRAM experiment is
  exactly "required textures must fit first, then optional residency".

### 2.5 Visibility and LOD (§C)

Conservative AABB visibility: touching objects stay visible; invalid planes/bounds return
"visible" (fail open toward rendering). Presentation-only — never skip collision/AI/sim.
Their double-precision reference test comes with a warning: **measure CPU cost before
adopting it in hot loops.** Our per-block AABB culling already exists; PPA adds nothing we
lack, but the fail-open contract is worth copying wherever we add culling (e.g. per-model
parts, if DRAWCALL_PLAN Phase 0 ever justifies it).

LOD guidance that matches ours: distance thresholds with **hysteresis** to avoid flicker,
presentation-only animation LOD, and pop-in diagnostics (visible-but-not-resident count,
first-visible-to-ready latency). If we ever stream map cells, log "visible but not
resident" per frame — it's the metric that separates a residency problem from a view-
distance problem.

### 2.6 Session diagnostics (perf-session)

Their progressive-slowdown triggers: monotonic p95 rise ≥20% and ≥5 ms across retry cycles,
or free-memory median decline ≥10% and ≥256 KB. Bug 6 is a progressive slowdown, so if we
ever instrument long sessions with telemetry export, these thresholds (and the audit
list — textures, audio buffers, scene objects, threads, caches across retries) are a
reasonable checklist for the dlcache leak.

## 3. Process ideas worth borrowing

- **Evidence ladder**: identified → analyzed → host-built → console-built → emulator-booted
  → interactive → hardware-validated → full-game-validated. Never infer a higher state from
  a lower one. Our build-id + log + bench discipline already lives at "hardware-validated"
  for the scenes we test; the useful import is keeping *negative* evidence (failed A/Bs,
  reverted features) as first-class records — which is how the FAR2 result should be filed:
  mechanism works, visually fine, net +2.7 ms frame at threshold 2000, reverted. Not "didn't
  work" — "measured, not worth it at this threshold".
- **Failure-response decision table (§F)**: "GPU time too high → profile passes/state
  changes → LOD, PVS, batching, baked effects"; "CPU time too high → profile hotspots →
  precompute, schedule, reduce hot-path allocations". Our data says CPU (render thread) is
  the wall, so their table points the same way we already were: state setup and draw
  submission cost reduction, not more GPU-side tricks.
- **Never optimize by dropping simulation ticks, changing collision, skipping required
  events.** All our quality levers (S3D_OBJ_DIST, LOD, fur/grass budgets) are explicitly
  presentation-only and user-controlled — consistent with this rule; keep it that way.
- **Their F-Zero X postmortem is the closest published analogue to our render-thread
  problem**: "CPU display-list interpretation as an early bottleneck even when GPU idle".
  G-Diffuser's fix was separating interpreter cost from GPU time — same lesson as our
  rt.replay breakdown (state setup ~7.4 ms + draw submission ~8.3 ms vs GPU 40 ms).
  When we move render-thread work to core 0, cite this precedent: the win comes from
  overlapping CPU submission with GPU work, not from doing GPU work cheaper.

## 4. What PPA does NOT give us

- No universal binary translator or ISA recompiler (their lifters are scoped subsets;
  irrelevant — we have full source adaptation already).
- No audio subsystem, no texture encoder, no real streaming runtime — contracts only.
- No measured per-game speedups from their own tools; the fixture 3dsx has never run on
  hardware. Treat every number in their docs as a hypothesis, same as we treat ours.
- Their AAA research targets (GTA, Skyrim, etc.) are not our problem space; Star 3D is a
  source-adapted native port, which PPA classifies as the "native source port" route —
  the strongest route, and the one we're on.

## 5. Actionable shortlist (fold into existing plans, not new work)

1. DRAWCALL_PLAN Phase 4 (shared vertex buffers between DLs): adopt the coalescer
   contract — full state key equality, contiguous ranges, explicit merge-safe flag,
   no reordering. Grass/fur naturally fail the key check and stay unmerged.
2. MULTICORE_PLAN "Next" (core-0 offload): keep the F-Zero X precedent in mind; the goal
   is CPU/GPU overlap, not cheaper GPU work.
3. SOAK_PLAN (bug 6): frame the dlcache exhaustion as an eviction/generation-token
   defect; map generations must invalidate slots, cap must force recycling.
4. S3D_DL_VRAM question: use required-first texture budgeting arithmetic (pow2-padded
   payloads) before spending hardware time on it.
5. Bench discipline: when we add multi-spot or traversal benches, report p95/p99/worst
   alongside the mean, and log visible-but-not-resident if any streaming lands.

## 6. v0.6.0 update (re-read 2026-12-20, commit 3c76ef9)

v0.6.0 ("Native Function Pipeline", 2026-12-19) adds runtime and graphics helpers plus
ARM64/x86-64/MIPS function lifters. Its own status is still `UNVERIFIED_ON_HW`: the
fixtures run in Azahar and CI, never on a console. We stay ahead on hardware evidence, so
the value is again in contracts, not code.

### 6.1 Worth using

- **Generational slot pools (runtime/core/pp_arena.c).** A handle is {index, generation};
  `get` on a stale handle returns NULL, release bumps nothing until the next acquire, and
  acquire scans free slots round-robin from a cursor. This is the concrete shape for the
  bug 6 fix (dlcache 1024/1024 pinned, SOAK_PLAN.md): give each cache slot a generation,
  bump it on eviction and on map change, and a stale lookup becomes a miss instead of a
  pin. Arena mark/rewind is generation-checked the same way.
- **Scene gate (runtime/core/pp_scene_gate.c, docs/SCENE_INTEGRITY.md).** One bit per
  required resource group (collision, world, events...), completions carry the epoch they
  were queued under, stale completions are ignored, a failed group blocks commit until a
  new generation, and commit happens only at a frame boundary once the old consumers are
  fenced. No allocation, I/O or locking of its own. Only relevant if we ever stream map
  cells or load asynchronously; then: collision first, cosmetics deferred, never publish
  staged data before commit.
- **Pack audit.** The engine owns a contract (required asset IDs, format, version, magic);
  the packer writes a manifest (size + sha256 per asset) after conversion; mismatch is an
  on-screen actionable error, not a log line. Our gamedata check (main.c, DATA_VERSION)
  only logs "game data is OLDER than this build" with LOG_ERROR. A player with stale
  gamedata never sees it: a candidate for a visible boot-time message.
- **Event-trace comparison (`scene-compare`).** Ordered event traces (audio actually
  started, door unlocked, animation finished) from a reference and a candidate run with the
  same inputs; flags missing / extra / mistimed / reordered / changed events. An idea for
  catching missing-cue regressions against Dolphin; host tooling only.
- **Telemetry ring (runtime/core/pp_telemetry.c).** Fixed caller-owned ring with a
  presence mask: a missing metric exports blank, never 0. C3D_FrameSync waits are `wait`,
  not GPU time; GPU time only from C3D_GetDrawingTime aligned to its frame; never insert a
  sync just to measure. Matches our bench discipline; the blank-not-zero rule is the import.

### 6.2 Already covered by us (do not re-adopt)

- **Core 1 worker (runtime/3ds/pp_worker.c).** One joinable job, requests 1-30% via
  APT_SetAppCpuTimeLimit and restores the previous limit on join. Unmeasured. We measured
  that any share slows GSP/DSP/FS on core 1 (hub 57.3 / 60.0 / 74.0 ms at 0 / 30 / 80%,
  MULTICORE_PLAN.md), so S3D_CORE1 is off by default (port/worker.c). The one idea to keep:
  hold the quota only while a job is in flight, restore it when idle.
- **Mesh LOD (scripts/meshopt_ppmg.cpp, meshoptimizer v0.25).** Attribute-aware, locks
  borders and attribute seams, keeps original collision. tools/native/meshsimp.c already
  locks seams and open edges and reduces an asset's lists together.
- **Ordered material batching, linear vertex pool, RGBA8 Morton packing, pow2 8..1024
  textures.** Basic; we have all of it (gx_dlcache, gx_tex).
- **ISA lifters.** Irrelevant to a source port.

### 6.3 Shortlist additions

6. Bug 6: implement slot generations in the dlcache (6.1), bump on map change.
7. Show a stale-gamedata warning on screen, not just in the log.
8. If Core 1 is ever re-enabled for jobs: grant the quota per job, restore when idle.

### 6.4 Implementation status (2026-12-20, build 51C2AB2B)

- **Done: heap page generations for the dlcache trust check (6.1, shortlist 6).** The
  dlcache already evicts LRU slots (SOAK_PLAN P1), so the generation idea went where the
  remaining stale-key risk is: S3D_DL_TRUST skips the list/array content hashes for up to
  512 frames, so a list freed and reallocated at the same address could replay old
  geometry. mmFree (patches/main/mm.c.sed) now calls gx_dl_heap_freed, which bumps a
  generation per 4 KB page (8192-entry table); a trusted entry keeps trust only while the
  start pages of its list and arrays are unchanged. New counters: `dl.heap_frees`,
  `dl.trust_revoked`. Console run: frees only during loads (11, 49, 389 at the
  attract -> water spot change, 0 in steady play), `dl.trusted` unchanged (~192/frame
  attract, ~408/frame water spot), no revocation in that transition. So no cost
  measured; the protection itself has not fired yet.
- **Done: on-screen gamedata notice (6.1, shortlist 7).** main.c data_notice: missing
  data is fatal (START exits), data older than S3D_DATA_VERSION offers A = play anyway /
  START = exit. Uses the libctru console on the bottom screen before gx_init, then restores
  BGR8 double buffering and the stdout/stderr devoptabs. Verified on the console
  2026-12-20 (test build with DATA_VERSION=2): the notice shows, A starts the game and the
  bottom-screen HUD is fine afterwards.
- **Not done, on purpose:** scene gate (we have no async map streaming to gate),
  scene-compare (needs an event tracer on the Dolphin side too: its own project), telemetry
  ring (our bench and prof counters already take GPU time from C3D_GetDrawingTime; the
  blank-not-zero rule is a reporting habit, not code).
