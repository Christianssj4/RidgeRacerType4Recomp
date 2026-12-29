#include "cpu_state.h"
#include "gpu.h"
#include "mod_plugins.h"
#include "psx_menu_host.h"
#include "psx_sdl.h"
#include "psx_video_timing.h"
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

extern void pgxp_mod_request(int enabled, int cpu_mode, int culling);
extern void psx_pgxp_session_request_corrections(int geometry, int texture);

#define R4_WS_PKG "sces-01706.enhancement.widescreen"
#define R4_WS_FEATURE "widescreen"
#define R4_DD_FEATURE "draw-distance"
#define R4_CAM_FEATURE "chase-camera"

/* ---- 0. Portable First-Run Defaults (settings.toml, zero hard-coded paths) */
#if defined(_WIN32)
static void r4_seed_default_settings_if_missing(void) {
    /* Do not interfere with automated headless/benchmark runs. */
    if (getenv("PSX_NO_LAUNCHER") || getenv("PSX_BENCH_WINDOW") ||
        getenv("PSX_HEADLESS")) {
        return;
    }

    wchar_t exe_path[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;

    wchar_t *slash = NULL;
    for (DWORD i = 0; i < len; ++i) {
        if (exe_path[i] == L'\\' || exe_path[i] == L'/') slash = &exe_path[i];
    }
    if (!slash) return;
    slash[1] = L'\0';

    /* If running from <root>\engine\Ridge_Racer_Type_4__Europe_.exe, resolve
     * settings.toml at <root>\settings.toml when R4_Launcher.exe is present. */
    size_t dir_len = (size_t)(slash + 1 - exe_path);
    if (dir_len >= 8) {
        wchar_t parent_launcher[MAX_PATH];
        _snwprintf(parent_launcher, MAX_PATH, L"%ls..\\R4_Launcher.exe", exe_path);
        parent_launcher[MAX_PATH - 1] = L'\0';
        if (GetFileAttributesW(parent_launcher) != INVALID_FILE_ATTRIBUTES) {
            _snwprintf(exe_path + dir_len, MAX_PATH - dir_len, L"..\\settings.toml");
            exe_path[MAX_PATH - 1] = L'\0';
        } else {
            static const wchar_t kSettingsName[] = L"settings.toml";
            if (dir_len + (sizeof(kSettingsName) / sizeof(wchar_t)) >= MAX_PATH) return;
            wcscat(exe_path, kSettingsName);
        }
    } else {
        static const wchar_t kSettingsName[] = L"settings.toml";
        if (dir_len + (sizeof(kSettingsName) / sizeof(wchar_t)) >= MAX_PATH) return;
        wcscat(exe_path, kSettingsName);
    }

    DWORD attrs = GetFileAttributesW(exe_path);
    if (attrs != INVALID_FILE_ATTRIBUTES) {
        return; /* Never overwrite an existing user settings.toml */
    }

    static const char kDefaultSettings[] =
        "# psxrecomp - impostazioni predefinite Ridge Racer Type 4 (Europe)\n"
        "# Puoi modificare tutto comodamente dal Launcher o a mano.\n"
        "settings_format = 2\n"
        "\n"
        "[video]\n"
        "renderer = \"opengl\"\n"
        "window_width = 1920\n"
        "fast_boot = true\n"
        "fullscreen = 1\n"
        "render_thread = true\n"
        "present_thread = false\n"
        "frame_generation = false\n"
        "vsync = \"immediate\"\n"
        "frame_interpolation = false\n"
        "frame_interpolation_fps = 0\n"
        "base_aspect = \"16:9\"\n"
        "aspect_ratio = \"4:3\"\n"
        "internal_resolution = \"4x\"\n"
        "antialiasing_mode = \"fxaa\"\n"
        "upscaler = \"fsr1\"\n"
        "bloom = 0\n"
        "post_shader = \"\"\n"
        "fmv_chroma_smoothing = true\n"
        "texture_lod = \"off\"\n"
        "anisotropic_filtering = 8\n"
        "accurate_blending = true\n"
        "dithering = \"fine\"\n"
        "crt_filter = \"raw\"\n"
        "scanlines = false\n"
        "antialiasing = true\n"
        "texture_filtering = \"xbr\"\n"
        "fmv_filter = \"bicubic\"\n"
        "dynamic_resolution = false\n"
        "dynamic_resolution_min = \"2x\"\n"
        "supersample = 1\n"
        "geometry_correction = true\n"
        "perspective_texturing = true\n"
        "pgxp_cpu_mode = false\n"
        "pgxp_preserve_projection = true\n"
        "pgxp_color_correction = true\n"
        "pgxp_seam = \"fine\"\n"
        "\n"
        "[audio]\n"
        "volume = 100\n"
        "spu_hq = true\n"
        "buffer_ms = 45\n"
        "\n"
        "[localization]\n"
        "language = \"it\"\n";

    HANDLE h = CreateFileW(exe_path, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    (void)WriteFile(h, kDefaultSettings, (DWORD)(sizeof(kDefaultSettings) - 1),
                    &written, NULL);
    CloseHandle(h);
}
#else
static void r4_seed_default_settings_if_missing(void) {}
#endif

/* ---- v0.2.0 Runtime Configuration (mods/cars_remap.json) ----------------- */
typedef struct R4RemapConfig {
    int native_pc_renderer;
    int perspective_correct_textures;
    int ntsc_60fps_it_text;
    int ultrawide_anchor;
    int safe_margin_px;
    double split_cam_dist;
    int split_cam_fov;
    int fix_gp_cross_circle;
    int parallel_l2_r2_triggers;
    int window_width;
    int in_game_language; /* 0=EN, 1=FR, 2=DE, 3=ES, 4=IT, -1=no override */
} R4RemapConfig;

static R4RemapConfig s_cfg = {
    1,    /* native_pc_renderer */
    1,    /* perspective_correct_textures */
    1,    /* ntsc_60fps_it_text */
    1,    /* ultrawide_anchor */
    32,   /* safe_margin_px */
    1.15, /* split_cam_dist */
    68,   /* split_cam_fov */
    1,    /* fix_gp_cross_circle */
    1,    /* parallel_l2_r2_triggers */
    1920, /* window_width */
    4     /* in_game_language: 4 = Italian */
};

static int s_lang_seeded = 0;

static uint64_t s_cfg_last_mtime = 0;
static uint32_t s_cfg_poll_tick = 0;

static const char *r4_json_find_key(const char *json, const char *key) {
    char pat[96];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = json;
    while ((p = strstr(p, pat)) != NULL) {
        p += strlen(pat);
        while (*p && isspace((unsigned char)*p)) ++p;
        if (*p == ':') {
            ++p;
            while (*p && isspace((unsigned char)*p)) ++p;
            return p;
        }
    }
    return NULL;
}

static int r4_json_get_bool(const char *json, const char *key, int defval) {
    const char *v = r4_json_find_key(json, key);
    if (!v) return defval;
    if (strncmp(v, "true", 4) == 0) return 1;
    if (strncmp(v, "false", 5) == 0) return 0;
    return defval;
}

static int r4_json_get_int(const char *json, const char *key, int defval) {
    const char *v = r4_json_find_key(json, key);
    if (!v) return defval;
    char *end = NULL;
    long val = strtol(v, &end, 10);
    return (end != v) ? (int)val : defval;
}

static double r4_json_get_double(const char *json, const char *key, double defval) {
    const char *v = r4_json_find_key(json, key);
    if (!v) return defval;
    char *end = NULL;
    double val = strtod(v, &end);
    return (end != v) ? val : defval;
}

static void r4_apply_remap_config(void) {
    gpu_ws_set_ultrawide_hud_config(s_cfg.ultrawide_anchor,
                                    s_cfg.safe_margin_px,
                                    s_cfg.window_width);
    psx_video_timing_set_ntsc60_on_pal(s_cfg.ntsc_60fps_it_text ? 1 : 0);
    pgxp_mod_request(s_cfg.native_pc_renderer, 0, 0);
    psx_pgxp_session_request_corrections(
        s_cfg.native_pc_renderer,
        s_cfg.native_pc_renderer && s_cfg.perspective_correct_textures);
}

static void r4_reload_remap_config(int force) {
#if defined(_WIN32)
    wchar_t exe_dir[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, exe_dir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;
    wchar_t *slash = NULL;
    for (DWORD i = 0; i < len; ++i) {
        if (exe_dir[i] == L'\\' || exe_dir[i] == L'/') slash = &exe_dir[i];
    }
    if (!slash) return;
    slash[1] = L'\0';

    wchar_t cand[3][MAX_PATH];
    _snwprintf(cand[0], MAX_PATH, L"%ls..\\mods\\cars_remap.json", exe_dir);
    cand[0][MAX_PATH - 1] = L'\0';
    _snwprintf(cand[1], MAX_PATH, L"%lsmods\\cars_remap.json", exe_dir);
    cand[1][MAX_PATH - 1] = L'\0';
    _snwprintf(cand[2], MAX_PATH, L"%ls..\\..\\mods\\cars_remap.json", exe_dir);
    cand[2][MAX_PATH - 1] = L'\0';

    const wchar_t *chosen = NULL;
    WIN32_FILE_ATTRIBUTE_DATA fad;
    uint64_t mtime = 0;
    for (int i = 0; i < 3; ++i) {
        if (GetFileAttributesExW(cand[i], GetFileExInfoStandard, &fad) &&
            !(fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            chosen = cand[i];
            mtime = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) |
                    (uint64_t)fad.ftLastWriteTime.dwLowDateTime;
            break;
        }
    }
    if (!chosen) return;
    if (!force && mtime == s_cfg_last_mtime) return;
    s_cfg_last_mtime = mtime;

    FILE *f = _wfopen(chosen, L"rb");
    if (!f) return;
    char buf[16384];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    s_cfg.native_pc_renderer = r4_json_get_bool(buf, "native_pc_renderer", 1);
    s_cfg.perspective_correct_textures = r4_json_get_bool(buf, "perspective_correct_textures", 1);
    s_cfg.ntsc_60fps_it_text = r4_json_get_bool(buf, "ntsc_60fps_it_text", 1);
    s_cfg.ultrawide_anchor = r4_json_get_bool(buf, "ultrawide_anchor", 1);
    s_cfg.safe_margin_px = r4_json_get_int(buf, "safe_margin_px", 32);
    if (s_cfg.safe_margin_px < 0) s_cfg.safe_margin_px = 0;
    if (s_cfg.safe_margin_px > 120) s_cfg.safe_margin_px = 120;
    s_cfg.split_cam_dist = r4_json_get_double(buf, "splitscreen_cam_distance", 1.15);
    if (s_cfg.split_cam_dist < 0.80) s_cfg.split_cam_dist = 0.80;
    if (s_cfg.split_cam_dist > 1.60) s_cfg.split_cam_dist = 1.60;
    s_cfg.split_cam_fov = r4_json_get_int(buf, "splitscreen_cam_fov", 68);
    if (s_cfg.split_cam_fov < 55) s_cfg.split_cam_fov = 55;
    if (s_cfg.split_cam_fov > 85) s_cfg.split_cam_fov = 85;
    s_cfg.fix_gp_cross_circle = r4_json_get_bool(buf, "fix_gp_cross_circle", 1);
    s_cfg.parallel_l2_r2_triggers = r4_json_get_bool(buf, "parallel_l2_r2_triggers", 1);
    s_cfg.window_width = r4_json_get_int(buf, "window_width", 1920);
    if (s_cfg.window_width < 320) s_cfg.window_width = 1920;

    int prev_lang = s_cfg.in_game_language;
    const char *lv = r4_json_find_key(buf, "in_game_language");
    if (lv) {
        if (strncmp(lv, "\"it\"", 4) == 0) s_cfg.in_game_language = 4;
        else if (strncmp(lv, "\"en\"", 4) == 0) s_cfg.in_game_language = 0;
        else if (strncmp(lv, "\"fr\"", 4) == 0) s_cfg.in_game_language = 1;
        else if (strncmp(lv, "\"de\"", 4) == 0) s_cfg.in_game_language = 2;
        else if (strncmp(lv, "\"es\"", 4) == 0) s_cfg.in_game_language = 3;
        else if (strncmp(lv, "\"auto\"", 6) == 0) s_cfg.in_game_language = -1;
        else {
            int nlang = r4_json_get_int(buf, "in_game_language", 4);
            s_cfg.in_game_language = (nlang >= -1 && nlang <= 4) ? nlang : 4;
        }
    }
    if (s_cfg.in_game_language != prev_lang) {
        s_lang_seeded = 0;
    }

    r4_apply_remap_config();
#else
    (void)force;
    r4_apply_remap_config();
#endif
}

/* ---- Modern Esc In-Game Menu (Quit / Return to Launcher) ----------------- */
#if defined(RECOMP_LAUNCHER)
extern const PsxMenuProvider *recomp_ui_psx_menu_provider(void);
static const PsxMenuProvider *s_base_menu = NULL;

static int r4_menu_attach(void *ctx, void *sdl_window, void *gl_context,
                          const PsxMenuHost *host) {
    (void)ctx;
    if (!s_base_menu || !s_base_menu->attach) return 0;
    return s_base_menu->attach(s_base_menu->ctx, sdl_window, gl_context, host);
}

static int r4_menu_is_open(void *ctx) {
    (void)ctx;
    return (s_base_menu && s_base_menu->is_open)
               ? s_base_menu->is_open(s_base_menu->ctx)
               : 0;
}

static void r4_menu_set_open(void *ctx, int open) {
    (void)ctx;
    if (s_base_menu && s_base_menu->set_open)
        s_base_menu->set_open(s_base_menu->ctx, open);
}

static int r4_menu_event(void *ctx, const void *sdl_event) {
    (void)ctx;
    if (!s_base_menu) return 0;
    if (sdl_event && !r4_menu_is_open(NULL)) {
        const SDL_Event *ev = (const SDL_Event *)sdl_event;
#if defined(PSX_SDL3)
        if (ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat &&
            ev->key.key == SDLK_ESCAPE) {
            r4_menu_set_open(NULL, 1);
            return 1;
        }
#else
        if (ev->type == SDL_KEYDOWN && !ev->key.repeat &&
            ev->key.keysym.sym == SDLK_ESCAPE) {
            r4_menu_set_open(NULL, 1);
            return 1;
        }
#endif
    }
    return s_base_menu->event ? s_base_menu->event(s_base_menu->ctx, sdl_event) : 0;
}

static void r4_menu_draw(void *ctx, int fb_w, int fb_h) {
    (void)ctx;
    if (s_base_menu && s_base_menu->draw)
        s_base_menu->draw(s_base_menu->ctx, fb_w, fb_h);
}

static void r4_menu_detach(void *ctx) {
    (void)ctx;
    if (s_base_menu && s_base_menu->detach)
        s_base_menu->detach(s_base_menu->ctx);
}

static const PsxMenuProvider s_r4_menu_provider = {
    PSX_MENU_ABI_VERSION,
    "r4-recomp-ui-menu",
    NULL,
    r4_menu_attach,
    r4_menu_event,
    r4_menu_is_open,
    r4_menu_set_open,
    r4_menu_draw,
    r4_menu_detach,
};
#endif

/* ---- Shared Race State Globals (SCES_017.06) ----------------------------- */
/* Race struct at 0x800AC650:
 *   +136 (0x800AC6D8): active race frame clock (stops when paused / in menus)
 *   0x800AC5D8: SetupViewport mode (0 = 1P, 1 = mirror, 2 = 2P Top, 3 = 2P Bottom)
 *   0x800AD504: input mode (1 = live player race, 2 = replay/demo)
 *   0x800AD564: in-game Message language (0=EN, 1=FR, 2=DE, 3=ES, 4=IT)
 *   0x800FF6B0: race phase (1..3 = countdown & active racing, 4+ = post-finish)
 *   0x800F2F78: per-player keybind struct (stride 48 bytes; +4 Accel, +6 Brake)
 */
#define R4_ADDR_VIEWPORT_MODE 0x800AC5D8u
#define R4_ADDR_RACE_CLOCK    0x800AC6D8u
#define R4_ADDR_INPUT_MODE    0x800AD504u
#define R4_ADDR_MSG_LANG      0x800AD564u
#define R4_ADDR_RACE_PHASE    0x800FF6B0u
#define R4_ADDR_STATE_MAJOR   0x800F4C6Au
#define R4_ADDR_STATE_MINOR   0x800F3A26u
#define R4_ADDR_RACE_MODE     0x800F4D44u
#define R4_ADDR_KEYBINDS      0x800F2F78u
#define R4_ADDR_PAD_ARRAY     0x800F3A38u

/* Viewport GTE H table (SetupViewport 0x8006EF8C):
 *   0x800A3BC4: mode 0 (1P Fullscreen) = 290
 *   0x800A3BCC: mode 2 (2P Split Top)  = 290 (overridden by splitscreen_cam_fov)
 *   0x800A3BD0: mode 3 (2P Split Bot)  = 290 (overridden by splitscreen_cam_fov)
 */
#define R4_ADDR_VP_H_1P       0x800A3BC4u
#define R4_ADDR_VP_H_2P_TOP   0x800A3BCCu
#define R4_ADDR_VP_H_2P_BOT   0x800A3BD0u

/* ---- 1. Native Widescreen (4:3 - 32:9) + Core Step 2 Hooks --------------- */
static uint32_t s_vblank_tick = 0;
static uint32_t s_last_race_clock_vblank = 0;
static uint32_t s_prev_race_clock = 0;
static int s_race_clock_active = 0;
static int s_gcs_gate_open = 0;
static int s_dd_is_split_screen = 0;

static void r4_set_gcs_gate(int open) {
    int want = open ? 1 : 0;
    if (s_gcs_gate_open != want) {
        s_gcs_gate_open = want;
        psx_mod_set_guest_cycle_scale_gate(want);
    }
}

static void r4_apply_splitscreen_fov_to_ram(void) {
    if (psx_mod_read_word(R4_ADDR_VP_H_1P) != 290u) return;
    double rad = (double)s_cfg.split_cam_fov * 3.14159265358979323846 / 360.0;
    long h_val = lround(160.0 / tan(rad));
    if (h_val < 165L) h_val = 165L;
    if (h_val > 320L) h_val = 320L;
    uint32_t split_h = (uint32_t)h_val;
    if (psx_mod_read_word(R4_ADDR_VP_H_2P_TOP) != split_h) {
        psx_mod_write_word(R4_ADDR_VP_H_2P_TOP, split_h);
    }
    if (psx_mod_read_word(R4_ADDR_VP_H_2P_BOT) != split_h) {
        psx_mod_write_word(R4_ADDR_VP_H_2P_BOT, split_h);
    }
}

static void r4_on_vblank(void) {
    ++s_vblank_tick;
    if (++s_cfg_poll_tick >= 60u) {
        s_cfg_poll_tick = 0u;
        r4_reload_remap_config(0);
    }

    uint32_t race_clock = psx_mod_read_word(R4_ADDR_RACE_CLOCK);
    if (race_clock != 0u && race_clock != s_prev_race_clock) {
        s_prev_race_clock = race_clock;
        s_last_race_clock_vblank = s_vblank_tick;
        s_race_clock_active = 1;
    } else if (race_clock == 0u ||
               (s_race_clock_active &&
                (uint32_t)(s_vblank_tick - s_last_race_clock_vblank) > 8u)) {
        s_race_clock_active = 0;
        s_dd_is_split_screen = 0;
    }

    /* Seed default in-game "Message:" language once guest boot init completes. */
    if (!s_lang_seeded &&
        s_cfg.in_game_language >= 0 && s_cfg.in_game_language <= 4 &&
        psx_mod_read_half(R4_ADDR_STATE_MAJOR) == 1u) {
        psx_mod_write_word(R4_ADDR_MSG_LANG, (uint32_t)s_cfg.in_game_language);
        s_lang_seeded = 1;
    }

    r4_apply_splitscreen_fov_to_ram();

    /* Defensive reset: cycle-scale gate must never stay open outside 0x80060C70..0x80060D04. */
    r4_set_gcs_gate(0);
}

static void r4_on_driving_tick(struct CPUState *cpu, uint32_t address) {
    (void)cpu;
    (void)address;
    s_last_race_clock_vblank = s_vblank_tick;
    s_race_clock_active = 1;
}

static int r4_is_driving_minor_state(uint16_t minor) {
    /* Exhaustive active unpaused driving states in major[1] (0x8009E89C):
     *   22 = Grand Prix, 38 = 2P VS Battle, 47 = Link Battle,
     *   53 = Time Attack, 82 = Extra Trial.
     * Pressing START transitions immediately to minor+1 / Pause Menu. */
    return (minor == 22u || minor == 38u || minor == 47u ||
            minor == 53u || minor == 82u) ? 1 : 0;
}

static int r4_is_live_player_driving(void) {
    if (psx_mod_read_half(R4_ADDR_STATE_MAJOR) != 1u) return 0;
    if (!r4_is_driving_minor_state(psx_mod_read_half(R4_ADDR_STATE_MINOR))) return 0;
    if (psx_mod_read_word(R4_ADDR_INPUT_MODE) == 2u) return 0;
    if ((int16_t)psx_mod_read_half(R4_ADDR_RACE_MODE) == 4) return 0;
    uint32_t phase = psx_mod_read_word(R4_ADDR_RACE_PHASE);
    return (phase >= 1u && phase <= 3u) ? 1 : 0;
}

static uint32_t r4_mask_to_ps1_wire(uint16_t r4_mask) {
    return (uint32_t)(((r4_mask & 0xFFu) << 8) | ((r4_mask >> 8) & 0xFFu));
}

static int r4_pad_transform(const PSXModPadFrame *frame, PSXModPadOutput *out) {
    if (!frame || !out) return 0;
    if (out->type != PSX_MOD_PAD_DIGITAL &&
        out->type != PSX_MOD_PAD_DUALSHOCK) {
        return 0;
    }

    if (r4_is_live_player_driving()) {
        /* Active unpaused driving (GP, Time Attack, Extra Trial, 2P VS):
         * NEVER swap Cross/Circle so X always accelerates! */
        if (!s_cfg.parallel_l2_r2_triggers) {
            return 0;
        }
        int rt_pressed = (((frame->host_flags & PSX_MOD_PAD_HOST_RT) != 0u) &&
                          (frame->host_rt >= 20u)) ||
                         ((frame->buttons & (1u << 9)) == 0u);
        int lt_pressed = (((frame->host_flags & PSX_MOD_PAD_HOST_LT) != 0u) &&
                          (frame->host_lt >= 20u)) ||
                         ((frame->buttons & (1u << 8)) == 0u);

        /* Mask out L2 (bit 8) and R2 (bit 9) so pulling analog triggers never
         * triggers R4's manual gear shift (R1|R2 / L1|L2). */
        out->buttons |= (1u << 8) | (1u << 9);

        uint32_t port = (frame->player & 1u);
        uint32_t dev_class = psx_mod_read_word(R4_ADDR_PAD_ARRAY + port * 92u + 16u);
        uint32_t sub_off = (dev_class == 1u) ? 16u : ((dev_class == 2u) ? 32u : 0u);
        uint32_t kb = R4_ADDR_KEYBINDS + port * 48u + sub_off;
        uint16_t r4_acc = psx_mod_read_half(kb + 4u);
        uint16_t r4_brk = psx_mod_read_half(kb + 6u);
        if (r4_acc == 0u) r4_acc = 0x0040u;
        if (r4_brk == 0u) r4_brk = 0x0080u;

        if (rt_pressed) {
            out->buttons &= ~r4_mask_to_ps1_wire(r4_acc);
        }
        if (lt_pressed) {
            out->buttons &= ~r4_mask_to_ps1_wire(r4_brk);
        }
        return (out->buttons != frame->buttons) ? 1 : 0;
    }

    /* All Menus, Grand Prix Menus/Dialogs, Pause Menu, Post-Race, Replay */
    if (!s_cfg.fix_gp_cross_circle) {
        return 0;
    }
    uint32_t b = out->buttons;
    uint32_t circle = (b >> 13) & 1u;
    uint32_t cross = (b >> 14) & 1u;
    if (circle != cross) {
        b ^= (1u << 13) | (1u << 14);
        out->buttons = b;
        return 1;
    }
    return 0;
}

static const PSXModPadTransform s_r4_pad_transform = {
    (uint32_t)sizeof(PSXModPadTransform),
    PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_DIGITAL) |
        PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_DUALSHOCK) |
        PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_JOGCON) |
        PSX_MOD_PAD_TYPE_BIT(PSX_MOD_PAD_NEGCON),
    PSX_MOD_PAD_DUALSHOCK,
    r4_pad_transform
};

