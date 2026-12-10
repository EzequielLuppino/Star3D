#ifndef BENCH_3DS_H
#define BENCH_3DS_H

// Repeatable GPU measurements on hardware, driven by remote commands:
//   spot save NAME   store map, player, camera and time of day in
//                    sdmc:/3ds/star3d/spots/NAME.txt (works across builds)
//   spot load NAME   reload that map, put everything back, freeze the scene
//   freeze 1|0       stop / resume game time (the game's own timeStop)
//   bench FRAMES ROUNDS KEY V1 [V2 ...]   cycle a live setting and log each
//                    phase; KEY "-" measures with nothing changed
// Results are WARN "bench" lines, so they need no verbose logging. Each one
// carries draws and indices per frame: equal numbers mean the same scene.
// A frozen scene runs no game logic, so its GPU time is comparable but its
// frame time is lower than in play.
void bench_frame(void);  // Once per frame, from touchui_frame
void bench_spot_cmd(const char* args);
void bench_freeze_cmd(int on);
void bench_cmd(const char* args);

#endif
