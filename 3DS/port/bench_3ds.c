// Repeatable GPU measurements on hardware (see bench_3ds.h)

#include <3ds.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "bench_3ds.h"
#include "config.h"
#include "gx_init.h"
#include "log.h"
#include "savestate_3ds.h"

#define SPOT_DIR "sdmc:/3ds/star3d/spots"
#define SPOT_TEXT_MAX 8192
#define SPOT_SETTLE 300   // In-game frames after a reload: objects and streaming
#define BENCH_SETTLE 45   // Frames dropped after a setting changes
#define BENCH_VALUES 24

// Game side
extern unsigned char timeStop;
extern unsigned char gCameras[];  // Camera (include/main/camera.h), 0x60 bytes each
extern void* gSkyState;
extern s32 gAttractMovieState;
void n_attractmode_releaseMovieBuffers(void);
#define MOVIE_PREPARED 2  // NATTRACTMODE_MOVIE_STATE_PREPARED
#define CAM_ROT 0x00       // yaw, pitch, roll (s16)
#define CAM_POS 0x0C       // x, y, z, fovY (f32)
#define CAM_WORLD_POS 0x44 // x, y, z (f32)
#define CAM_WORLD_ROT 0x50 // yaw, pitch, roll (s16)
#define SKY_TOD 0x20C

// Renderer side
extern volatile u32 g_gx_gpu_p3d_last;
// The GSP perf log's transfer and fill counters (gx_init.c gpu_perflog): the
// VRAM question (MULTICORE_PLAN.md "Open: VRAM between cached lists and screen
// copies") is about gpu.ppf_us, which the p3d-only column above does not show
extern u32 g_gx_gpu_ppf_last, g_gx_gpu_psc_last;
extern volatile u32 g_gx_bench_draws, g_gx_bench_indices;
extern u32 g_scene_render_ticks, g_scene_own_ticks;
void gx_dlcache_vram_stats(u32* lists, u32* kb, u32* idx_vram, u32* idx_all, u32* no_room);

typedef struct {
    short rot[3], wrot[3];
    float pos[4], wpos[3], tod;
} SpotCam;

static bool s_freeze;
static bool s_spot_pending, s_spot_ready = true;
static int s_spot_frames;
static SpotCam s_cam;
static bool s_cam_valid;

static struct {
    bool active, started;
    int frames, rounds, n, skip, count, round, value;
    char key[48];
    int vals[BENCH_VALUES];
    int restore;
    bool no_key;
    u64 tick;
    double frame_ms, gpu_ms, ppf_ms, psc_ms, scene_ms, own_ms;
    u32 draws0, indices0, vram0, all0;
    double sum_frame[BENCH_VALUES], sum_gpu[BENCH_VALUES], sum_ppf[BENCH_VALUES];
    int phases[BENCH_VALUES];
} s_b;

static void cam_read(SpotCam* c) {
    memcpy(c->rot, gCameras + CAM_ROT, sizeof(c->rot));
    memcpy(c->pos, gCameras + CAM_POS, sizeof(c->pos));
    memcpy(c->wpos, gCameras + CAM_WORLD_POS, sizeof(c->wpos));
    memcpy(c->wrot, gCameras + CAM_WORLD_ROT, sizeof(c->wrot));
    c->tod = gSkyState ? *(float*)((char*)gSkyState + SKY_TOD) : -1.0f;
}

static void cam_write(const SpotCam* c) {
    memcpy(gCameras + CAM_ROT, c->rot, sizeof(c->rot));
    memcpy(gCameras + CAM_POS, c->pos, sizeof(c->pos));
    memcpy(gCameras + CAM_WORLD_POS, c->wpos, sizeof(c->wpos));
    memcpy(gCameras + CAM_WORLD_ROT, c->wrot, sizeof(c->wrot));
    if (gSkyState && c->tod >= 0.0f) *(float*)((char*)gSkyState + SKY_TOD) = c->tod;
}

static void spot_path(char* out, size_t cap, const char* name) {
    snprintf(out, cap, "%s/%s.txt", SPOT_DIR, name);
}

static void spot_save(const char* name) {
    static char text[SPOT_TEXT_MAX];
    int len = savestate_format(text, sizeof(text));
    if (len <= 0) {
        LOG_WARN("bench", "spot save: not in the game");
        return;
    }
    mkdir("sdmc:/3ds/star3d", 0777);
    mkdir(SPOT_DIR, 0777);
    char path[96];
    spot_path(path, sizeof(path), name);
    FILE* f = fopen(path, "w");
    if (!f) {
        LOG_WARN("bench", "spot save: cannot write %s", path);
        return;
    }
    SpotCam c;
    cam_read(&c);
    fwrite(text, 1, len, f);
    fprintf(f, "# Camera and time of day (benchmark spot)\n"
               "cam=%d %d %d %d %d %d %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.3f\n",
            c.rot[0], c.rot[1], c.rot[2], c.wrot[0], c.wrot[1], c.wrot[2], c.pos[0], c.pos[1], c.pos[2], c.pos[3],
            c.wpos[0], c.wpos[1], c.wpos[2], c.tod);
    fclose(f);
    LOG_WARN("bench", "spot saved: %s (camera %.1f %.1f %.1f, time %.0f)", path, c.wpos[0], c.wpos[1], c.wpos[2], c.tod);
}