static void r4_core_state_reset(void) {
    s_race_clock_active = 0;
    s_vblank_tick = 0;
    s_last_race_clock_vblank = 0;
    s_prev_race_clock = 0;
    s_gcs_gate_open = 0;
    s_dd_is_split_screen = 0;
    s_lang_seeded = 0;
    psx_mod_set_guest_cycle_scale_gate(0);
    (void)psx_mod_set_pad_transform(0u, &s_r4_pad_transform);
    (void)psx_mod_set_pad_transform(1u, &s_r4_pad_transform);
}

static void r4_widescreen_activate(void) {
    r4_core_state_reset();
    r4_reload_remap_config(1);

    pgxp_mod_request(s_cfg.native_pc_renderer, 0, 0);
    psx_pgxp_session_request_corrections(
        s_cfg.native_pc_renderer,
        s_cfg.native_pc_renderer && s_cfg.perspective_correct_textures);

    (void)psx_mod_set_pad_transform(0u, &s_r4_pad_transform);
    (void)psx_mod_set_pad_transform(1u, &s_r4_pad_transform);

    char aspect[32];
    if (!psx_mod_option_value(R4_WS_PKG, R4_WS_FEATURE, "aspect",
                              aspect, (uint32_t)sizeof(aspect))) {
        strcpy(aspect, "16:9");
    }

    if (strcmp(aspect, "4:3") == 0) {
        (void)psx_mod_set_fixed_display_aspect(4, 3);
    } else if (strcmp(aspect, "16:9") == 0) {
        (void)psx_mod_set_fixed_display_aspect(16, 9);
    } else if (strcmp(aspect, "21:9") == 0) {
        (void)psx_mod_set_fixed_display_aspect(43, 18);
    } else if (strcmp(aspect, "32:9") == 0) {
        (void)psx_mod_set_fixed_display_aspect(32, 9);
    } else {
        /* Fit to window: start 16:9, adapt smoothly from 4:3 up to 32:9+ */
        (void)psx_mod_set_fixed_display_aspect(16, 9);
        (void)psx_mod_set_adaptive_display_aspect(0, 0);
    }
}

