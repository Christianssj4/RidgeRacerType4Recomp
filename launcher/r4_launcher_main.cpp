#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlwapi.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "WebView2.h"
#include "json11.hpp"
#include <SDL3/SDL.h>

namespace fs = std::filesystem;

namespace {

constexpr int kBaseWidth = 1040;
constexpr int kBaseHeight = 650;
constexpr UINT_PTR kTimerPadPoll = 1001;
constexpr UINT_PTR kTimerWinDrag = 1002;
constexpr UINT_PTR kTimerSelfTest = 1003;

using CreateCoreWebView2EnvWithOptionsFn = HRESULT(STDAPICALLTYPE*)(
    PCWSTR browserExecutableFolder,
    PCWSTR userDataFolder,
    ICoreWebView2EnvironmentOptions* environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* environmentCreatedHandler);

struct PadInfo {
    int index = 0;
    SDL_JoystickID id = 0;
    std::string guid;
    std::string name;
    std::string kind = "hid";
    bool is_gamepad = false;
};

struct PadStatus {
    bool connected = false;
    int count = 0;
    std::string name = "Nessun controller";
    std::string kind = "none";
    std::string detail = "Nessun controller rilevato";
    std::vector<PadInfo> devices;
};

struct LauncherApp {
    HWND hwnd = nullptr;
    HMODULE wv2_loader = nullptr;
    ICoreWebView2Environment* env = nullptr;
    ICoreWebView2Controller* controller = nullptr;
    ICoreWebView2* webview = nullptr;

    fs::path exe_dir;
    fs::path project_root;
    fs::path launcher_dir;
    fs::path cars_remap_path;
    fs::path cars_remap_mirror_path;
    fs::path settings_toml_path;
    fs::path webview_udf;

    std::string disc_cue_path;
    PadStatus pad;

    bool dragging = false;
    POINT drag_start_cursor{};
    RECT drag_start_rect{};

    bool self_test = false;
    std::wstring self_test_png;
    bool self_test_triggered = false;
    bool dump_controllers = false;
    bool direct_play = false;
    bool ignore_dev_fallback = false;
    std::string cli_disc_path;
};

static LauncherApp g_app;

static std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &out[0], len, nullptr, nullptr);
    return out;
}

static std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out((size_t)len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], len);
    return out;
}

