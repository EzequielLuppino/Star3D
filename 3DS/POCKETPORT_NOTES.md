# PocketPort Anything — field notes for Star 3D

Source: https://github.com/Alexispher/pocketport-anything (Alexispher, MIT). Read 2026-12-18.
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