/* ---- 2. 2x Original Draw Distance (Anti Pop-in, 1P Only) ----------------- */
#define R4_VIS_LIST_PHYS     0x0010E290u
#define R4_MAX_VIS_CHUNKS    255u
#define R4_ADDR_NUM_CELLS    0x800F39A4u
#define R4_ADDR_PVS_TABLE    0x800F3820u
#define R4_ADDR_CHUNK_BASE   0x800F2EB4u
#define R4_ADDR_CUR_PVS      0x800ADAD0u
#define R4_ADDR_LOD_CUTOFF   0x1F80005Cu

static int s_dd_level = 1; /* 0 = clamp_only, 1 = double (~2x original max) */

#define R4_PVS_CACHE_SLOTS 4
typedef struct R4PvsCacheSlot {
    uint32_t cur_pvs;
    uint32_t chunk_base;
    uint32_t num_cells;
    uint32_t max_chunks;
    int dd_level;
    uint32_t last_use;
    uint32_t count;
    uint32_t ptrs[R4_MAX_VIS_CHUNKS];
} R4PvsCacheSlot;

static R4PvsCacheSlot s_pvs_cache[R4_PVS_CACHE_SLOTS];
static uint32_t s_pvs_cache_clock = 0u;
static uint32_t s_mirror_vblank = 0u;

