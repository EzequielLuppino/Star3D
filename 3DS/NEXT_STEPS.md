# Next steps (2026-12-18)

The current state, what is closed, and the order of the next experiments.
Baselines live in MULTICORE_PLAN.md; the testing loop is in README.md
("Testing on a console over the network"). This file is the short list.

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