static void spot_load(const char* name) {
    static char text[SPOT_TEXT_MAX];
    char path[96];
    spot_path(path, sizeof(path), name);
    FILE* f = fopen(path, "r");
    if (!f) {
        LOG_WARN("bench", "spot load: no %s", path);
        return;
    }
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    s_cam_valid = false;
    const char* cam = strstr(text, "\ncam=");
    if (cam) {
        int r[6];
        SpotCam c;
        if (sscanf(cam + 5, "%d %d %d %d %d %d %f %f %f %f %f %f %f %f", &r[0], &r[1], &r[2], &r[3], &r[4], &r[5],
                   &c.pos[0], &c.pos[1], &c.pos[2], &c.pos[3], &c.wpos[0], &c.wpos[1], &c.wpos[2], &c.tod) == 14) {
            for (int i = 0; i < 3; i++) {
                c.rot[i] = (short)r[i];
                c.wrot[i] = (short)r[i + 3];
            }
            s_cam = c;
            s_cam_valid = true;
        }
    }
    if (!savestate_apply_text(text)) {
        LOG_WARN("bench", "spot load: bad file %s", path);
        return;
    }
    s_freeze = false;
    timeStop = 0;
    s_spot_pending = true;
    s_spot_ready = false;
    s_spot_frames = 0;
    LOG_WARN("bench", "spot load: %s, map reload queued", path);
}

void bench_spot_cmd(const char* args) {
    char verb[8], name[32];
    if (sscanf(args, "%7s %31s", verb, name) != 2 || strpbrk(name, "/\\.")) {
        LOG_WARN("bench", "usage: spot save|load NAME");
    } else if (!strcmp(verb, "save")) {
        spot_save(name);
    } else if (!strcmp(verb, "load")) {
        spot_load(name);
    } else {
        LOG_WARN("bench", "usage: spot save|load NAME");
    }
}

void bench_freeze_cmd(int on) {
    s_freeze = on != 0;
    if (!s_freeze) timeStop = 0;
    LOG_WARN("bench", "freeze %s", s_freeze ? "on" : "off");
}

void bench_cmd(const char* args) {
    if (s_b.active) {
        LOG_WARN("bench", "already running");
        return;
    }
    memset(&s_b, 0, sizeof(s_b));
    int used = 0;
    if (sscanf(args, "%d %d %47s%n", &s_b.frames, &s_b.rounds, s_b.key, &used) != 3 || s_b.frames < 10 ||
        s_b.rounds < 1) {
        LOG_WARN("bench", "usage: bench FRAMES ROUNDS KEY V1 [V2 ...] (KEY - = no setting)");
        return;
    }
    s_b.no_key = !strcmp(s_b.key, "-");
    const char* p = args + used;
    while (!s_b.no_key && s_b.n < BENCH_VALUES) {
        char* end;
        long v = strtol(p, &end, 0);
        if (end == p) break;
        s_b.vals[s_b.n++] = (int)v;
        p = end;
    }
    if (s_b.no_key) s_b.n = 1;
    if (!s_b.n) {
        LOG_WARN("bench", "usage: bench needs at least one value");
        return;
    }
    if (!s_b.no_key) {
        int cur = cfg_int(s_b.key, INT_MIN);
        s_b.restore = cur == INT_MIN ? s_b.vals[0] : cur;
    }
    s_b.active = true;
    LOG_WARN("bench", "queued: %d frames, %d rounds, %s, %d values", s_b.frames, s_b.rounds, s_b.key, s_b.n);
}

static void phase_begin(void) {
    if (!s_b.no_key) cfg_set(s_b.key, s_b.vals[s_b.value]);
    s_b.skip = BENCH_SETTLE;
    s_b.count = 0;
    s_b.tick = 0;
    s_b.frame_ms = s_b.gpu_ms = s_b.ppf_ms = s_b.psc_ms = s_b.scene_ms = s_b.own_ms = 0;
}

