# Star 3D

An unofficial port of a 2002 GameCube adventure game to the New Nintendo 3DS.
It is built on [foxhollow](https://github.com/JackPriceBurns/foxhollow), a
native PC port of the game, which is in turn built on a full decompilation
([SFA-Decomp](https://github.com/zcanann/SFA-Decomp)). The game code is
compiled as-is for the 3DS. A 3DS platform layer, the **Stellaris engine**,
replaces the PC graphics, audio, input, disc and save code (foxhollow's
own backend is Aurora). Star 3D is a foxhollow port made by Ezequiel.

**No game data is included.** You need your own legally dumped disc image of
the game: the PAL release, game ID **GSAP01, revision 1**. The image is only
read at build time. Its files are extracted and converted into a game data
file that the game loads from the SD card (`sdmc:/3ds/star3d/gamedata/`), so
the installable `.cia` and the `.3dsx` stay small: the data is put on the SD
card **once**, and later releases are small images installed over the old
ones (see [Updating](#updating)).

## Features

- Targets the New 3DS / New 2DS XL, with the 804 MHz clock and the L2 cache
  enabled. The original 3DS lacks the memory and speed.
- GameCube GX graphics rebuilt on the PICA200 GPU (citro3d): TEV combiners,
  fog, lighting, EFB copies, depth of field, fur and grass, water and heat
  warps. Display lists are cached and repacked.
- Stereo 3D that follows the 3D slider, with auto-convergence.
- 16:9 widescreen and a minimap HUD on the bottom screen.
- MusyX music and sound effects on the 3DS DSP. Samples are converted to
  DSP-ADPCM at build time.
- The attract movie plays with its audio.
- Saves go to the SD card, with GameCube memory-card semantics.
- Game assets (textures, audio, movie) are converted at build time into
  3DS-friendly formats.
- 3DS controls: the C-stick moves the camera, gyro aiming for the staff
  blasters, and the item menu on the touch screen (see [Controls](#controls)).
- Adaptive frame pacing, a crash handler, a watchdog and a detailed log.
- Runtime switches in `env.txt` turn features off without a rebuild.

## Getting the source

The game code and the decompilation are git submodules, so clone recursively:

```sh
git clone --recursive https://github.com/EzequielLuppino/Star3D/
```

If you already cloned without `--recursive`:

```sh
git submodule update --init --recursive
```

## Building

Copy your disc image (`.iso`, GSAP01 rev 1) into the repository root, next
to the `Dockerfile`. Any file name works, spaces included, but keep only one
`.iso` there. Names with `#` or `$` still need renaming (e.g.
`starfox-adventures.iso`).
Compressed images (RVZ, GCZ, WBFS, NKit...) must first be converted to a
plain ISO, for example with Dolphin (right-click the game > Convert File > ISO).

### Windows

- **Docker (recommended):** install
  [Docker Desktop](https://www.docker.com/products/docker-desktop/), then
  run `build.bat` (double-click it, or run it from a terminal). It shows a
  menu: game data, `.3dsx`, `.cia`, everything, clean. Nothing else is
  needed.
- **Native devkitPro:** install [devkitPro](https://devkitpro.org/wiki/Getting_Started)
  to `C:\devkitPro` with the 3DS packages (`3ds-dev`, `3ds-zlib`). Also install
  Python 3 with Pillow (`pip install pillow`). Then, from the devkitPro
  MSYS2 shell (or Git Bash):

  ```sh
  bash 3DS/run_test.sh
  ```

  To build the `.cia` natively, put `makerom` from
  [Project_CTR](https://github.com/3DSGuy/Project_CTR) on your `PATH`.

### Linux (and macOS)

- **Docker (recommended):** install Docker Engine (or Docker Desktop), then
  run `./build.sh` (double-click it in the file manager, or run it from a
  terminal). It shows a menu: game data, `.3dsx`, `.cia`, everything, clean
  (`./build.sh help` lists every make target).
- **Native devkitPro:** install devkitPro pacman, then:

  ```sh
  sudo dkp-pacman -S 3ds-dev 3ds-zlib
  export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM
  make -C 3DS -j$(nproc) PYTHON=python3
  ```

  This needs Python 3 with Pillow (`python3-pil` or `pip install pillow`).
  For the `.cia`, put `makerom` on your `PATH`.

The first build takes a few minutes, most of it extracting and converting the
game data. Later builds only recompile what changed. The Docker image is
pinned by digest, so builds are reproducible.

### Targets and options

`make TARGET` natively. With Docker, `build.bat` / `./build.sh` show a menu
when run without arguments, and pass any argument through to make (e.g.
`./build.sh help` lists everything):

| Target | Output |
| --- | --- |
| `all` (default) | the release set: code-only `out/star3d.3dsx` + `out/star3d.cia` + `out/star3d-gamedata.zip` (needs the ISO) |
| `code`, `3dsx` | the code-only `.3dsx` (no ISO needed) |
| `cia` | the code-only `.cia` (with the ISO it gets the Arwing banner; without it the flat committed banner) |
| `gamedata` | `out/star3d-gamedata.zip`, the game data for the SD card |
| `sd-romfs` | `out/star3d-romfs.bin`, the unpacked data file |
| `romfs` | only extract and convert the game data, no code images |
| `mesh-check` | compare the reduced models against the disc |
| `clean` | remove build outputs |

Variables: `NO_CIA=1` skips the `.cia`, `NO_GAMEDATA=1` skips the data zip
(quick test builds: `make -C 3DS code NO_CIA=1 NO_GAMEDATA=1`, or
`docker run --rm -e NO_CIA=1 -e NO_GAMEDATA=1 -v "<repo>:/workspace"
star3d-builder`). `DATA_VERSION=N` is the game data version, see
[RELEASING.md](RELEASING.md).

### Automatic builds and Universal-Updater

GitHub Actions builds the code images on every push to `main` and, on `v*`
tags, creates a GitHub release with `star3d.3dsx`, `star3d.cia` and
`star3d.elf` automatically. CI has no disc image, so those `.cia`s carry the
flat committed banner (no Arwing); local builds with the ISO still make the
3D Arwing banner. The game data zip is built locally and attached to the
release by hand. Details: [RELEASING.md](RELEASING.md).

The project is prepared for
[Universal-Updater](https://github.com/Universal-Team/Universal-Updater) in
two ways: a custom UniStore hosted in this repository
(`dist/unistore/star3d.unistore`, added by scanning the QR above), and the
default-store entry in `dist/universal-db/` (pending review, see its README).
Both install the code only — the game data still comes from the player's own
disc. A browser converter for the game data (like the Simpsons Hit & Run 3DS
builder) is planned but not built yet, see `3DS/WEB_CONVERTER_PLAN.md`.

For a profiling build, add `PROFILE=1` (for example `./build.sh PROFILE=1`).
It writes a per-zone timing breakdown of the graphics code and selected game
functions to `sdmc:/3ds/star3d/Star3D.log`. The timers slow the game down, so use a normal
build for real frame rates. Switching `PROFILE` rebuilds the affected files
automatically.

**On-console A/B runs.** `S3D_RT_DELTA_AB=1` (or any of the other `S3D_*_AB`
switches in `env.txt`) cycles the setting's values automatically once the
game loads map `S3D_AB_MAP` (default 7, the hub; `-1` = start at boot). Each
phase lasts 300 frames by default. To switch by wall-clock time instead, add
`S3D_AB_SECONDS=30`: each phase then lasts 30 seconds, so a one-minute run
standing still at the same spot covers both values. The log gets one line per
phase (tag `deltaab` and friends) with the average frame, GPU and scene times
per value.

**Polygon reduction (on by default).** While the game data is extracted, the
build simplifies every model and map block (`3DS/tools/mesh_reduce.py` with
the C simplifier `3DS/tools/native/meshsimp.c`, both run inside the Docker
image). Each display list is rewritten in place with fewer triangles, and the
results are cached like the converted textures. Options, passed like any other
make variable (`build.bat POLY_REDUCE=0`, `./build.sh POLY_REDUCE=30`, or
`docker run -e POLY_REDUCE=0 ...`):
- `POLY_REDUCE`: percent of triangles to remove (default 50; 0 = off, the
  game's full polygon models). In the hub on hardware the GPU needs about
  39 ms per frame at 50 against about 47 ms with full polygons.
- `POLY_MAX_ERROR`: largest allowed change of shape, as a fraction of the
  model's size (default 0.05). A list stops reducing there, so the real
  reduction is lower than the target: about 38% over the whole disc at the
  defaults. Edges that touch the next map block, texture seams and
  bone boundaries are protected to avoid cracks.
- `TEX_SCALE`: texture downscale factor, a power of two (default 1 = every
  texture at half resolution, 0 = full resolution, 2 = quarter). The build
  resamples each texture with a 2x2 box filter in linear light and the mip
  chains start at the reduced size. The game's headers keep the original
  sizes, so its logic is unaffected; the renderer uses the reduced ones.
  The top screen is 240p, where the map textures' full mip 0 is rarely
  resolved, so the look stays close while texture traffic drops to a
  quarter. UI and font textures get softer; set `TEX_SCALE=0` for the
  crispest picture.

Changing either option re-extracts the game data on the next build. The log
shows the options of the game data in use (`game data: ...` near the top).
`build.bat mesh-check` / `./build.sh mesh-check` checks the reduced files
against the disc (only display lists changed, every asset still present).

- `VIDEO_SCALE`: the attract movie's frames are stored at half resolution by
  default (256x128 ETC1 instead of 512x256, a quarter of the bytes: the .v3d
  shrinks from ~118 MB to ~29 MB; the top screen is 240p, well below the full
  size). `VIDEO_SCALE=0` keeps the full 512x256 frames.

### Output

- Docker: `out/star3d.3dsx` and `out/star3d.cia` (both code only, a few MB),
  `out/star3d-gamedata.zip` (the game data, ~730 MB) and `out/star3d.elf`
  (symbols, for the crash addresses in the log).
- Native: `3DS/build/us_3ds/star3d.3dsx` (and `.cia` / `.elf`); the data zip
  lands in `out/` as well.

The `.3dsx` and `.cia` contain only the code: the data is unpacked from
`star3d-gamedata.zip` to the SD card once (see
[Installing](#installing)).

For quick test builds, skip the `.cia` and the data zip (packing takes a
while): `NO_CIA=1 NO_GAMEDATA=1` on the make command line natively, or
`docker run --rm -e NO_CIA=1 -e NO_GAMEDATA=1 -v "<repo>:/workspace"
star3d-builder` with Docker.

The `.cia` has a 3D HOME Menu banner: the game's textured Arwing model in
front of a starfield and the title, built from your disc at build time
(`3DS/tools/make_banner.py`, `3DS/tools/banner_cgfx.py`). If it misbehaves,
`BANNER_3D=0` (Docker: `docker run -e BANNER_3D=0 ...`) gives a flat picture
banner instead.

## Installing

The code images are on the
[latest release](https://github.com/EzequielLuppino/Star3D/releases/latest).
Two ways to install the `.cia`, straight from the console:

| **FBI**: Remote Install → Scan QR Code | <img src="dist/qr/fbi-install-qr.png" width="160"> |
| **Universal-Updater**: Settings → Select UniStore → + → scan this | <img src="dist/qr/universal-updater-qr.png" width="160"> |

Or by hand:

- **Game data (once per SD card):** extract `star3d-gamedata.zip` to the SD
  card's **root**. It unpacks to `sdmc:/3ds/star3d/gamedata/romfs.bin`. Do
  this before the first start; later releases reuse it (see
  [Updating](#updating)).
- **.3dsx:** copy `star3d.3dsx` to `/3ds/` on the SD card and start it from
  the Homebrew Launcher.
- **.cia:** install `star3d.cia` with [FBI](https://github.com/Steveice10/FBI)
  (or another title manager). It then appears on the HOME Menu.
- **Azahar emulator:** File > Load File, pick `star3d.3dsx`, and select the
  New 3DS model in the settings. Put the `gamedata` folder on the emulated SD
  card the same way as on real hardware.

Sound needs the DSP firmware at `sdmc:/3ds/dspfirm.cdc`. Dump it from your
console with DSP1. Without it the game runs silently.

## Updating

The code and the game data are released separately, so updates work like
this:

- **New build, same data (the usual case):** install the new `star3d.cia`
  over the old one with FBI, or replace `star3d.3dsx`. Saves and the
  `gamedata` folder are untouched.
- **The data changed too:** the release notes say so. Extract the new
  `star3d-gamedata.zip` to the SD root, replacing `gamedata/romfs.bin`.
  If a build ever runs with older data, the log says
  `game data is OLDER than this build (data N, build M)`
  (the log keeps errors even with logging off).

## Testing on a console over the network

No regular build embeds the game data any more, so test builds already
transfer only the code image (3.4 MB) over 3dslink instead of the whole data
blob (~730 MB):

1. Put the data on the SD once: extract the release `star3d-gamedata.zip` to
   the SD root, or build the data file yourself (`make -C 3DS sd-romfs`,
   needs the ISO → `out/star3d-romfs.bin`) and push it to
   `sdmc:/3ds/star3d/gamedata/romfs.bin` (e.g. with ftpd over FTP).
2. Build the code-only image: `make -C 3DS code` → `out/star3d.3dsx`.
3. On the console, open the Homebrew Launcher and press Y ("Waiting for
   3dslink...").
4. Send it: `3dslink -a <console-ip> out/star3d.3dsx` (in the Docker image:
   `docker run --rm --network=host -v "$PWD:/workspace" star3d-builder
   3dslink -a <ip> /workspace/out/star3d.3dsx`).
5. The log lands at `sdmc:/3ds/star3d/Star3D.log`; fetch it over FTP. Remote
   commands in `sdmc:/3ds/star3d/cmd.txt` (port/remote_3ds.c: `set`, `warp`,
   `warpmap`, `mark` — `mark` also writes a render capture folder) can be
   staged over FTP before launching.

### In-game network server (S3D_NET_SERVER)

Instead of switching between ftpd and the game, the game itself can serve the
test files over HTTP. `S3D_NET_SERVER=1` in `env.txt` (port `S3D_NET_PORT`,
default 8080) starts a tiny server on core 3 (port/netsrv_3ds.c):

- `GET /log` — the log (flushed first), `/log.1` (the rotated earlier part),
  `/log.prev` (the previous boot's log), `/env.txt`, `/settings.txt`,
  `/cmd.txt`, `/captures`, `/captures/<dir>`, `/captures/<dir>/<file>`,
  `/screenshots` (the 12 newest Home-menu screenshots in `sdmc:/luma/screenshots`),
  `/screenshots/<file>`
- `PUT /cmd.txt`, `/env.txt`, `/settings.txt` — write a file (a cmd.txt PUT
  is picked up immediately)
- `PUT /app.3dsx` — a new code image. It replaces
  `sdmc:/3ds/star3d/star3d.3dsx` if there is one, else it is written to
  `sdmc:/3ds/star3d.3dsx`; the Homebrew Launcher can also start it directly
- `PUT /romfs.bin` — new game data, written to
  `sdmc:/3ds/star3d/gamedata/romfs.bin` (big upload, only when assets change)
- `GET /restart` — relaunch the app with the `PUT /app.3dsx` build through
  Rosalina's hb:ldr service (the mechanism hbmenu itself uses), so a full
  update cycle is hands-off: upload the new build, restart, and the game
  comes back running the new code with the same env.txt. The exit path calls
  socExit() so the listening socket is released and the fresh boot's bind()
  succeeds immediately (bind also retries indefinitely if a port lingers).
  Without a build at that path the game just exits.

`3DS/tools/push_3ds.sh <console-ip> out/star3d.3dsx --restart` does the whole
cycle: it uploads, checks the game's log that the file arrived, restarts and
waits until a different build id is running. Without `--restart` it only
uploads. Do not push while a save state is being written (about 20 s). With
plain `curl`, builds before 2026-12-10 need `-H 'Expect:'` for uploads over 1 MB.

Leaving the game used to crash the HOME Menu now and then, with `/restart` as
well as START+SELECT. Fixed on 2026-12-10 (3DS/OPEN_BUGS.md bug 20).

#### Repeatable measurements

Remote commands (`PUT /cmd.txt`, port/bench_3ds.c) that take the player and the
camera out of a comparison:

- `spot save NAME` / `spot load NAME` — map, player, camera and time of day, in
  `sdmc:/3ds/star3d/spots/`; works across builds and from the title screen.
  After a load the scene is frozen
- `freeze 1` / `freeze 0` — stop / resume game time
- `bench FRAMES ROUNDS KEY V1 [V2 ...]` — cycle a live setting and log frame and
  GPU time per value (`bench` lines, also with Logging off); KEY `-` changes
  nothing and shows the noise. Compare only lines with the same draw count
- `census` — every kind of object near the draw distance test
- `verbose 1` / `verbose 0` — full log for this run only

A frozen scene runs less game code, so check the final frame rate with
`freeze 0`. Example: `spot load hub`, then `bench 90 3 S3D_DL_VRAM 1 0`
(textures in VRAM: `bench 90 4 S3D_TEX_VRAM 0 1`; 4-bit textures in VRAM
too: `bench 90 4 S3D_TEX_VRAM_4BIT 0 1`; mipmaps: `bench 90 4 S3D_TEX_MIPS 0 1`;
shadows: `bench 90 3 S3D_SHADOW_MODE 0 1 2`).

Console gotchas (both cost debugging time):

- hbmenu shows a `/3ds/star3d/` **folder** as its own entry. Keep exactly one
  `star3d.3dsx` at `/3ds/` root and no `.3dsx` inside the data folder
  (`/3ds/star3d/` holds `env.txt`, the saves and `gamedata/`), or the
  wrong (old) build gets launched from the folder entry.
- The ftpd app can serve cached file contents: after an FTP upload, the
  download-back may show the new bytes while the real SD still holds the old
  ones until ftpd exits. Verify critical uploads by mounting the SD on a PC,
  or prefer the in-game server / direct SD writes.

Everything the server exposes is off by default; only the env entries above
turn it on, so normal builds do not run it.

## Controls

| 3DS | Game |
| --- | --- |
| Circle Pad | Move |
| C-stick | Turn the camera around Fox (up/down raises or lowers it) |
| A, B, X, Y, L, R, START | The same GameCube buttons |
| ZR | Z (first person) |
| L | Also puts the camera back behind Fox |
| Gyro (turn/tilt the console) | Aim while the staff blaster is drawn |
| Touch screen, Map tab | The item ring (the old C-stick menu) |

The C-stick menu's ring (red items, yellow staff powers, blue Tricky
commands) is shown on the bottom screen next to the map all the time. Its
touch controls are:

- **Tap** the ring to open the menu.
- **Flick left/right** to turn to the next colour.
- **Flick up/down** to pick the previous or next item.
- **Tap twice** to use the item (A still works too).

A flick or double tap while the menu is closed opens it first. B closes the
menu, but the ring stays on screen.

When aiming the Fire Blaster (or another staff blaster), the aim stays where
you leave it instead of springing back to the centre. Move it with the Circle
Pad or by turning the console; pushing past the edge of the screen turns Fox.
In menus, first person (C-stick zooms), the world map and the title screen,
the C-stick works like the GameCube one.

Switches for `env.txt`: `S3D_CSTICK_CAMERA=0` (C-stick back to the original
menu), `S3D_GYRO_AIM=0`, `S3D_GYRO_SENS=100` (percent), `S3D_GYRO_INVERT_X=1`,
`S3D_GYRO_INVERT_Y=1`, `S3D_CAM_SPEED=150` (degrees per second),
`S3D_CAM_INVERT_X=1`, `S3D_CAM_INVERT_Y=1`, `S3D_AIM_HOLD=0` (the game's
spring-back aim), `S3D_CMENU_BOTTOM=0` (the ring back on the top screen),
`S3D_DEADZONE_PCT=15` (both sticks' dead zone, percent of the throw).
Details are in `3DS/CONTROLS.md`.

## Settings menu

The Settings tab on the touch screen lists the everyday options. The
defaults are: 30 FPS cap off, adaptive frame pacing on, shadows High (the
GameCube's projected shadows), fog on, fur in cutscenes, grass quality high,
object distance Low, depth of field on, gyro aiming on, C-stick camera on,
stick dead zone 15% (both sticks at once, 0% = none, 100% = the whole
throw) and logging off. The 3D options are "3D: faster (fewer effects)" on
(half the fur layers and no blur while the 3D slider is up), "3D: depth
follows Fox" off (the screen depth stays at the set distance), "3D: strength"
Strong (30), "3D: screen depth" Close (60) and "3D: close-up limit" Safe
(foreground pops out as far as the background recedes).
"Grass quality" (`S3D_GRASS_QUALITY`) is High (the default: the fern trees,
grass clumps and flowers all render), Low (trees only: the grass clumps and
flowers are hidden) or Off (no plants at all, the fruit hanging on the trees
goes with them). The grass blade passes of the
original game have no visual impact on the 3DS and are always skipped
(`S3D_GRASS_BUDGET` default 0; env.txt can still set it). "Object distance"
(`S3D_LOD`, independent of Grass quality) is High (the game's full draw
ranges), Mid (half) or Low (30%): farther objects are not drawn. Shadows
(`S3D_SHADOW_MODE`) is High (the GameCube's projected shadows and the
per-caster render-to-texture passes, the default), Low (flat
terrain-hugging decals: one cheap quad per object) or Off. With the 3D slider
up, shadows drop to Low (`S3D_STEREO_SHADOWS`, default 1; 2 keeps High, 0 is
the old Off), never above the 2D setting. The decals follow the LOD
settings (only rendered objects cast them, fading with their renderAlpha);
env.txt can still set the old `S3D_SHADOWS`/`S3D_SHADOW_DECALS` switches,
which apply while the mode is unset.

The renderer and debug options are hidden and keep their defaults: render
thread on core 2, state deltas on, far animation LOD strong, back-face culling
on, per-pixel lighting on, fur shading/wind/layer budget on, water ripples and
caustics on, heat haze on, texture LOD 0, texture resolution Full, lean
shaders "fast math" and the debug mip level off. `S3D_MENU_ADVANCED=1` in
`env.txt` lists them again.

Mipmapping is on (`S3D_TEX_MIPS`, default 1), but only down to the
half-size level (`S3D_TEX_MIP_MAX`, default 1; -1 = every level). The
smaller levels are where thin details smeared into their surroundings in
the past, for example dark triangles on Ice Mountain's snowy rocks that
moved with the camera. Capped this way it saves 1-1.5 ms a frame in 3D at
the hub. `S3D_TEX_MIPS=0` in `env.txt` draws every texture from its
full-size image again. "Texture resolution" and "Texture blur" work on the
mip levels and stay hidden.
`S3D_RT_DELTA=0` switches the state deltas off (the old per-setter recording),
and `S3D_RT_DELTA=2` in a PROFILE build records every setter as well and
checks each delta against the replayed state, logging any mismatch.

The 3D comfort settings are in the Settings tab too: "3D: strength"
(`S3D_STEREO_SEP_X1000`, default 30 = the parallax at infinity in clip units
x1000 at the full slider), "3D: screen depth" (`S3D_STEREO_CONV`, default 60
world units = the distance with zero parallax, the starting value while
"3D: depth follows Fox" is on) and "3D: close-up limit" (`S3D_STEREO_CLAMP`,
default Safe). The close-up limit caps how far objects between the camera and
the screen plane may pop out: Safe = as much as the background recedes,
Extra = 1.5x, Gentle = half, Flat = nothing pops out, No limit = the old
behaviour. Without it, anything close to the camera (menus, close-ups) gets
extreme crossed parallax in 3D. Details: `3DS/STEREO_PLAN.md`.

Changes are kept in `settings.txt`. A `settings.txt` from a build before
these defaults is ignored once. For bug reports, turn Logging on (or put
`S3D_LOG_VERBOSE=1` in `env.txt`): with it off, only warnings and errors are
logged after the first frame.

## Cheats

The Cheats tab (in the touch-screen Settings) has On/Off rows: Infinite
health, Infinite magic, Max scarabs, One-hit kill, Giant Fox, Tiny Fox and
Moon jump (hold L). It also has two one-tap actions: "Heal now" and "Win Ice
Mountain race".

"Win Ice Mountain race" wins the SnowBike race on Ice Mountain against the
two SnowClaw riders. Get on the bike so the race is running, then tap the
row. The race ends as a first place, and the game moves on as if you
crossed the finish line first. Outside the race, the row shows "Not in the
Ice Mountain race" and does nothing.

How it works (`3DS/port/savestate_3ds.c`): the map's own controller,
IMIceMountain (`foxhollow/game/src/dlls/objects/361_IMIceMounta`), picks win
or lose from the player's race position when the race ends. The cheat puts
the two rival bikes last in the ranking and gives the player first place.
It then ends the race and plays the end-of-race scene. Once the game counts
the win, the cheat takes Fox off the bike the game's own way. Until you
leave the map, it keeps him off any snow bike. Riding a bike after the race
would crash the game once the bike is removed. So after using the cheat,
the bike can't be ridden again until you leave Ice Mountain and come back.

## Languages

The game text can be English, French, German, Italian or Spanish, as on the
PAL GameCube release. On the title screen, open the fourth entry (the one
with Subtitles): the five languages are listed under Subtitles. Pick one with
A and the menus change at once.

- A new save starts in the 3DS system language (any other system language
  gives English). Saves from older builds of the port start in English.
- The language is kept in the save's options, like Subtitles, so it is
  written to the card with the next save (or when the title screen creates
  the save file).
- Saves imported from a PAL GameCube card keep their language.
- `FOXHOLLOW_LANGUAGE=en|fr|de|it|es` in `env.txt` forces a language at boot
  and the save's language is then ignored (the menu still changes it until
  the next start).
- Voices stay English (the PAL disc has only English speech).
- The dino language cheat has no On/Off row in this menu, as in the PAL game.

How it works (the build compiles the US code against the PAL disc, so the
US code had no language switch): `3DS/patches/dlls/engine/55/55.c.sed` puts
the PAL panel and its selection handler in the options screen,
`3DS/patches/main/textrender_run.c.sed` adds `gameTextSetLanguage` (the PAL
one without the disc-error messages) and the save language helpers,
`3DS/patches/dlls/engine/21/21.c.sed` applies the saved language when the
options load, `3DS/patches/dlls/engine/23/23.c.sed` sets a new save's
default, `3DS/patches/include/main/dll/savedata_struct.h.sed` names the
options byte (`languageIndex`, the US layout's `pad01`), and `OSGetLanguage`
(`3DS/port/os_3ds.c`) reads the 3DS system language.

## Files on the SD card

| Path | Contents |
| --- | --- |
| `sdmc:/3ds/star3d/gamedata/romfs.bin` | Game data, from `star3d-gamedata.zip` extracted to the SD root |
| `sdmc:/3ds/star3d/card/` | Saves (`Star 3D.bin`, `Star 3D.stat`) |
| `sdmc:/3ds/star3d/env.txt` | Optional runtime switches, one `NAME=value` per line |
| `sdmc:/3ds/star3d/settings.txt` | Touch screen settings (`env.txt` wins over it) |
| `sdmc:/3ds/star3d/Star3D.log` | Log of the last run: errors, crash reports, system info, timings |
| `sdmc:/3ds/star3d/Star3D.prev.log` | Log of the run before that |

The switches use the `S3D_` prefix, for example `S3D_STEREO=0` (no stereo 3D),
`S3D_WIDESCREEN=0` (4:3) or `S3D_BOTTOM_HUD=0`. The log lists every switch
the game queried. See `3DS/port/config.h` and `3DS/GRAPHICS_PLAN.md` for the
full list. Press START+SELECT to quit.

Data from older builds (`sdmc:/3ds/sfa_port/`) is moved to the new folder
automatically on the first start.

## Making a release

Pushing a `v*` tag makes GitHub Actions build `out/star3d.3dsx`,
`out/star3d.cia` and `out/star3d.elf` and create the GitHub release; the game
data zip (built locally with Docker: `./build.sh gamedata`) is attached to it
by hand. Fully local releases still work (`./build.sh`), e.g. to include the
Arwing banner in the `.cia`. The whole workflow — tagging, when to bump
`DATA_VERSION`, what players do — is in
[RELEASING.md](RELEASING.md).

## Repository layout

- `3DS/`: the port, made up of the Makefile, the Stellaris engine (the 3DS
  platform layer: `port/`, `gx/`, `os/`), build-time patches to the game code (`patches/`)
  and tools (`tools/`).
- `foxhollow/`: submodule with the game code. It is never modified; fixes
  are applied at build time from `3DS/patches/`.
- `SFA-Decomp/`: submodule with the decompilation, used for reference and by
  `3DS/tools/probe_layout.sh`.
- `RELEASING.md`: how the decoupled releases are put together and shipped.

## Credits

- [foxhollow](https://github.com/JackPriceBurns/foxhollow) by JackPriceBurns:
  the native port this project builds on (CC0).
- [aurora](https://github.com/encounter/aurora) by encounter (Luke Street),
  as vendored in foxhollow by JackPriceBurns (MIT). The THP decoder and the
  matrix library are used.
- [borealis](https://github.com/encounter/borealis) by encounter, part of
  foxhollow's tree (MIT).
- [SFA-Decomp](https://github.com/zcanann/SFA-Decomp) by zcanann and its
  contributors: the decompilation (CC0).
- MusyX runtime as included in foxhollow (MIT, Axiomatic Data Laboratories).
- [devkitPro](https://devkitpro.org/): devkitARM,
  [libctru](https://github.com/devkitPro/libctru) and
  [citro3d](https://github.com/devkitPro/citro3d).
- [makerom / Project_CTR](https://github.com/3DSGuy/Project_CTR): CIA packaging.
- [zlib](https://zlib.net/) and [Pillow](https://python-pillow.org/).
- [CitroGX](https://github.com/EstebanPdN/CitroGX) by EstebanPdN (MIT): its
  developer manual gave the four-lights-per-register vertex lighting, the
  textures in VRAM and two PICA rules the port now checks
  (`3DS/CITROGX_NOTES.md`). No code was copied.
- [Azahar](https://azahar-emu.org/): the 3DS emulator used for testing.

This is a fan project. It is not affiliated with or endorsed by Nintendo or
any other rights holder. All trademarks belong to their owners.
