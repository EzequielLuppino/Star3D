// S3D_STEREO_AUTO: the 3D slider switches the quality profile. With the
// slider up the GPU draws both eyes - the game's vertex load doubles, which
// full quality cannot carry (measured ~66-73 ms GPU a frame, ~15 fps) - so
// the frame applies the cut-effects profile (the 30 fps chase config). With
// the slider down it restores the boot settings (the full-quality profile).
// The switch runs on the game thread at the frame start; every key in the
// profile is read live, so it takes effect from the next frame, no restart.
// The boot values are snapshotted at init: touch-menu changes made while the
// game runs are restored over on the next slider-down (they apply fully on
// the next boot).

#include <3ds.h>
#include <string.h>
#include "config.h"
#include "log.h"
#include "touchui_3ds.h"

typedef struct {
    const char* key;
    int stereo_value;
    int boot_default;  // The port's own default (cfg_int fallback at the snapshot)
} ProfileKey;

// The cuts config the 30 fps-with-3D chase was measured with (27.4 ms/frame).
// boot_default must match the reader's cfg default (lod_3ds.c, gx_init.c,
// gx_render.c, gx_copy.c): the snapshot's cfg_int falls back to it when the
// key was never set, so a wrong value here restores broken settings (the
// first take restored OBJ_DIST/OBJ_MINPX to 0 and hid every object in 2D).
// Object distance is deliberately left alone: the profile must not change the
// LOD settings (S3D_OBJ_DIST / S3D_OBJ_MINPX / S3D_LOD stay whatever the
// user chose), so objects render at the same distance with the slider up.
// The grass quality is left alone too: plants follow the user's Grass
// quality row (S3D_PLANTS stays as set), instead of being hidden in 3D.
static const ProfileKey s_profile[] = {
    { "S3D_SHADOWS", 0, 1 },
    // The menu's Shadows row (S3D_SHADOW_MODE, default High = 2) overrides
    // S3D_SHADOWS (boot_default 2 = the new default). Its 3D value is not
    // this 0: stereo_shadow_mode() lowers it to S3D_STEREO_SHADOWS
    { "S3D_SHADOW_MODE", 0, 2 },
    { "S3D_FUR_MODE", 0, 1 },
    // Grass passes are off by default (no visual impact); env.txt may raise
    // S3D_GRASS_BUDGET, which the 3D profile then still cuts
    { "S3D_GRASS_BUDGET", 0, 0 },
    { "S3D_GPU_BLUR", 0, 1 },
    // The water keeps the ripple path (the same one 2D uses, with the
    // tessellation cache amortizing its CPU cost): the wave-only mode
    // (RIPPLE=0) rendered the pond black in 3D. TESS=8 = a quarter of the
    // 2D grid's triangles per water triangle.
    { "S3D_WATER_TESS", 8, 16 },
    { "S3D_WATER_RIPPLE", 1, 1 },
};
#define PROFILE_COUNT (sizeof(s_profile) / sizeof(s_profile[0]))

static int s_boot[PROFILE_COUNT];
static bool s_last_stereo;

// Shadows with the slider up: S3D_STEREO_SHADOWS (default 1 = Low, the flat
// decals: one quad per object; 2 = High, 0 = Off as before), never more than
// the boot setting (Off in 2D stays Off in 3D). Shadows were cut to Off when
// 3D ran at ~15 fps; Low costs about nothing
static int stereo_value(u32 i) {
    if (strcmp(s_profile[i].key, "S3D_SHADOW_MODE")) return s_profile[i].stereo_value;
    int want = cfg_int("S3D_STEREO_SHADOWS", 1);
    int boot = s_boot[i];
    if (boot < 0) return 0;  // Mode unset: the S3D_SHADOWS entry (0) rules
    return want < boot ? want : boot;
}

void stereo_auto_init(void) {
    for (u32 i = 0; i < PROFILE_COUNT; i++)
        s_boot[i] = cfg_int(s_profile[i].key, s_profile[i].boot_default);
    s_last_stereo = false;  // The first frame applies the profile if the slider is up
}

void stereo_auto_frame(float slider) {
    static int on = -1;
    CFG_LIVE(on, cfg_int("S3D_STEREO_AUTO", 1));
    bool stereo = on && slider > 0.0f;
    if (stereo == s_last_stereo) return;
    s_last_stereo = stereo;
    if (stereo) {
        LOG_WARN("stereo", "3D on: applying the cut-effects profile");
        for (u32 i = 0; i < PROFILE_COUNT; i++) cfg_set(s_profile[i].key, stereo_value(i));
    } else {
        LOG_WARN("stereo", "3D off: restoring the boot quality settings");
        for (u32 i = 0; i < PROFILE_COUNT; i++) cfg_set(s_profile[i].key, s_boot[i]);
        // Write the restored values back to settings.txt: a touch-menu save
        // while the cut profile was active persisted the cuts, and the next
        // boot's snapshot would then restore the cuts (fur/shadows stayed
        // off in 2D until the file was fixed)
        touchui_save_settings();
    }
}

// Called from port_shutdown_and_exit: never let a session end with the cut
// values in settings.txt (quit while the 3D profile is active). The restore
// cfg_sets are no-ops when the boot values already hold.
void stereo_auto_shutdown(void) {
    static int on = -1;
    CFG_LIVE(on, cfg_int("S3D_STEREO_AUTO", 1));
    if (!on) return;
    for (u32 i = 0; i < PROFILE_COUNT; i++) cfg_set(s_profile[i].key, s_boot[i]);
    touchui_save_settings();
}