static std::string ReadFileUtf8(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static bool WriteFileAtomicUtf8(const fs::path& p, const std::string& content) {
    std::error_code ec;
    if (p.has_parent_path()) {
        fs::create_directories(p.parent_path(), ec);
    }
    fs::path tmp = p;
    tmp += L".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(content.data(), (std::streamsize)content.size());
        if (!out.good()) return false;
    }
    if (!MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

static std::string ForwardSlashes(fs::path p) {
    std::string s = WideToUtf8(p.lexically_normal().wstring());
    for (char& ch : s) if (ch == '\\') ch = '/';
    return s;
}
static std::string FormatLocalTimeHHMMSS() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
    return std::string(buf);
}

static json11::Json DefaultCarsRemapJson() {
    return json11::Json::object{
        {"version", "0.2.0"},
        {"launcher_theme", "pac"},
        {"renderer", json11::Json::object{
            {"native_pc_renderer", true},
            {"perspective_correct_textures", true},
            {"ntsc_60fps_it_text", true},
            {"in_game_language", "it"},
            {"ultrawide_anchor", true},
            {"safe_margin_px", 32},
            {"splitscreen_cam_distance", 1.15},
            {"splitscreen_cam_fov", 68}
        }},
        {"controls", json11::Json::object{
            {"fix_gp_cross_circle", true},
            {"parallel_l2_r2_triggers", true},
            {"dualsense_adaptive_triggers", false}
        }},
        {"cars", json11::Json::object{
            {"crossover_pack_enabled", false},
            {"apply_team_tint", false},
            {"cover_full_grand_prix", true}
        }},
        {"audio", json11::Json::object{
            {"pre_race_selector_enabled", true},
            {"hide_copyright_tracks_in_streamer_mode", true}
        }},
        {"system", json11::Json::object{
            {"fullscreen", 1},
            {"window_width", 1920},
            {"aspect", "16:9"},
            {"internal_resolution", "4x"},
            {"vsync", "immediate"},
            {"hd_textures", true},
            {"texture_filtering", "xbr"},
            {"texture_lod", "off"},
            {"anisotropic_filtering", 8},
            {"antialiasing_mode", "fxaa"},
            {"upscaler", "fsr1"},
            {"dithering", "fine"},
            {"crt_filter", "raw"},
            {"pgxp_seam", "fine"},
            {"draw_distance", "double"},
            {"chase_camera", "wide"},
            {"fps_osd", true},
            {"fast_boot", true},
            {"p1_device", "auto"},
            {"p2_device", "auto"},
            {"pad_mode", "analog"},
            {"p1_mode", "analog"},
            {"p2_mode", "analog"},
            {"rumble", true},
            {"deadzone_pct", 10},
            {"volume", 100},
            {"spu_hq", true},
            {"buffer_ms", 45},
            {"memcard1", true},
            {"memcard2", true}
        }}
    };
}

static json11::Json MergeJsonObjects(const json11::Json& base, const json11::Json& over) {
    if (!base.is_object() || !over.is_object()) return over.is_null() ? base : over;
    json11::Json::object out = base.object_items();
    for (const auto& kv : over.object_items()) {
        auto it = out.find(kv.first);
        if (it != out.end() && it->second.is_object() && kv.second.is_object()) {
            it->second = MergeJsonObjects(it->second, kv.second);
        } else if (it != out.end() && it->second.is_bool() && kv.second.is_string()) {
            const std::string& s = kv.second.string_value();
            if (s == "true") it->second = true;
            else if (s == "false") it->second = false;
            else it->second = kv.second;
        } else if (it != out.end() && it->second.is_number() && kv.second.is_string()) {
            char* end = nullptr;
            double v = std::strtod(kv.second.string_value().c_str(), &end);
            if (end != kv.second.string_value().c_str() && *end == '\0') {
                it->second = (it->second.int_value() == it->second.number_value() && kv.second.string_value().find('.') == std::string::npos)
                    ? json11::Json((int)v) : json11::Json(v);
            } else {
                it->second = kv.second;
            }
        } else {
            out[kv.first] = kv.second;
        }
    }
    return json11::Json(out);
}

static json11::Json LoadCarsRemapJson() {
    json11::Json base = DefaultCarsRemapJson();
    std::string raw = ReadFileUtf8(g_app.cars_remap_path);
    if (raw.empty() && !g_app.cars_remap_mirror_path.empty()) {
        raw = ReadFileUtf8(g_app.cars_remap_mirror_path);
    }
    if (raw.empty()) return base;
    std::string err;
    auto parsed = json11::Json::parse(raw, err);
    if (!err.empty() || !parsed.is_object()) {
        return base;
    }
    if (parsed["disc_cue_path"].is_string() && !parsed["disc_cue_path"].string_value().empty()) {
        g_app.disc_cue_path = parsed["disc_cue_path"].string_value();
    }
    return MergeJsonObjects(base, parsed);
}

static std::string PrettyJson(const json11::Json& j, int indent = 0) {
    const std::string pad((size_t)indent * 2, ' ');
    const std::string pad_in((size_t)(indent + 1) * 2, ' ');
    if (j.is_object()) {
        const auto& obj = j.object_items();
        if (obj.empty()) return "{}";
        std::string out = "{\n";
        size_t idx = 0;
        for (const auto& kv : obj) {
            out += pad_in + json11::Json(kv.first).dump() + ": " + PrettyJson(kv.second, indent + 1);
            if (++idx < obj.size()) out += ",";
            out += "\n";
        }
        out += pad + "}";
        return out;
    }
    if (j.is_array()) {
        const auto& arr = j.array_items();
        if (arr.empty()) return "[]";
        std::string out = "[\n";
        for (size_t i = 0; i < arr.size(); ++i) {
            out += pad_in + PrettyJson(arr[i], indent + 1);
            if (i + 1 < arr.size()) out += ",";
            out += "\n";
        }
        out += pad + "]";
        return out;
    }
    return j.dump();
}

static std::vector<PadInfo> DetectControllers();

static void SyncSettingsToml(const json11::Json& cfg) {
    const bool native_pc = cfg["renderer"]["native_pc_renderer"].is_bool()
        ? cfg["renderer"]["native_pc_renderer"].bool_value() : true;
    const bool persp_tex = cfg["renderer"]["perspective_correct_textures"].is_bool()
        ? cfg["renderer"]["perspective_correct_textures"].bool_value() : true;
    const auto& sys = cfg["system"];
    const int fullscreen = sys["fullscreen"].is_number() ? sys["fullscreen"].int_value() : 1;
    const int win_w = sys["window_width"].is_number() ? sys["window_width"].int_value() : 1920;
    const std::string vsync = sys["vsync"].is_string() ? sys["vsync"].string_value() : "immediate";
    const std::string int_res = sys["internal_resolution"].is_string() ? sys["internal_resolution"].string_value() : "4x";
    const std::string tex_filter = sys["texture_filtering"].is_string() ? sys["texture_filtering"].string_value() : "xbr";
    const std::string tex_lod = sys["texture_lod"].is_string() ? sys["texture_lod"].string_value() : "off";
    const int aniso = sys["anisotropic_filtering"].is_number() ? sys["anisotropic_filtering"].int_value() : 8;
    const std::string aa_mode = sys["antialiasing_mode"].is_string() ? sys["antialiasing_mode"].string_value() : "fxaa";
    const std::string upscaler = sys["upscaler"].is_string() ? sys["upscaler"].string_value() : "fsr1";
    const std::string dithering = sys["dithering"].is_string() ? sys["dithering"].string_value() : "fine";
    const std::string crt_filter = sys["crt_filter"].is_string() ? sys["crt_filter"].string_value() : "raw";
    const bool scanlines = sys["scanlines"].is_bool() ? sys["scanlines"].bool_value() : false;
    const std::string fmv_filter = sys["fmv_filter"].is_string() ? sys["fmv_filter"].string_value() : "bicubic";
    const std::string pgxp_seam = sys["pgxp_seam"].is_string() ? sys["pgxp_seam"].string_value() : (native_pc ? "fine" : "off");
    const bool fast_boot = sys["fast_boot"].is_bool() ? sys["fast_boot"].bool_value() : true;
    const int volume = sys["volume"].is_number() ? sys["volume"].int_value() : 100;
    const bool spu_hq = sys["spu_hq"].is_bool() ? sys["spu_hq"].bool_value() : true;
    const int buffer_ms = sys["buffer_ms"].is_number() ? sys["buffer_ms"].int_value() : 45;
    const bool mc1 = sys["memcard1"].is_bool() ? sys["memcard1"].bool_value() : true;
    const bool mc2 = sys["memcard2"].is_bool() ? sys["memcard2"].bool_value() : true;
    const bool rewind_on = sys["rewind"].is_bool() ? sys["rewind"].bool_value() : false;
    const int ff_speed = sys["fast_forward_speed"].is_number() ? sys["fast_forward_speed"].int_value() : 3;

    const std::string p1_mode = sys["p1_mode"].is_string() ? sys["p1_mode"].string_value()
        : (sys["pad_mode"].is_string() ? sys["pad_mode"].string_value() : "analog");
    const std::string p2_mode = sys["p2_mode"].is_string() ? sys["p2_mode"].string_value() : p1_mode;
    const int p1_dz_pct = sys["p1_deadzone_pct"].is_number() ? sys["p1_deadzone_pct"].int_value()
        : (sys["deadzone_pct"].is_number() ? sys["deadzone_pct"].int_value() : 10);
    const int p2_dz_pct = sys["p2_deadzone_pct"].is_number() ? sys["p2_deadzone_pct"].int_value() : p1_dz_pct;
    const int p1_dz_raw = (int)((p1_dz_pct * 32767 + 50) / 100);
    const int p2_dz_raw = (int)((p2_dz_pct * 32767 + 50) / 100);
    const bool rumble_on = sys["rumble"].is_bool() ? sys["rumble"].bool_value() : true;

    std::string p1_dev = sys["p1_device"].is_string() ? sys["p1_device"].string_value() : "auto";
    std::string p2_dev = sys["p2_device"].is_string() ? sys["p2_device"].string_value() : "auto";
    const auto pads = DetectControllers();
    if (p1_dev == "auto") {
        p1_dev = !pads.empty() ? (pads[0].guid.empty() ? "gamepad" : pads[0].guid) : "keyboard";
    }
    if (p2_dev == "auto") {
        if (pads.size() >= 2) {
            p2_dev = pads[1].guid.empty() ? "gamepad" : pads[1].guid;
        } else if (pads.size() == 1 && p1_dev == "keyboard") {
            p2_dev = pads[0].guid.empty() ? "gamepad" : pads[0].guid;
        } else {
            p2_dev = "none";
        }
    }

    const std::string saves_dir = ForwardSlashes(g_app.exe_dir / L"saves");
    const std::string card1 = ForwardSlashes(g_app.exe_dir / L"saves" / L"card1.mcd");
    const std::string card2 = ForwardSlashes(g_app.exe_dir / L"saves" / L"card2.mcd");
    std::string disc_fwd = g_app.disc_cue_path;
    for (char& ch : disc_fwd) if (ch == '\\') ch = '/';

    std::ostringstream os;
    os << "# psxrecomp - impostazioni Ridge Racer Type 4 (Europe) v0.2.0\n"
       << "settings_format = 2\n\n"
       << "[video]\n"
       << "renderer = \"opengl\"\n"
       << "window_width = " << win_w << "\n"
       << "fast_boot = " << (fast_boot ? "true" : "false") << "\n"
       << "fullscreen = " << fullscreen << "\n"
       << "render_thread = true\n"
       << "present_thread = false\n"
       << "frame_generation = false\n"
       << "vsync = \"" << vsync << "\"\n"
       << "frame_interpolation = false\n"
       << "frame_interpolation_fps = 0\n"
       << "base_aspect = \"16:9\"\n"
       << "aspect_ratio = \"4:3\"\n"
       << "internal_resolution = \"" << int_res << "\"\n"
       << "antialiasing_mode = \"" << aa_mode << "\"\n"
       << "upscaler = \"" << upscaler << "\"\n"
       << "bloom = 0\n"
       << "post_shader = \"\"\n"
       << "fmv_chroma_smoothing = true\n"
       << "texture_lod = \"" << tex_lod << "\"\n"
       << "anisotropic_filtering = " << aniso << "\n"
       << "accurate_blending = true\n"
       << "dithering = \"" << dithering << "\"\n"
       << "crt_filter = \"" << crt_filter << "\"\n"
       << "scanlines = " << (scanlines ? "true" : "false") << "\n"
       << "antialiasing = true\n"
       << "texture_filtering = \"" << tex_filter << "\"\n"
       << "fmv_filter = \"" << fmv_filter << "\"\n"
       << "dynamic_resolution = false\n"
       << "dynamic_resolution_min = \"2x\"\n"
       << "supersample = 1\n"
       << "geometry_correction = " << (native_pc ? "true" : "false") << "\n"
       << "perspective_texturing = " << ((native_pc && persp_tex) ? "true" : "false") << "\n"
       << "pgxp_cpu_mode = false\n"
       << "pgxp_preserve_projection = " << (native_pc ? "true" : "false") << "\n"
       << "pgxp_color_correction = " << (native_pc ? "true" : "false") << "\n"
       << "pgxp_seam = \"" << pgxp_seam << "\"\n\n"
       << "[audio]\n"
       << "volume = " << volume << "\n"
       << "spu_hq = " << (spu_hq ? "true" : "false") << "\n"
       << "buffer_ms = " << buffer_ms << "\n\n"
       << "[assist]\n"
       << "rewind = " << (rewind_on ? "true" : "false") << "\n"
       << "fast_forward_speed = " << ff_speed << "\n\n"
       << "[launcher]\n"
       << "skip_launcher = false\n\n";
    if (!disc_fwd.empty()) {
        os << "[disc]\npath = \"" << disc_fwd << "\"\n\n";
    }
    os << "[memcard]\n"
       << "dir = \"" << saves_dir << "\"\n"
       << "card1 = \"" << card1 << "\"\n"
       << "card2 = \"" << card2 << "\"\n"
       << "enable1 = " << (mc1 ? "true" : "false") << "\n"
       << "enable2 = " << (mc2 ? "true" : "false") << "\n\n"
       << "[controller]\n"
       << "p1_device = \"" << p1_dev << "\"\n"
       << "p1_mode = \"" << p1_mode << "\"\n"
       << "p1_deadzone = " << p1_dz_raw << "\n"
       << "p2_device = \"" << p2_dev << "\"\n"
       << "p2_mode = \"" << p2_mode << "\"\n"
       << "p2_deadzone = " << p2_dz_raw << "\n"
       << "rumble = " << (rumble_on ? "true" : "false") << "\n"
       << "multitap = false\n"
       << "multitap_analog = false\n"
       << "deadzone = " << p1_dz_raw << "\n\n"
       << "[localization]\n"
       << "language = \"it\"\n";

    (void)WriteFileAtomicUtf8(g_app.settings_toml_path, os.str());
}

static void SyncModsStateToml(const json11::Json& cfg) {
    const auto& sys = cfg["system"];
    const bool hd_tex = sys["hd_textures"].is_bool() ? sys["hd_textures"].bool_value() : true;
    const bool fps_osd = sys["fps_osd"].is_bool() ? sys["fps_osd"].bool_value() : true;
    const std::string aspect = sys["aspect"].is_string() ? sys["aspect"].string_value() : "16:9";
    const std::string draw_dist = sys["draw_distance"].is_string() ? sys["draw_distance"].string_value() : "double";
    const std::string chase_cam = sys["chase_camera"].is_string() ? sys["chase_camera"].string_value() : "wide";
    const bool fix_gp = cfg["controls"]["fix_gp_cross_circle"].is_bool()
        ? cfg["controls"]["fix_gp_cross_circle"].bool_value() : true;
    const bool par_trig = cfg["controls"]["parallel_l2_r2_triggers"].is_bool()
        ? cfg["controls"]["parallel_l2_r2_triggers"].bool_value() : true;
    const bool eu_menus = fix_gp || par_trig;

    std::ostringstream os;
    os << "format_version = 2\n\n"
       << "[[package]]\nid = \"psx.presentation.fps-counter\"\n\n"
       << "[[package]]\nid = \"sces-01706.enhancement.hd-textures\"\nversion = \"1.0.0\"\n\n"
       << "[[package]]\nid = \"sces-01706.enhancement.widescreen\"\nversion = \"1.0.0\"\n\n"
       << "[[feature]]\npackage_id = \"psx.presentation.fps-counter\"\nid = \"fps-counter\"\nenabled = "
       << (fps_osd ? "true" : "false") << "\n\n"
       << "[[feature]]\npackage_id = \"sces-01706.enhancement.hd-textures\"\nid = \"hd-textures\"\nenabled = "
       << (hd_tex ? "true" : "false") << "\n[feature.values]\ndump = \"false\"\nreplacements = \"true\"\n\n"
       << "[[feature]]\npackage_id = \"sces-01706.enhancement.widescreen\"\nid = \"chase-camera\"\nenabled = true\n"
       << "[feature.values]\ndistance = \"" << chase_cam << "\"\n\n"
       << "[[feature]]\npackage_id = \"sces-01706.enhancement.widescreen\"\nid = \"draw-distance\"\nenabled = true\n"
       << "[feature.values]\nlevel = \"" << draw_dist << "\"\n\n"
       << "[[feature]]\npackage_id = \"sces-01706.enhancement.widescreen\"\nid = \"eu-menus\"\nenabled = "
       << (eu_menus ? "true" : "false") << "\n\n"
       << "[[feature]]\npackage_id = \"sces-01706.enhancement.widescreen\"\nid = \"widescreen\"\nenabled = true\n"
       << "[feature.values]\naspect = \"" << aspect << "\"\n";

    (void)WriteFileAtomicUtf8(g_app.exe_dir / L"mods" / L"state.toml", os.str());
}

static bool SaveCarsRemapConfig(const json11::Json& payload) {
    json11::Json::object obj = payload.is_object() ? payload.object_items() : DefaultCarsRemapJson().object_items();
    obj["version"] = "0.2.0";
    if (!g_app.disc_cue_path.empty()) {
        obj["disc_cue_path"] = g_app.disc_cue_path;
    }
    std::string serialized = PrettyJson(json11::Json(obj)) + "\n";
    bool ok = WriteFileAtomicUtf8(g_app.cars_remap_path, serialized);
    if (!g_app.cars_remap_mirror_path.empty() &&
        g_app.cars_remap_mirror_path != g_app.cars_remap_path) {
        (void)WriteFileAtomicUtf8(g_app.cars_remap_mirror_path, serialized);
    }
    SyncSettingsToml(json11::Json(obj));
    SyncModsStateToml(json11::Json(obj));
    if (!g_app.disc_cue_path.empty()) {
        std::string disc_fwd = g_app.disc_cue_path;
        for (char& ch : disc_fwd) if (ch == '\\') ch = '/';
        (void)WriteFileAtomicUtf8(g_app.exe_dir / L"disc.cfg", disc_fwd + "\n");
    }
    return ok;
}

static void PostJsonToWeb(const json11::Json& msg) {
    if (!g_app.webview) return;
    std::wstring w = Utf8ToWide(msg.dump());
    g_app.webview->PostWebMessageAsJson(w.c_str());
}

static std::vector<PadInfo> DetectControllers() {
    SDL_PumpEvents();
    SDL_UpdateJoysticks();

    int count = 0;
    SDL_JoystickID* ids = SDL_GetJoysticks(&count);
    std::vector<PadInfo> list;
    if (ids && count > 0) {
        for (int i = 0; i < count; ++i) {
            SDL_JoystickID id = ids[i];
            Uint16 vid = SDL_GetJoystickVendorForID(id);
            Uint16 pid = SDL_GetJoystickProductForID(id);
            SDL_GamepadType gtype = SDL_GetGamepadTypeForID(id);
            const char* raw_name = SDL_GetJoystickNameForID(id);
            SDL_GUID guid = SDL_GetJoystickGUIDForID(id);
            char guid_str[40] = {};
            SDL_GUIDToString(guid, guid_str, sizeof(guid_str));

            PadInfo info;
            info.index = i;
            info.id = id;
            info.guid = guid_str;
            info.is_gamepad = SDL_IsGamepad(id);

            if (vid == 0x054C && (pid == 0x0CE6 || pid == 0x0DF2 || gtype == SDL_GAMEPAD_TYPE_PS5)) {
                info.name = "DualSense HID";
                info.kind = "dualsense";
            } else if (vid == 0x054C || gtype == SDL_GAMEPAD_TYPE_PS4 || gtype == SDL_GAMEPAD_TYPE_PS3) {
                info.name = "DualShock HID";
                info.kind = "dualshock";
            } else if (gtype == SDL_GAMEPAD_TYPE_XBOXONE || gtype == SDL_GAMEPAD_TYPE_XBOX360 || vid == 0x045E || vid == 0x20D6) {
                info.name = (raw_name && raw_name[0]) ? std::string(raw_name) : "Xbox / XInput";
                if (info.name.size() > 28) info.name = info.name.substr(0, 26) + "..";
                info.kind = "xinput";
            } else if (raw_name && raw_name[0]) {
                info.name = raw_name;
                if (info.name.size() > 28) info.name = info.name.substr(0, 26) + "..";
                info.kind = "hid";
            } else {
                info.name = "Controller HID";
                info.kind = "hid";
            }
            list.push_back(std::move(info));
        }
    }
    if (ids) SDL_free(ids);
    return list;
}

static PadStatus DetectController() {
    PadStatus st;
    st.devices = DetectControllers();
    st.count = (int)st.devices.size();
    if (st.count > 0) {
        st.connected = true;
        st.kind = st.devices[0].kind;
        if (st.count == 1) {
            st.name = st.devices[0].name;
            st.detail = "P1: " + st.devices[0].name + " (Collegato)";
        } else {
            st.name = std::to_string(st.count) + " Controller (2P Pronto)";
            st.detail = "P1: " + st.devices[0].name + " | P2: " + st.devices[1].name;
        }
    }
    return st;
}

static json11::Json PadStatusToJson(const PadStatus& st) {
    json11::Json::array arr;
    for (const auto& d : st.devices) {
        arr.push_back(json11::Json::object{
            {"index", d.index},
            {"guid", d.guid},
            {"name", d.name},
            {"kind", d.kind},
            {"is_gamepad", d.is_gamepad}
        });
    }
    return json11::Json::object{
        {"connected", st.connected},
        {"count", st.count},
        {"name", st.name},
        {"kind", st.kind},
        {"detail", st.detail},
        {"devices", arr}
    };
}

static void PollAndPushController(bool force) {
    PadStatus cur = DetectController();
    bool changed = force || cur.connected != g_app.pad.connected ||
                   cur.count != g_app.pad.count || cur.detail != g_app.pad.detail;
    if (changed) {
        g_app.pad = cur;
        PostJsonToWeb(json11::Json::object{
            {"action", "controller_update"},
            {"payload", PadStatusToJson(g_app.pad)}
        });
    }
}

static bool ContainsInsensitive(const std::string& hay, const char* needle) {
    if (!needle || !needle[0]) return false;
    std::string h = hay;
    std::string n = needle;
    for (char& c : h) c = (char)tolower((unsigned char)c);
    for (char& c : n) c = (char)tolower((unsigned char)c);
    return h.find(n) != std::string::npos;
}

static bool IsNTSCUsaDisc(const fs::path& p) {
    std::string name_u8 = WideToUtf8(p.filename().wstring());
    if (ContainsInsensitive(name_u8, "SLUS") || ContainsInsensitive(name_u8, "(USA)")) {
        return true;
    }
    if (_wcsicmp(p.extension().c_str(), L".cue") == 0) {
        std::string cue_txt = ReadFileUtf8(p);
        if (ContainsInsensitive(cue_txt, "SLUS") || ContainsInsensitive(cue_txt, "(USA)")) {
            return true;
        }
    }
    return false;
}

static std::wstring ReadLegacyDiscPath() {
    std::error_code ec;
    // 1. Check disc.cfg (v0.1.5 / psxrecomp sidecar)
    std::string disc_cfg = ReadFileUtf8(g_app.exe_dir / L"disc.cfg");
    if (!disc_cfg.empty()) {
        std::istringstream ss(disc_cfg);
        std::string line;
        while (std::getline(ss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
            size_t start = 0;
            while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) ++start;
            line = line.substr(start);
            if (line.empty()) continue;
            fs::path p = Utf8ToWide(line);
            if (p.is_relative()) p = g_app.exe_dir / p;
            if (fs::exists(p, ec)) return p.wstring();
            break;
        }
    }
    // 2. Check settings.toml [disc] path
    std::string st = ReadFileUtf8(g_app.settings_toml_path);
    if (!st.empty()) {
        std::istringstream ss(st);
        std::string line;
        bool in_disc = false;
        while (std::getline(ss, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
            if (line.empty()) continue;
            if (line.front() == '[') {
                in_disc = (line.find("[disc]") == 0);
                continue;
            }
            if (in_disc) {
                size_t eq = line.find('=');
                if (eq != std::string::npos) {
                    std::string k = line.substr(0, eq);
                    while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
                    if (k == "path") {
                        std::string v = line.substr(eq + 1);
                        size_t q1 = v.find('"');
                        size_t q2 = v.rfind('"');
                        if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1) {
                            std::string raw_p = v.substr(q1 + 1, q2 - q1 - 1);
                            fs::path p = Utf8ToWide(raw_p);
                            if (p.is_relative()) p = g_app.exe_dir / p;
                            if (fs::exists(p, ec)) return p.wstring();
                        }
                    }
                }
            }
        }
    }
    return {};
}

static std::wstring FindBestSces01706Cue() {
    const fs::path candidates[3] = {
        g_app.exe_dir / L"disc" / L"Ridge Racer Type 4 (Europe) (En,Fr,De,Es,It).cue",
        g_app.project_root / L"disc" / L"Ridge Racer Type 4 (Europe) (En,Fr,De,Es,It).cue",
        fs::path(L"F:/Users/DESKTOP-SIMKNUR/giochi emulatore/Ridge Racer Type 4 (Europe) (En,Fr,De,Es,It)/Ridge Racer Type 4 (Europe) (En,Fr,De,Es,It)/Ridge Racer Type 4 (Europe) (En,Fr,De,Es,It).cue")
    };
    const int limit = g_app.ignore_dev_fallback ? 2 : 3;
    for (int i = 0; i < limit; ++i) {
        std::error_code ec;
        if (fs::exists(candidates[i], ec)) return candidates[i].wstring();
    }
    const fs::path search_dirs[2] = { g_app.exe_dir / L"disc", g_app.project_root / L"disc" };
    for (const auto& dir : search_dirs) {
        std::error_code ec;
        if (!fs::exists(dir, ec)) continue;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            auto ext = entry.path().extension().wstring();
            if (_wcsicmp(ext.c_str(), L".cue") == 0 && !IsNTSCUsaDisc(entry.path())) {
                return entry.path().wstring();
            }
        }
    }
    return {};
}