static void phase_end(void) {
    const double n = s_b.count;
    u32 lists, kb, vram, all, no_room;
    gx_dlcache_vram_stats(&lists, &kb, &vram, &all, &no_room);
    u32 d_all = all - s_b.all0;
    LOG_WARN("bench", "%s=%d round %d: frame %.2f ms (%.1f fps), gpu %.2f, ppf %.2f, psc %.2f, scene %.2f (own %.2f) | "
             "%lu draws %lu idx/f | vram %lu lists %lu KB %lu%% idx, no room %lu | slider %.2f",
             s_b.key, s_b.no_key ? 0 : s_b.vals[s_b.value], s_b.round + 1, s_b.frame_ms / n, 1000.0 * n / s_b.frame_ms,
             s_b.gpu_ms / n, s_b.ppf_ms / n, s_b.psc_ms / n, s_b.scene_ms / n, s_b.own_ms / n,
             (unsigned long)((g_gx_bench_draws - s_b.draws0) / s_b.count),
             (unsigned long)((g_gx_bench_indices - s_b.indices0) / s_b.count), (unsigned long)lists, (unsigned long)kb,
             (unsigned long)(d_all ? (u64)(vram - s_b.vram0) * 100 / d_all : 0), (unsigned long)no_room,
             gx_frame_slider());
    s_b.sum_frame[s_b.value] += s_b.frame_ms / n;
    s_b.sum_gpu[s_b.value] += s_b.gpu_ms / n;
    s_b.sum_ppf[s_b.value] += s_b.ppf_ms / n;
    s_b.phases[s_b.value]++;
}

static void bench_step(void) {
    if (!s_b.started) {
        // Waits for a spot load; freezes the scene if nothing else did
        if (!s_spot_ready) return;
        if (gAttractMovieState == MOVIE_PREPARED) {
            LOG_WARN("bench", "refused: the title movie is playing");
            s_b.active = false;
            return;
        }
        s_freeze = true;
        s_b.started = true;
        phase_begin();
        return;
    }
    if (s_b.skip > 0) {
        if (--s_b.skip == 0) {
            u32 lists, kb, no_room;
            gx_dlcache_vram_stats(&lists, &kb, &s_b.vram0, &s_b.all0, &no_room);
            s_b.draws0 = g_gx_bench_draws;
            s_b.indices0 = g_gx_bench_indices;
            s_b.tick = svcGetSystemTick();
        }
        return;
    }
    u64 now = svcGetSystemTick();
    s_b.frame_ms += (double)(now - s_b.tick) / (SYSCLOCK_ARM11 / 1000.0);
    s_b.tick = now;
    s_b.gpu_ms += g_gx_gpu_p3d_last / 1000.0;
    s_b.ppf_ms += g_gx_gpu_ppf_last / 1000.0;
    s_b.psc_ms += g_gx_gpu_psc_last / 1000.0;
    s_b.scene_ms += g_scene_render_ticks / (SYSCLOCK_ARM11 / 1000.0);
    s_b.own_ms += g_scene_own_ticks / (SYSCLOCK_ARM11 / 1000.0);
    if (++s_b.count < s_b.frames) return;
    phase_end();
    if (++s_b.value >= s_b.n) {
        s_b.value = 0;
        s_b.round++;
    }
    if (s_b.round < s_b.rounds) {
        phase_begin();
        return;
    }
    for (int i = 0; i < s_b.n; i++) {
        LOG_WARN("bench", "SUMMARY %s=%d: frame %.2f ms, gpu %.2f ms, ppf %.2f ms over %d rounds", s_b.key,
                 s_b.no_key ? 0 : s_b.vals[i], s_b.sum_frame[i] / s_b.phases[i], s_b.sum_gpu[i] / s_b.phases[i],
                 s_b.sum_ppf[i] / s_b.phases[i], s_b.phases[i]);
    }
    if (!s_b.no_key) cfg_set(s_b.key, s_b.restore);
    s_b.active = false;
    LOG_WARN("bench", "done (scene stays frozen; freeze 0 resumes)");
}

void bench_frame(void) {
    if (s_spot_pending) {
        if (!savestate_in_game()) s_spot_frames = 0;
        else if (++s_spot_frames >= SPOT_SETTLE) {
            s_spot_pending = false;
            s_spot_ready = true;
            s_freeze = true;
            // Loaded from the title: its movie may finish loading after the load's
            // own release call, and would then play on (about 60 ms a frame)
            if (gAttractMovieState == MOVIE_PREPARED) {
                LOG_WARN("bench", "title movie still playing: stopped");
                n_attractmode_releaseMovieBuffers();
            }
            savestate_log_where("bench");
            LOG_WARN("bench", "spot ready: scene frozen%s", s_cam_valid ? ", camera restored" : "");
        }
    }
    if (s_freeze) {
        // Only in the game: the front end has its own uses for the flag
        if (savestate_in_game()) {
            timeStop = 1;
            if (s_cam_valid && s_spot_ready) cam_write(&s_cam);
        }
    }
    if (s_b.active) bench_step();
}