static void r4_dd_reset(void) {
    memset(s_pvs_cache, 0, sizeof(s_pvs_cache));
    s_pvs_cache_clock = 0u;
    s_mirror_vblank = 0u;
    s_dd_is_split_screen = 0;
    s_gcs_gate_open = 0;
    psx_mod_set_guest_cycle_scale_gate(0);
}

static int r4_is_kseg0_ram(uint32_t addr) {
    return addr >= 0x80010000u && addr <= 0x801FF000u;
}

static void r4_dd_apply_option(const char *val) {
    if (!val ||
        strcmp(val, "double") == 0 ||
        strcmp(val, "infinite") == 0 ||
        strcmp(val, "extended") == 0) {
        s_dd_level = 1;
    } else {
        s_dd_level = 0;
    }
    r4_dd_reset();
}

static int r4_dd_option_changed(const char *option_id, const char *value) {
    if (option_id && strcmp(option_id, "level") == 0) {
        r4_dd_apply_option(value);
        return 1;
    }
    return 0;
}

static void r4_draw_distance_activate(void) {
    char level[32];
    if (!psx_mod_option_value(R4_WS_PKG, R4_DD_FEATURE, "level",
                              level, (uint32_t)sizeof(level))) {
        strcpy(level, "double");
    }
    r4_dd_apply_option(level);
    (void)psx_mod_set_draw_distance_clamp(1);
}