static std::wstring FindDiscCuePath() {
    if (!g_app.disc_cue_path.empty()) {
        fs::path saved = Utf8ToWide(g_app.disc_cue_path);
        if (fs::exists(saved)) {
            if (IsNTSCUsaDisc(saved)) {
                std::wstring sces = FindBestSces01706Cue();
                if (!sces.empty()) return sces;
            }
            return saved.wstring();
        }
    }
    std::wstring legacy = ReadLegacyDiscPath();
    if (!legacy.empty()) {
        if (IsNTSCUsaDisc(fs::path(legacy))) {
            std::wstring sces = FindBestSces01706Cue();
            if (!sces.empty()) return sces;
        }
        return legacy;
    }
    return FindBestSces01706Cue();
}

static std::wstring PromptForDiscCue(HWND owner) {
    wchar_t file_buf[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Immagini Disco PS1 (*.cue;*.iso;*.bin;*.img;*.chd)\0*.cue;*.iso;*.bin;*.img;*.chd\0Tutti i file (*.*)\0*.*\0";
    ofn.lpstrFile = file_buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Seleziona il file ISO / CUE / BIN / CHD di Ridge Racer Type 4";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        fs::path chosen(file_buf);
        if (_wcsicmp(chosen.extension().c_str(), L".bin") == 0) {
            fs::path cue = chosen;
            cue.replace_extension(L".cue");
            if (fs::exists(cue)) return cue.wstring();
        }
        return chosen.wstring();
    }
    return {};
}

