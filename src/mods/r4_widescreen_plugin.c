#include "cpu_state.h"
#include "mod_plugins.h"
#include "psx_menu_host.h"
#include "psx_sdl.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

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

    static const wchar_t kSettingsName[] = L"settings.toml";
    if ((size_t)(slash + 1 - exe_path) + (sizeof(kSettingsName) / sizeof(wchar_t)) >= MAX_PATH) {
        return;
    }
    wcscat(exe_path, kSettingsName);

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
        "render_thread = false\n"
        "present_thread = false\n"
        "frame_generation = false\n"
        "vsync = \"immediate\"\n"
        "frame_interpolation = false\n"
        "frame_interpolation_fps = 0\n"
        "base_aspect = \"16:9\"\n"
        "aspect_ratio = \"4:3\"\n"
        "internal_resolution = \"4x\"\n"
        "antialiasing_mode = \"off\"\n"
        "bloom = 0\n"
        "post_shader = \"\"\n"
        "fmv_chroma_smoothing = true\n"
        "texture_lod = \"mipmap\"\n"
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
        "\n"
        "[audio]\n"
        "volume = 100\n"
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

/* ---- 1. Native Widescreen (4:3 - 32:9) ----------------------------------- */
static void r4_widescreen_activate(void) {
    char aspect[32];
    if (!psx_mod_option_value(R4_WS_PKG, R4_WS_FEATURE, "aspect",
                              aspect, (uint32_t)sizeof(aspect))) {
        strcpy(aspect, "Fit");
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

/* ---- Shared Race State Globals (SCES_017.06) ----------------------------- */
/* Race struct at 0x800AC650:
 *   +136 (0x800AC6D8): active race frame clock (stops when paused / in menus)
 *   +144 (0x800AC6E0): pause flag (0 = active driving, 1 = Start pause menu)
 *   +1224 (0x800ACB18): replay/demo flag (0 = player control, != 0 = replay)
 */
#define R4_ADDR_RACE_CLOCK 0x800AC6D8u
#define R4_ADDR_PAUSE_FLAG 0x800AC6E0u
#define R4_ADDR_REPLAY_FLAG 0x800ACB18u

/* ---- 2. 2x Original Draw Distance (Anti Pop-in) -------------------------- */
/* SCES_017.06 PVS & chunk geometry globals:
 *   0x8010E290: visible chunk count + 255 pointers at 0x8010E294..0x8010E68C
 *   0x800F39A4: total track cells
 *   0x800F3820: PVS pointer table [num_cells * 8 octants]
 *   0x800F2EB4: chunk descriptor base (80 bytes per chunk)
 *   0x800ADAD0: current camera PVS entry pointer
 *   0x1F80005C: LOD / far distance cutoff halfword (-1 in rear-view mirror pass)
 */
#define R4_VIS_LIST_PHYS     0x0010E290u
#define R4_MAX_VIS_CHUNKS    255u
#define R4_ADDR_NUM_CELLS    0x800F39A4u
#define R4_ADDR_PVS_TABLE    0x800F3820u
#define R4_ADDR_CHUNK_BASE   0x800F2EB4u
#define R4_ADDR_CUR_PVS      0x800ADAD0u
#define R4_ADDR_LOD_CUTOFF   0x1F80005Cu

static int s_dd_level = 1; /* 0 = clamp_only, 1 = double (~2x original max) */

/* 4-slot LRU multi-viewport PVS cache (prevents P1/P2 thrashing in 2P split-screen). */
#define R4_PVS_CACHE_SLOTS 4
typedef struct R4PvsCacheSlot {
    uint32_t cur_pvs;
    uint32_t chunk_base;
    uint32_t num_cells;
    int dd_level;
    int split_screen;
    uint32_t last_use;
    uint32_t count;
    uint32_t ptrs[R4_MAX_VIS_CHUNKS];
} R4PvsCacheSlot;

static R4PvsCacheSlot s_pvs_cache[R4_PVS_CACHE_SLOTS];
static uint32_t s_pvs_cache_clock = 0u;
static uint32_t s_dd_last_race_clk = 0xFFFFFFFFu;
static uint32_t s_dd_views_in_clk = 0u;
static int s_dd_is_split_screen = 0;
static int s_gcs_gate_open = 0;

static void r4_set_gcs_gate(int open) {
    int want = open ? 1 : 0;
    if (s_gcs_gate_open != want) {
        s_gcs_gate_open = want;
        psx_mod_set_guest_cycle_scale_gate(want);
    }
}

static void r4_dd_reset(void) {
    memset(s_pvs_cache, 0, sizeof(s_pvs_cache));
    s_pvs_cache_clock = 0u;
    s_dd_last_race_clk = 0xFFFFFFFFu;
    s_dd_views_in_clk = 0u;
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
    if (!cpu || s_dd_level <= 0) return;

    /* Rear-view mirror pass sets 0x1F80005C to -1 (0xFFFF). Skip expansion there. */
    int16_t lod_dist = (int16_t)psx_mod_read_half(R4_ADDR_LOD_CUTOFF);
    if (lod_dist < 0) return;

    /* Detect 2-player split-screen (>= 2 camera passes per race clock tick). */
    uint32_t race_clk = psx_mod_read_word(R4_ADDR_RACE_CLOCK);
    if (race_clk != s_dd_last_race_clk) {
        if (s_dd_last_race_clk != 0xFFFFFFFFu) {
            s_dd_is_split_screen = (s_dd_views_in_clk >= 2u) ? 1 : 0;
        }
        s_dd_last_race_clk = race_clk;
        s_dd_views_in_clk = 1u;
    } else {
        ++s_dd_views_in_clk;
        if (s_dd_views_in_clk >= 2u) {
            s_dd_is_split_screen = 1;
        }
    }

    /* Scope 2x guest cycle scale strictly to 2P split-screen chunk rendering
     * (0x80060C70..0x80060D04). 1-Player stays 100% at faithful 1x clock. */
    r4_set_gcs_gate(s_dd_is_split_screen ? 1 : 0);

    /* Raise distant building LOD cutoff (~2x original in 1P, balanced in 2P split-screen). */
    psx_mod_write_half(R4_ADDR_LOD_CUTOFF,
                       (uint16_t)(s_dd_is_split_screen ? 9500u : 12000u));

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

    /* Fast path: check 4-slot LRU PVS cache (keeps P1 and P2 cached simultaneously). */
    if (cur_pvs != 0u) {
        for (int s = 0; s < R4_PVS_CACHE_SLOTS; ++s) {
            R4PvsCacheSlot *slot = &s_pvs_cache[s];
            if (slot->count > 0u &&
                slot->cur_pvs == cur_pvs &&
                slot->chunk_base == chunk_base &&
                slot->num_cells == num_cells &&
                slot->dd_level == s_dd_level &&
                slot->split_screen == s_dd_is_split_screen) {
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

    uint32_t max_chunks = s_dd_is_split_screen ? 48u : 72u;
    if (count > max_chunks) {
        /* Keep game's native list as-is if already larger than target cap. */
        return;
    }

    /* O(1) deduplication bitset for chunk_id < 512. */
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

    uint32_t max_radius = s_dd_is_split_screen ? 4u : 6u;
    /* Forward cone octants {0, +1, -1} (covers full 32:9 view & wide curves at ~2x original depth). */
    static const int8_t kPass0Octs[3] = {0, 1, -1};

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

        for (uint32_t ci = 0u; ci < n_cells && count < max_chunks; ++ci) {
            uint32_t cell = cells[ci];
            for (int oi = 0; oi < 3 && count < max_chunks; ++oi) {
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
    dst->dd_level = s_dd_level;
    dst->split_screen = s_dd_is_split_screen;
    dst->last_use = ++s_pvs_cache_clock;
    dst->count = count;
}

static void r4_on_render_chunks_end(struct CPUState *cpu, uint32_t address) {
    (void)cpu;
    (void)address;
    r4_set_gcs_gate(0);
}

/* ---- 3. Adjustable 3rd-Person Chase Camera Distance ---------------------- */
/* SCES_017.06 UpdatePlayerCamera (0x80033BE4):
 *   - Branch 0x80033C1C..0x80033DA8: 1st-person view (untouched)
 *   - Branch 0x80033DAC..0x80033F20: 3rd-person chase cam
 *   - 0x80033EAC: addiu v0, zero, 720  (chase Z distance)
 *   - 0x80033EB4: sh v0, 84(sp)        (word 0xA7A20054; local Y is at 82(sp))
 */
static int s_cam_z_target = 810;
static int s_cam_y_delta = -14;

static void r4_cam_apply_option(const char *val) {
    if (!val || strcmp(val, "far") == 0) {
        s_cam_z_target = 810;
        s_cam_y_delta = -14;
    } else if (strcmp(val, "wide") == 0) {
        s_cam_z_target = 885;
        s_cam_y_delta = -26;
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
        strcpy(dist, "far");
    }
    r4_cam_apply_option(dist);
}

static void r4_on_chase_cam_z(struct CPUState *cpu, uint32_t address) {
    (void)address;
    if (!cpu) return;
    if (s_cam_z_target == 720 && s_cam_y_delta == 0) return;

    cpu->gpr[2] = (uint32_t)s_cam_z_target;
    if (s_cam_y_delta != 0) {
        uint32_t y_addr = cpu->gpr[29] + 82u;
        int16_t cur_y = (int16_t)psx_mod_read_half(y_addr);
        psx_mod_write_half(y_addr, (uint16_t)(cur_y + s_cam_y_delta));
    }
}

/* ---- 4. European Menu Controls (X = Confirm, Circle = Cancel) ------------ */
static uint32_t s_vblank_tick = 0;
static uint32_t s_last_driving_tick = 0;
static uint32_t s_prev_race_clock = 0;
static int s_driving_seen = 0;

static void r4_on_vblank(void) {
    ++s_vblank_tick;
    uint32_t race_clock = psx_mod_read_word(R4_ADDR_RACE_CLOCK);
    if (race_clock != 0u && race_clock != s_prev_race_clock) {
        s_prev_race_clock = race_clock;
        s_last_driving_tick = s_vblank_tick;
        s_driving_seen = 1;
    } else if (race_clock == 0u ||
               (s_driving_seen && (uint32_t)(s_vblank_tick - s_last_driving_tick) > 16u)) {
        s_dd_is_split_screen = 0;
        s_dd_last_race_clk = 0xFFFFFFFFu;
        s_dd_views_in_clk = 0u;
    }
    /* Defensive reset: cycle-scale gate must never stay open outside 0x80060C70..0x80060D04. */
    r4_set_gcs_gate(0);
}

static void r4_on_driving_tick(struct CPUState *cpu, uint32_t address) {
    (void)cpu;
    (void)address;
    s_last_driving_tick = s_vblank_tick;
    s_driving_seen = 1;
}

static void r4_eu_menus_reset(void) {
    s_driving_seen = 0;
    s_vblank_tick = 0;
    s_last_driving_tick = 0;
    s_prev_race_clock = 0;
    s_gcs_gate_open = 0;
    psx_mod_set_guest_cycle_scale_gate(0);
}

static int r4_pad_transform(const PSXModPadFrame *frame, PSXModPadOutput *out) {
    (void)frame;
    if (!out) return 0;

    uint32_t paused = psx_mod_read_word(R4_ADDR_PAUSE_FLAG);
    uint32_t is_replay = psx_mod_read_word(R4_ADDR_REPLAY_FLAG);

    /* Active unpaused player driving (including 3-2-1-GO countdown): keep X = Accelerate. */
    if (s_driving_seen &&
        (uint32_t)(s_vblank_tick - s_last_driving_tick) <= 3u &&
        paused == 0u &&
        is_replay == 0u) {
        return 0;
    }

    if (out->type != PSX_MOD_PAD_DIGITAL &&
        out->type != PSX_MOD_PAD_DUALSHOCK) {
        return 0;
    }

    /* Swap Circle (bit 13) and Cross (bit 14) in all menus & pause menu. */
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

static void r4_eu_menus_activate(void) {
    r4_eu_menus_reset();
    (void)psx_mod_set_pad_transform(0u, &s_r4_pad_transform);
    (void)psx_mod_set_pad_transform(1u, &s_r4_pad_transform);
}

PSX_MOD_CONSTRUCTOR(r4_register_widescreen_plugin) {
    r4_seed_default_settings_if_missing();

#if defined(RECOMP_LAUNCHER)
    s_base_menu = recomp_ui_psx_menu_provider();
    if (s_base_menu) {
        (void)psx_menu_set_provider(&s_r4_menu_provider);
    }
#endif
    /* 1. Native Widescreen */
    (void)psx_mod_register_activation_plugin(
        "sces-01706.widescreen", r4_widescreen_activate);

    /* 2. 2x Original Draw Distance */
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

    /* 3. Adjustable 3rd-Person Chase Camera */
    (void)psx_mod_register_activation_plugin(
        "sces-01706.chase-camera", r4_chase_cam_activate);
    (void)psx_mod_register_option_changed_plugin(
        "sces-01706.chase-camera", r4_cam_option_changed);
    (void)psx_mod_register_instruction_plugin(
        "sces-01706.chase-camera", 0x80033EB4u, 0xA7A20054u, r4_on_chase_cam_z);

    /* 4. European Menu Controls */
    (void)psx_mod_register_activation_plugin(
        "sces-01706.eu-menus", r4_eu_menus_activate);
    (void)psx_mod_register_vblank_plugin(
        "sces-01706.eu-menus", r4_on_vblank);
    (void)psx_mod_register_function_entry_plugin(
        "sces-01706.eu-menus", 0x800452CCu, r4_on_driving_tick);
    (void)psx_mod_register_function_entry_plugin(
        "sces-01706.eu-menus", 0x80033BE4u, r4_on_driving_tick);
    (void)psx_mod_register_session_reset_plugin(
        "sces-01706.eu-menus", r4_eu_menus_reset);
    (void)psx_mod_register_savestate_plugin(
        "sces-01706.eu-menus", r4_eu_menus_reset);
}