static void r4_on_render_chunks(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (!cpu) return;

    /* Give 2x guest CPU headroom strictly inside 0x80060C70..0x80060D04
     * (3D chunk transform/OT submission) for 1P GP 8-car, mirror, and 2P. */
    r4_set_gcs_gate(1);

    uint32_t vp_mode = psx_mod_read_word(R4_ADDR_VIEWPORT_MODE);
    int16_t lod_dist = (int16_t)psx_mod_read_half(R4_ADDR_LOD_CUTOFF);

    /* Rear-view mirror pass (vp_mode == 1 or lod_dist < 0): skip PVS expansion. */
    if (lod_dist < 0 || vp_mode == 1u) {
        s_mirror_vblank = s_vblank_tick;
        return;
    }

    int is_split = (vp_mode >= 2u && vp_mode <= 5u) ? 1 : 0;
    s_dd_is_split_screen = is_split;

    /* In 2P Split-Screen, keep clean native visibility list + OT clamps without
     * PVS chunk expansion so both viewports run at full speed with zero artifacts. */
    if (is_split || s_dd_level <= 0 || !s_cfg.native_pc_renderer) {
        return;
    }

    /* Raise distant building LOD cutoff (~2x original in 1P). */
    psx_mod_write_half(R4_ADDR_LOD_CUTOFF, 12000u);

    uint32_t list_addr = cpu->gpr[5];
    if ((list_addr & 0x1FFFFFFFu) != R4_VIS_LIST_PHYS) return;

    uint32_t count = psx_mod_read_word(list_addr);
    if (count == 0u || count > R4_MAX_VIS_CHUNKS) return;

    uint32_t num_cells = psx_mod_read_word(R4_ADDR_NUM_CELLS);
    uint32_t pvs_table = psx_mod_read_word(R4_ADDR_PVS_TABLE);
    uint32_t chunk_base = psx_mod_read_word(R4_ADDR_CHUNK_BASE);
    uint32_t cur_pvs = psx_mod_read_word(R4_ADDR_CUR_PVS);

    if (num_cells == 0u || num_cells > 1024u) return;
    if (!r4_is_kseg0_ram(pvs_table) || !r4_is_kseg0_ram(chunk_base)) return;

    int mirror_active = (s_mirror_vblank == s_vblank_tick) ? 1 : 0;
    int is_gp = (psx_mod_read_half(R4_ADDR_RACE_MODE) == 0u) ? 1 : 0;
    uint32_t max_chunks = mirror_active ? (is_gp ? 38u : 44u) : (is_gp ? 48u : 56u);

    if (cur_pvs != 0u) {
        for (int s = 0; s < R4_PVS_CACHE_SLOTS; ++s) {
            R4PvsCacheSlot *slot = &s_pvs_cache[s];
            if (slot->count > 0u &&
                slot->cur_pvs == cur_pvs &&
                slot->chunk_base == chunk_base &&
                slot->num_cells == num_cells &&
                slot->max_chunks == max_chunks &&
                slot->dd_level == s_dd_level) {
                slot->last_use = ++s_pvs_cache_clock;
                if (slot->count > count) {
                    for (uint32_t i = 0u; i < slot->count; ++i) {
                        psx_mod_write_word(list_addr + 4u * (i + 1u), slot->ptrs[i]);
                    }
                    psx_mod_write_word(list_addr, slot->count);
                }
                return;
            }
        }
    }

    if (count > max_chunks) return;

    uint32_t seen_bits[16];
    memset(seen_bits, 0, sizeof(seen_bits));

    uint32_t out_ptrs[R4_MAX_VIS_CHUNKS];
    for (uint32_t i = 0u; i < count; ++i) {
        uint32_t ptr = psx_mod_read_word(list_addr + 4u * (i + 1u));
        out_ptrs[i] = ptr;
        if (ptr >= chunk_base) {
            uint32_t off = ptr - chunk_base;
            if ((off % 80u) == 0u) {
                uint32_t cid = off / 80u;
                if (cid < 512u) {
                    seen_bits[cid >> 5] |= (1u << (cid & 31u));
                }
            }
        }
    }

    uint32_t cur_cell = 0u;
    uint32_t cur_oct = 0u;
    if (r4_is_kseg0_ram(cur_pvs)) {
        uint32_t total_entries = num_cells * 8u;
        for (uint32_t idx = 0u; idx < total_entries; ++idx) {
            uint32_t entry = psx_mod_read_word(pvs_table + 4u * idx);
            if (entry == cur_pvs) {
                cur_cell = idx >> 3;
                cur_oct = idx & 7u;
                break;
            }
        }
    }

    uint32_t max_radius = 6u;
    static const int8_t kPass0Octs[5] = {0, 1, -1, 2, -2};

    for (uint32_t d = 0u; d <= max_radius && count < max_chunks; ++d) {
        uint32_t cells[2];
        uint32_t n_cells = 1u;
        cells[0] = (cur_cell + d) % num_cells;
        if (d > 0u) {
            uint32_t back = (cur_cell + num_cells - (d % num_cells)) % num_cells;
            if (back != cells[0]) {
                cells[1] = back;
                n_cells = 2u;
            }
        }

        int n_octs = (d <= 2u) ? 5 : 3;
        for (uint32_t ci = 0u; ci < n_cells && count < max_chunks; ++ci) {
            uint32_t cell = cells[ci];
            for (int oi = 0; oi < n_octs && count < max_chunks; ++oi) {
                uint32_t oct = (cur_oct + (uint32_t)kPass0Octs[oi]) & 7u;
                uint32_t pvs_entry = psx_mod_read_word(pvs_table + 4u * (cell * 8u + oct));
                if (!r4_is_kseg0_ram(pvs_entry)) continue;

                uint32_t n = psx_mod_read_word(pvs_entry);
                if (n > R4_MAX_VIS_CHUNKS) continue;

                for (uint32_t k = 0u; k < n && count < max_chunks; ++k) {
                    uint16_t chunk_id = psx_mod_read_half(pvs_entry + 4u + 2u * k);
                    if (chunk_id >= 512u) continue;
                    uint32_t word_idx = chunk_id >> 5;
                    uint32_t bit = 1u << (chunk_id & 31u);
                    if (seen_bits[word_idx] & bit) continue;

                    uint32_t chunk_ptr = chunk_base + (uint32_t)chunk_id * 80u;
                    if (!r4_is_kseg0_ram(chunk_ptr)) continue;

                    seen_bits[word_idx] |= bit;
                    out_ptrs[count] = chunk_ptr;
                    ++count;
                }
            }
        }
    }

    int victim = 0;
    uint32_t oldest_use = 0xFFFFFFFFu;
    for (int s = 0; s < R4_PVS_CACHE_SLOTS; ++s) {
        if (s_pvs_cache[s].count == 0u) {
            victim = s;
            break;
        }
        if (s_pvs_cache[s].last_use < oldest_use) {
            oldest_use = s_pvs_cache[s].last_use;
            victim = s;
        }
    }
    R4PvsCacheSlot *dst = &s_pvs_cache[victim];
    for (uint32_t i = 0u; i < count; ++i) {
        dst->ptrs[i] = out_ptrs[i];
        psx_mod_write_word(list_addr + 4u * (i + 1u), out_ptrs[i]);
    }
    psx_mod_write_word(list_addr, count);

    dst->cur_pvs = cur_pvs;
    dst->chunk_base = chunk_base;
    dst->num_cells = num_cells;
    dst->max_chunks = max_chunks;
    dst->dd_level = s_dd_level;
    dst->last_use = ++s_pvs_cache_clock;
    dst->count = count;
}