static fs::path FindRuntimeExe() {
    fs::path p1 = g_app.exe_dir / L"engine" / L"Ridge_Racer_Type_4__Europe_.exe";
    std::error_code ec;
    if (fs::exists(p1, ec)) return p1;
    fs::path p2 = g_app.exe_dir / L"Ridge_Racer_Type_4__Europe_.exe";
    if (fs::exists(p2, ec)) return p2;
    return {};
}

static void PushDiscAndReadiness() {
    std::wstring cue = FindDiscCuePath();
    if (!cue.empty() && g_app.disc_cue_path.empty()) {
        g_app.disc_cue_path = ForwardSlashes(fs::path(cue));
    }
    const bool disc_valid = !cue.empty() && fs::exists(fs::path(cue));
    const bool exe_found = !FindRuntimeExe().empty();
    PostJsonToWeb(json11::Json::object{
        {"action", "disc_status"},
        {"payload", json11::Json::object{
            {"valid", disc_valid},
            {"path", disc_valid ? ForwardSlashes(fs::path(cue)) : ""},
            {"exe_found", exe_found}
        }}
    });
}

static void LaunchRecompProcess(const json11::Json& cfg) {
    SaveCarsRemapConfig(cfg);

    fs::path game_exe = FindRuntimeExe();
    if (game_exe.empty()) {
        PostJsonToWeb(json11::Json::object{
            {"action", "launch_status"},
            {"payload", json11::Json::object{
                {"ok", false},
                {"message", "Eseguibile engine/Ridge_Racer_Type_4__Europe_.exe non trovato"}
            }}
        });
        return;
    }

    std::wstring cue_path = FindDiscCuePath();
    if (cue_path.empty()) {
        cue_path = PromptForDiscCue(g_app.hwnd);
        if (!cue_path.empty()) {
            g_app.disc_cue_path = ForwardSlashes(fs::path(cue_path));
            SaveCarsRemapConfig(cfg);
            PushDiscAndReadiness();
        } else {
            PostJsonToWeb(json11::Json::object{
                {"action", "launch_status"},
                {"payload", json11::Json::object{
                    {"ok", false},
                    {"message", "Seleziona prima un file ISO / CUE valido"}
                }}
            });
            return;
        }
    }

    std::wstring cmd = L"\"" + game_exe.wstring() + L"\" --no-launcher --disc \"" + cue_path + L"\"";

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmd_mut(cmd.begin(), cmd.end());
    cmd_mut.push_back(L'\0');

    if (!CreateProcessW(nullptr, cmd_mut.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        g_app.exe_dir.c_str(), &si, &pi)) {
        PostJsonToWeb(json11::Json::object{
            {"action", "launch_status"},
            {"payload", json11::Json::object{
                {"ok", false},
                {"message", "Impossibile avviare Ridge_Racer_Type_4__Europe_.exe"}
            }}
        });
        return;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    PostMessageW(g_app.hwnd, WM_CLOSE, 0, 0);
}

static void HandleWebMessage(const std::wstring& json_w) {
    std::string err;
    auto msg = json11::Json::parse(WideToUtf8(json_w), err);
    if (!err.empty() || !msg.is_object()) return;

    const std::string action = msg["action"].string_value();
    const auto& payload = msg["payload"];

    if (action == "renderer_ready") {
        json11::Json cfg = LoadCarsRemapJson();
        std::error_code ec;
        if (!fs::exists(g_app.settings_toml_path, ec) || !fs::exists(g_app.exe_dir / L"mods" / L"state.toml", ec)) {
            SyncSettingsToml(cfg);
            SyncModsStateToml(cfg);
        }
        std::wstring cue = FindDiscCuePath();
        if (!cue.empty() && g_app.disc_cue_path.empty()) {
            g_app.disc_cue_path = ForwardSlashes(fs::path(cue));
        }
        const bool disc_valid = !cue.empty() && fs::exists(fs::path(cue));
        const bool exe_found = !FindRuntimeExe().empty();
        g_app.pad = DetectController();
        PostJsonToWeb(json11::Json::object{
            {"action", "init_state"},
            {"payload", json11::Json::object{
                {"config", cfg},
                {"exe_found", exe_found},
                {"disc", json11::Json::object{
                    {"valid", disc_valid},
                    {"path", disc_valid ? ForwardSlashes(fs::path(cue)) : ""}
                }},
                {"controller", PadStatusToJson(g_app.pad)}
            }}
        });
        if (g_app.self_test && !g_app.self_test_triggered) {
            g_app.self_test_triggered = true;
            SetTimer(g_app.hwnd, kTimerSelfTest, 1200, nullptr);
        }
    } else if (action == "browse_disc") {
        std::wstring picked = PromptForDiscCue(g_app.hwnd);
        if (!picked.empty()) {
            fs::path picked_path(picked);
            bool ntsc_selected = IsNTSCUsaDisc(picked_path);
            std::wstring effective = picked;
            if (ntsc_selected) {
                std::wstring sces = FindBestSces01706Cue();
                if (!sces.empty()) effective = sces;
            }
            g_app.disc_cue_path = ForwardSlashes(fs::path(effective));
            json11::Json cfg = LoadCarsRemapJson();
            if (ntsc_selected) {
                json11::Json::object root_obj = cfg.is_object() ? cfg.object_items() : DefaultCarsRemapJson().object_items();
                json11::Json::object rend_obj = root_obj["renderer"].is_object()
                    ? root_obj["renderer"].object_items() : json11::Json::object{};
                rend_obj["ntsc_60fps_it_text"] = true;
                root_obj["renderer"] = rend_obj;
                cfg = json11::Json(root_obj);
            }
            SaveCarsRemapConfig(cfg);
            PushDiscAndReadiness();
            if (ntsc_selected) {
                PostJsonToWeb(json11::Json::object{
                    {"action", "launch_status"},
                    {"payload", json11::Json::object{
                        {"ok", true},
                        {"message", "Rilevata copia NTSC: timing 60 FPS attivo con testi IT da SCES-01706"}
                    }}
                });
            }
        }
    } else if (action == "open_saves_folder") {
        fs::path saves_dir = g_app.exe_dir / L"saves";
        std::error_code ec;
        fs::create_directories(saves_dir, ec);
        ShellExecuteW(g_app.hwnd, L"open", saves_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (action == "open_mods_folder") {
        fs::path mods_dir = g_app.exe_dir / L"mods";
        std::error_code ec;
        fs::create_directories(mods_dir, ec);
        ShellExecuteW(g_app.hwnd, L"open", mods_dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (action == "open_keybinds_ini") {
        fs::path kb_path = g_app.exe_dir / L"keybinds.ini";
        if (!fs::exists(kb_path)) {
            (void)WriteFileAtomicUtf8(kb_path, "# psxrecomp keybinds.ini\n");
        }
        ShellExecuteW(g_app.hwnd, L"open", kb_path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (action == "open_input_ini") {
        fs::path in_path = g_app.exe_dir / L"input.ini";
        if (!fs::exists(in_path)) {
            (void)WriteFileAtomicUtf8(in_path, "# psxrecomp input.ini\n");
        }
        ShellExecuteW(g_app.hwnd, L"open", in_path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (action == "refresh_controllers") {
        PollAndPushController(true);
    } else if (action == "save_config") {
        bool ok = SaveCarsRemapConfig(payload);
        PostJsonToWeb(json11::Json::object{
            {"action", "config_saved"},
            {"payload", json11::Json::object{
                {"ok", ok},
                {"time", FormatLocalTimeHHMMSS()}
            }}
        });
    } else if (action == "launch_recomp") {
        LaunchRecompProcess(payload);
    } else if (action == "window_minimize") {
        ShowWindow(g_app.hwnd, SW_MINIMIZE);
    } else if (action == "window_close") {
        PostMessageW(g_app.hwnd, WM_CLOSE, 0, 0);
    } else if (action == "window_drag") {
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) {
            g_app.dragging = true;
            GetCursorPos(&g_app.drag_start_cursor);
            GetWindowRect(g_app.hwnd, &g_app.drag_start_rect);
            SetTimer(g_app.hwnd, kTimerWinDrag, 16, nullptr);
        }
    }
}

template <typename Interface, const IID* InterfaceIID, typename... Args>
class ComCallback final : public Interface {
public:
    using Callback = std::function<HRESULT(Args...)>;
    explicit ComCallback(Callback cb) : ref_(1), cb_(std::move(cb)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == *InterfaceIID) {
            *ppv = static_cast<Interface*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override {
        return cb_(args...);
    }
private:
    std::atomic<ULONG> ref_;
    Callback cb_;
};

static void ResizeWebViewToClient() {
    if (!g_app.controller || !g_app.hwnd) return;
    RECT rc{};
    GetClientRect(g_app.hwnd, &rc);
    g_app.controller->put_Bounds(rc);
}

static void RunSelfTestCapture() {
    if (!g_app.webview || g_app.self_test_png.empty()) {
        PostMessageW(g_app.hwnd, WM_CLOSE, 0, 0);
        return;
    }
    IStream* stream = nullptr;
    HRESULT hr = SHCreateStreamOnFileEx(
        g_app.self_test_png.c_str(),
        STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE,
        FILE_ATTRIBUTE_NORMAL,
        TRUE,
        nullptr,
        &stream);
    if (FAILED(hr) || !stream) {
        PostMessageW(g_app.hwnd, WM_CLOSE, 0, 0);
        return;
    }
    auto* done = new ComCallback<ICoreWebView2CapturePreviewCompletedHandler,
        &IID_ICoreWebView2CapturePreviewCompletedHandler, HRESULT>(
        [stream](HRESULT) -> HRESULT {
            stream->Release();
            PostMessageW(g_app.hwnd, WM_CLOSE, 0, 0);
            return S_OK;
        });
    g_app.webview->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream, done);
    done->Release();
}

static void InitWebView2() {
    fs::path dll_path = g_app.exe_dir / L"WebView2Loader.dll";
    g_app.wv2_loader = LoadLibraryW(dll_path.c_str());
    if (!g_app.wv2_loader) {
        MessageBoxW(g_app.hwnd, L"WebView2Loader.dll non trovato.", L"R4 Launcher", MB_ICONERROR);
        return;
    }
    auto create_env = reinterpret_cast<CreateCoreWebView2EnvWithOptionsFn>(
        GetProcAddress(g_app.wv2_loader, "CreateCoreWebView2EnvironmentWithOptions"));
    if (!create_env) {
        MessageBoxW(g_app.hwnd, L"Impossibile inizializzare WebView2Loader.dll.", L"R4 Launcher", MB_ICONERROR);
        return;
    }

    std::error_code ec;
    fs::create_directories(g_app.webview_udf, ec);

    auto* env_handler = new ComCallback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
        &IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
        HRESULT, ICoreWebView2Environment*>(
        [](HRESULT res, ICoreWebView2Environment* env) -> HRESULT {
            if (FAILED(res) || !env) return res;
            g_app.env = env;
            g_app.env->AddRef();

            auto* ctrl_handler = new ComCallback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
                &IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
                HRESULT, ICoreWebView2Controller*>(
                [](HRESULT cres, ICoreWebView2Controller* ctrl) -> HRESULT {
                    if (FAILED(cres) || !ctrl) return cres;
                    g_app.controller = ctrl;
                    g_app.controller->AddRef();
                    ctrl->get_CoreWebView2(&g_app.webview);

                    ICoreWebView2Controller2* ctrl2 = nullptr;
                    if (SUCCEEDED(ctrl->QueryInterface(IID_ICoreWebView2Controller2, reinterpret_cast<void**>(&ctrl2))) && ctrl2) {
                        COREWEBVIEW2_COLOR bg{255, 11, 14, 20};
                        ctrl2->put_DefaultBackgroundColor(bg);
                        ctrl2->Release();
                    }

                    ResizeWebViewToClient();

                    if (g_app.webview) {
                        ICoreWebView2Settings* settings = nullptr;
                        if (SUCCEEDED(g_app.webview->get_Settings(&settings)) && settings) {
                            settings->put_IsStatusBarEnabled(FALSE);
                            settings->put_AreDefaultContextMenusEnabled(FALSE);
                            settings->put_IsZoomControlEnabled(FALSE);
                            settings->Release();
                        }

                        EventRegistrationToken tok{};
                        auto* msg_handler = new ComCallback<ICoreWebView2WebMessageReceivedEventHandler,
                            &IID_ICoreWebView2WebMessageReceivedEventHandler,
                            ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs*>(
                            [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                                LPWSTR raw = nullptr;
                                if (SUCCEEDED(args->get_WebMessageAsJson(&raw)) && raw) {
                                    HandleWebMessage(raw);
                                    CoTaskMemFree(raw);
                                }
                                return S_OK;
                            });
                        g_app.webview->add_WebMessageReceived(msg_handler, &tok);
                        msg_handler->Release();

                        ICoreWebView2_3* wv3 = nullptr;
                        if (SUCCEEDED(g_app.webview->QueryInterface(IID_ICoreWebView2_3, reinterpret_cast<void**>(&wv3))) && wv3) {
                            wv3->SetVirtualHostNameToFolderMapping(
                                L"r4launcher.local",
                                g_app.launcher_dir.c_str(),
                                COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
                            wv3->Release();
                            g_app.webview->Navigate(L"https://r4launcher.local/r4_launcher_prototype.html");
                        } else {
                            fs::path html = g_app.launcher_dir / L"r4_launcher_prototype.html";
                            std::wstring uri = L"file:///" + html.wstring();
                            for (auto& ch : uri) if (ch == L'\\') ch = L'/';
                            g_app.webview->Navigate(uri.c_str());
                        }
                    }
                    return S_OK;
                });
            env->CreateCoreWebView2Controller(g_app.hwnd, ctrl_handler);
            ctrl_handler->Release();
            return S_OK;
        });

    create_env(nullptr, g_app.webview_udf.c_str(), nullptr, env_handler);
    env_handler->Release();
}

static LRESULT CALLBACK LauncherWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SIZE:
        ResizeWebViewToClient();
        return 0;
    case WM_DPICHANGED: {
        const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
        if (suggested) {
            SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    case WM_TIMER:
        if (wParam == kTimerPadPoll) {
            PollAndPushController(false);
        } else if (wParam == kTimerWinDrag) {
            if (!g_app.dragging || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) {
                g_app.dragging = false;
                KillTimer(hwnd, kTimerWinDrag);
            } else {
                POINT pt{};
                GetCursorPos(&pt);
                int nx = g_app.drag_start_rect.left + (pt.x - g_app.drag_start_cursor.x);
                int ny = g_app.drag_start_rect.top + (pt.y - g_app.drag_start_cursor.y);
                SetWindowPos(hwnd, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        } else if (wParam == kTimerSelfTest) {
            KillTimer(hwnd, kTimerSelfTest);
            RunSelfTestCapture();
        }
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, kTimerPadPoll);
        KillTimer(hwnd, kTimerWinDrag);
        KillTimer(hwnd, kTimerSelfTest);
        if (g_app.controller) { g_app.controller->Close(); g_app.controller->Release(); g_app.controller = nullptr; }
        if (g_app.webview) { g_app.webview->Release(); g_app.webview = nullptr; }
        if (g_app.env) { g_app.env->Release(); g_app.env = nullptr; }
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

static void InitPaths() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    g_app.exe_dir = fs::path(buf).parent_path();

    if (fs::exists(g_app.exe_dir / L"game.toml")) {
        g_app.project_root = g_app.exe_dir;
    } else if (fs::exists(g_app.exe_dir.parent_path().parent_path() / L"game.toml")) {
        g_app.project_root = g_app.exe_dir.parent_path().parent_path();
    } else {
        g_app.project_root = g_app.exe_dir;
    }

    if (fs::exists(g_app.exe_dir / L"launcher" / L"r4_launcher_prototype.html")) {
        g_app.launcher_dir = g_app.exe_dir / L"launcher";
    } else {
        g_app.launcher_dir = g_app.project_root / L"launcher";
    }

    g_app.cars_remap_path = g_app.project_root / L"mods" / L"cars_remap.json";
    if (g_app.project_root != g_app.exe_dir) {
        g_app.cars_remap_mirror_path = g_app.exe_dir / L"mods" / L"cars_remap.json";
    }
    g_app.settings_toml_path = g_app.exe_dir / L"settings.toml";
    g_app.webview_udf = g_app.exe_dir / L"launcher_cache" / L"webview2";
}

} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
        auto set_dpi = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (set_dpi) set_dpi(reinterpret_cast<HANDLE>(static_cast<intptr_t>(-4)));
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (wcscmp(argv[i], L"--self-test") == 0 && i + 1 < argc) {
                g_app.self_test = true;
                g_app.self_test_png = argv[i + 1];
                ++i;
            } else if (wcscmp(argv[i], L"--dump-controllers") == 0) {
                g_app.dump_controllers = true;
            } else if (wcscmp(argv[i], L"--play") == 0) {
                g_app.direct_play = true;
            } else if (wcscmp(argv[i], L"--no-dev-disc-fallback") == 0) {
                g_app.ignore_dev_fallback = true;
            } else if ((wcscmp(argv[i], L"--disc") == 0 || wcscmp(argv[i], L"--game") == 0) && i + 1 < argc) {
                fs::path p(argv[++i]);
                if (_wcsicmp(p.extension().c_str(), L".bin") == 0) {
                    fs::path cue = p;
                    cue.replace_extension(L".cue");
                    if (fs::exists(cue)) p = cue;
                }
                g_app.cli_disc_path = ForwardSlashes(p);
            } else if (wcsncmp(argv[i], L"--disc=", 7) == 0) {
                fs::path p(argv[i] + 7);
                if (_wcsicmp(p.extension().c_str(), L".bin") == 0) {
                    fs::path cue = p;
                    cue.replace_extension(L".cue");
                    if (fs::exists(cue)) p = cue;
                }
                g_app.cli_disc_path = ForwardSlashes(p);
            } else if (wcsncmp(argv[i], L"--game=", 7) == 0) {
                fs::path p(argv[i] + 7);
                if (_wcsicmp(p.extension().c_str(), L".bin") == 0) {
                    fs::path cue = p;
                    cue.replace_extension(L".cue");
                    if (fs::exists(cue)) p = cue;
                }
                g_app.cli_disc_path = ForwardSlashes(p);
            }
        }
        LocalFree(argv);
    }

    InitPaths();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "1");
    SDL_SetHint(SDL_HINT_XINPUT_ENABLED, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT_CORRELATE_XINPUT, "0");
    SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD);

    {
        json11::Json boot_cfg = LoadCarsRemapJson();
        if (!g_app.cli_disc_path.empty()) {
            g_app.disc_cue_path = g_app.cli_disc_path;
        } else if (g_app.disc_cue_path.empty()) {
            std::wstring leg = ReadLegacyDiscPath();
            if (!leg.empty()) g_app.disc_cue_path = ForwardSlashes(fs::path(leg));
        }
        std::error_code ec;
        const bool missing_configs = !fs::exists(g_app.cars_remap_path, ec) ||
                                     !fs::exists(g_app.settings_toml_path, ec) ||
                                     !fs::exists(g_app.exe_dir / L"mods" / L"state.toml", ec);
        if (missing_configs || !g_app.cli_disc_path.empty() || g_app.direct_play) {
            SaveCarsRemapConfig(boot_cfg);
        }
    }

    if (g_app.direct_play) {
        fs::path game_exe = FindRuntimeExe();
        if (game_exe.empty()) {
            SDL_Quit();
            CoUninitialize();
            return 2;
        }
        std::wstring cue_path = FindDiscCuePath();
        if (cue_path.empty()) {
            cue_path = PromptForDiscCue(nullptr);
            if (cue_path.empty()) {
                SDL_Quit();
                CoUninitialize();
                return 20;
            }
            g_app.disc_cue_path = ForwardSlashes(fs::path(cue_path));
            SaveCarsRemapConfig(LoadCarsRemapJson());
        }
        std::wstring cmd = L"\"" + game_exe.wstring() + L"\" --no-launcher --disc \"" + cue_path + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmd_mut(cmd.begin(), cmd.end());
        cmd_mut.push_back(L'\0');
        DWORD exit_code = 1;
        if (CreateProcessW(nullptr, cmd_mut.data(), nullptr, nullptr, FALSE, 0, nullptr,
                           g_app.exe_dir.c_str(), &si, &pi)) {
            WaitForSingleObject(pi.hProcess, INFINITE);
            GetExitCodeProcess(pi.hProcess, &exit_code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        SDL_Quit();
        CoUninitialize();
        return (int)exit_code;
    }

    if (g_app.dump_controllers) {
        PadStatus st = DetectController();
        std::printf("%s\n", PadStatusToJson(st).dump().c_str());
        std::fflush(stdout);
        SDL_Quit();
        CoUninitialize();
        return 0;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = LauncherWndProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    wc.hbrBackground = CreateSolidBrush(RGB(11, 14, 20));
    wc.lpszClassName = L"R4RecompLauncherWnd";
    RegisterClassExW(&wc);

    UINT dpi = 96;
    if (user32) {
        using GetDpiSysFn = UINT(WINAPI*)();
        auto get_dpi = reinterpret_cast<GetDpiSysFn>(GetProcAddress(user32, "GetDpiForSystem"));
        if (get_dpi) dpi = get_dpi();
    }
    int w = MulDiv(kBaseWidth, (int)dpi, 96);
    int h = MulDiv(kBaseHeight, (int)dpi, 96);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    g_app.hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"Ridge Racer Type 4 — PC Recomp Launcher v0.2.0",
        WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, w, h,
        nullptr, nullptr, hInstance, nullptr);

    if (!g_app.hwnd) return 1;

    ShowWindow(g_app.hwnd, nCmdShow ? nCmdShow : SW_SHOW);
    UpdateWindow(g_app.hwnd);

    InitWebView2();
    SetTimer(g_app.hwnd, kTimerPadPoll, 750, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    SDL_Quit();
    CoUninitialize();
    return 0;
}