static void r4_on_render_chunks_end(struct CPUState *cpu, uint32_t address) {
    (void)cpu;
    (void)address;
    r4_set_gcs_gate(0);
}

/* ---- 3. Adjustable 3rd-Person Chase Camera Distance & Split-Screen FOV --- */
static int s_cam_z_target = 885;
static int s_cam_y_delta = -26;

static void r4_cam_apply_option(const char *val) {
    if (!val || strcmp(val, "wide") == 0) {
        s_cam_z_target = 885;
        s_cam_y_delta = -26;
    } else if (strcmp(val, "far") == 0) {
        s_cam_z_target = 810;
        s_cam_y_delta = -14;
    } else if (strcmp(val, "close") == 0) {
        s_cam_z_target = 650;
        s_cam_y_delta = 10;
    } else {
        s_cam_z_target = 720;
        s_cam_y_delta = 0;
    }
}

static int r4_cam_option_changed(const char *option_id, const char *value) {
    if (option_id && strcmp(option_id, "distance") == 0) {
        r4_cam_apply_option(value);
        return 1;
    }
    return 0;
}

static void r4_chase_cam_activate(void) {
    char dist[32];
    if (!psx_mod_option_value(R4_WS_PKG, R4_CAM_FEATURE, "distance",
                              dist, (uint32_t)sizeof(dist))) {
        strcpy(dist, "wide");
    }
    r4_cam_apply_option(dist);
}

static void r4_on_chase_cam_z(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (!cpu) return;

    uint32_t vp_mode = psx_mod_read_word(R4_ADDR_VIEWPORT_MODE);
    if (vp_mode == 2u || vp_mode == 3u) {
        /* 2-Player Horizontal Split-Screen: frame full car cleanly inside 128px pane. */
        /* Seed default in-game "Message:" language once guest boot init completes. */
    if (!s_lang_seeded &&
        s_cfg.in_game_language >= 0 && s_cfg.in_game_language <= 4 &&
        psx_mod_read_half(R4_ADDR_STATE_MAJOR) == 1u) {
        psx_mod_write_word(R4_ADDR_MSG_LANG, (uint32_t)s_cfg.in_game_language);
        s_lang_seeded = 1;
    }

    r4_apply_splitscreen_fov_to_ram();
        int32_t split_z = (int32_t)lround(720.0 * s_cfg.split_cam_dist);
        cpu->gpr[2] = (uint32_t)split_z;
        uint32_t y_addr = cpu->gpr[29] + 82u;
        int16_t cur_y = (int16_t)psx_mod_read_half(y_addr);
        psx_mod_write_half(y_addr, (uint16_t)(cur_y + 92));
        return;
    }

    if (s_cam_z_target == 720 && s_cam_y_delta == 0) return;

    cpu->gpr[2] = (uint32_t)s_cam_z_target;
    if (s_cam_y_delta != 0) {
        uint32_t y_addr = cpu->gpr[29] + 82u;
        int16_t cur_y = (int16_t)psx_mod_read_half(y_addr);
        psx_mod_write_half(y_addr, (uint16_t)(cur_y + s_cam_y_delta));
    }
}

/* ---- 4. European Menu Controls Feature Hook (lightweight sync) ---------- */
static void r4_eu_menus_activate(void) {
    r4_reload_remap_config(1);
}

PSX_MOD_CONSTRUCTOR(r4_register_widescreen_plugin) {
    r4_seed_default_settings_if_missing();

#if defined(RECOMP_LAUNCHER)
    s_base_menu = recomp_ui_psx_menu_provider();
    if (s_base_menu) {
        (void)psx_menu_set_provider(&s_r4_menu_provider);
    }
#endif
    /* 1. Native Widescreen + Core Step 2 Hooks */
    (void)psx_mod_register_activation_plugin(
        "sces-01706.widescreen", r4_widescreen_activate);
    (void)psx_mod_register_vblank_plugin(
        "sces-01706.widescreen", r4_on_vblank);
    (void)psx_mod_register_function_entry_plugin(
        "sces-01706.widescreen", 0x80033BE4u, r4_on_driving_tick);
    (void)psx_mod_register_session_reset_plugin(
        "sces-01706.widescreen", r4_core_state_reset);
    (void)psx_mod_register_savestate_plugin(
        "sces-01706.widescreen", r4_core_state_reset);

    /* 2. 2x Original Draw Distance (1P only) */
    (void)psx_mod_register_activation_plugin(
        "sces-01706.draw-distance", r4_draw_distance_activate);
    (void)psx_mod_register_option_changed_plugin(
        "sces-01706.draw-distance", r4_dd_option_changed);
    (void)psx_mod_register_function_entry_plugin(
        "sces-01706.draw-distance", 0x80060C70u, r4_on_render_chunks);
    (void)psx_mod_register_instruction_plugin(
        "sces-01706.draw-distance", 0x80060D04u, 0x8C8A00D8u, r4_on_render_chunks_end);
    (void)psx_mod_register_session_reset_plugin(
        "sces-01706.draw-distance", r4_dd_reset);
    (void)psx_mod_register_savestate_plugin(
        "sces-01706.draw-distance", r4_dd_reset);

    /* 3. Adjustable 3rd-Person Chase Camera + Split-Screen FOV */
    (void)psx_mod_register_activation_plugin(
        "sces-01706.chase-camera", r4_chase_cam_activate);
    (void)psx_mod_register_option_changed_plugin(
        "sces-01706.chase-camera", r4_cam_option_changed);
    (void)psx_mod_register_instruction_plugin(
        "sces-01706.chase-camera", 0x80033EB4u, 0xA7A20054u, r4_on_chase_cam_z);

    /* 4. European Menu Controls */
    (void)psx_mod_register_activation_plugin(
        "sces-01706.eu-menus", r4_eu_menus_activate);
}
