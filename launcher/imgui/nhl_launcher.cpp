// The NHL ports' launcher for Windows and Linux: one window (SDL3 + Dear ImGui, the libraries the
// game itself uses) to choose the game folder and the settings, and Play. Works with a mouse, a
// keyboard or a controller (Steam Deck included).
//
// It is a front end. The settings are the Windows launcher's: sacredfire.ini in the data folder
// (%LOCALAPPDATA%\<product> or ~/.local/share/<product>; BB_DATA_DIR wins), read and written here
// with any key this program does not know kept as it is. Play saves them and starts what already
// runs the game with them: <starter> --play beside this program (NHL19.exe on Windows, nhl19.sh
// on Linux; launcher/imgui/game.h names them). While the game runs, the window waits minimised and
// reports how it ended.
//
// The window: tabs across the top (Settings, Trophies, Saves), a second row of tabs for the settings with
// a search and the profile, a side panel, and a bar with Play. Every choice is an option slider
// (< value >: the arrows, a click, Enter / A or left / right on the d-pad change it); a mark
// shows what differs from the defaults. Six themes, each light and dark (dark= in sacredfire.ini is
// the Windows launcher's switch; the theme and the profile in use are in launcher.ini). Settings profiles are
// <data>/profiles/<name>.ini. Trophies reads what the game keeps (<data>/user/trophies.json, the game's
// trophy00.trp: its pictures, and the names with the player's own trophy key); Saves lists
// <data>/user/savedata and backs it up to <data>/save-backups.
//
// Development: BB_LAUNCHER_SCREENSHOT=<file.bmp> draws a few frames, saves the last and quits
// (BB_LAUNCHER_PAGE=settings|trophies|saves and BB_LAUNCHER_TAB=0..5 pick what is shown,
// BB_LAUNCHER_DARK=0/1 and BB_LAUNCHER_THEME=<id> the colours, BB_LAUNCHER_SIZE=<w>x<h> the window), for checking the layout without a display
// (SDL_VIDEO_DRIVER=offscreen); with BB_LAUNCHER_PLAY=1 it presses Play first and saves the frame
// after the game start has ended.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include "imgui.h"
#include "imgui_internal.h"  // key ownership: the option sliders keep left / right while focused
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include "game.h"
#define STB_IMAGE_IMPLEMENTATION  // the trophies' pictures (PNG)
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "stb_image.h"
#pragma GCC diagnostic pop
#ifndef GAME_TITLE_ID_2 // a game.h without a second dump (the NHL 21 port's copy)
#define GAME_TITLE_ID_2 GAME_TITLE_ID
#define GAME_REGION_2 GAME_REGION
#endif
#ifndef GAME_TITLES
#define GAME_TITLES GAME_TITLE_ID
#endif
#ifndef GAME_UPDATE_SHORT
#define GAME_UPDATE_SHORT GAME_UPDATE
#endif
#ifndef GAME_RELEASES_URL
#define GAME_RELEASES_URL "https://github.com/thegh0sts"
#endif
#ifndef GAME_REPO_URL
#define GAME_REPO_URL "https://github.com/thegh0sts"
#endif

// What differs between the games, unless game.h says otherwise: online play, how many of the picture
// sizes there are (900p, 1080p, and 1440p and 4K where the game has the patch), and the community link.
#ifndef GAME_HAS_ONLINE
#define GAME_HAS_ONLINE 0
#endif
#ifndef GAME_RENDER_CREDIT  // for the 1440p and 4K patch
#define GAME_RENDER_CREDIT ""
#endif
#ifndef GAME_RENDERS
#define GAME_RENDERS 2
#endif

#include <algorithm>
#include <initializer_list>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <regex>
#include <string>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <wincrypt.h>
#else
#include <sys/stat.h>
#endif
#include <utility>
#include <vector>

#ifndef BB_BUILD_VERSION
#define BB_BUILD_VERSION "unknown"
#endif

// The fonts, embedded (launcher/imgui/fonts, SIL Open Font License): Inter for the text, Barlow
// Condensed for the titles.
#ifdef _WIN32
#define BB_RODATA ".section .rdata,\"dr\"\n"
#define BB_HIDDEN(name) ""
#define BB_PREVIOUS ".text\n"
#else
#define BB_RODATA ".section .rodata\n"
#define BB_HIDDEN(name) ".hidden " name "\n"
#define BB_PREVIOUS ".previous\n"
#endif
#define BB_FONT(name, file) \
    BB_HIDDEN(#name) ".global " #name "\n" #name ":\n.incbin \"" BB_FONT_DIR "/" file "\"\n" \
    BB_HIDDEN(#name "_end") ".global " #name "_end\n" #name "_end:\n.balign 16\n"
asm(BB_RODATA ".balign 16\n"
    BB_FONT(bb_font_regular, "Inter-Regular.ttf") BB_FONT(bb_font_medium, "Inter-Medium.ttf")
    BB_FONT(bb_font_semibold, "Inter-SemiBold.ttf") BB_FONT(bb_font_title, "BarlowCondensed-Bold.ttf")
    BB_FONT(bb_font_heavy, "BarlowCondensed-ExtraBold.ttf") BB_FONT(bb_font_italic, "BarlowCondensed-ExtraBoldItalic.ttf")
    BB_PREVIOUS);
extern "C" const unsigned char bb_font_regular[], bb_font_regular_end[], bb_font_medium[], bb_font_medium_end[],
    bb_font_semibold[], bb_font_semibold_end[], bb_font_title[], bb_font_title_end[], bb_font_heavy[], bb_font_heavy_end[],
    bb_font_italic[], bb_font_italic_end[];

namespace {

#ifdef _WIN32
constexpr char kSep = '\\';
#else
constexpr char kSep = '/';
#endif

// ---- colours: six themes, each light and dark. Sacredfire's are the Windows launcher's (sacredfire_launcher.c,
// palette_light / palette_dark); the text pairs of the others are 4.5:1 or better. ----
ImVec4 Hex(unsigned rgb, float a = 1.0f) {
    return ImVec4(((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, a);
}
struct Theme {
    unsigned bg;      // the title bar and the window
    unsigned panel;   // cards, sliders and menus on it
    unsigned card, border, input, button, button_text, strip, strip_text, strip_soft;
    unsigned accent, accent2, tab_on, arrow, text, soft, dim, off, ok, bad, title, on_accent;
    unsigned grade[4];  // platinum, gold, silver, bronze
};
struct ThemeEntry { const char *id, *name, *note; Theme light, dark; };
const ThemeEntry kThemes[] = {
#ifdef GAME_THEME  // the game's own colours in place of the first theme
    GAME_THEME,
#else
    {"sacredfire", "Sacredfire", "Navy, ice and orange",
     {0xE7ECF4, 0xF8FAFD, 0xE7ECF4, 0xC3CDDC, 0xFFFFFF, 0x10203F, 0xFFFFFF, 0x10203F, 0xEEF2FA, 0xC9D3E6, 0xE86A00,
      0xFFB21E, 0xD95F00, 0xE86A00, 0x0E1A33, 0x33405C, 0x5F6E8A, 0xA4AFC2, 0x1E7F3B, 0xC0262D, 0x10203F, 0x10203F,
      {0x6F82A0, 0xB07A00, 0x7D8999, 0xA5602C}},
     {0x0C1830, 0x132548, 0x0C1830, 0x33496F, 0x0A1530, 0x182C55, 0xEEF2FA, 0x1A3060, 0xEEF2FA, 0xC9D3E6, 0xFF7A00,
      0xFFB21E, 0xFF8A1F, 0xFF8A1F, 0xEEF2FA, 0xC9D3E6, 0x9FB0CC, 0x5D6B8A, 0x8FE08A, 0xFF8A8A, 0xFFFFFF, 0x10203F,
      {0xD5E2F2, 0xE8C15A, 0xB3BECB, 0xCF8F5E}}},
#endif
    {"ice", "Ice", "Cold blues, like fresh ice",
     {0xE3EFF7, 0xF6FBFE, 0xE3EFF7, 0xB9D0DF, 0xFFFFFF, 0x0E3A5C, 0xFFFFFF, 0x0E3A5C, 0xFFFFFF, 0xE3E6EC, 0x0A6AA8,
      0x7CCBF5, 0x0A6AA8, 0x0A6AA8, 0x0C2536, 0x2B4A5F, 0x4C6A7E, 0x9DB4C3, 0x1E7F3B, 0xC0262D, 0x0E3A5C, 0xFFFFFF,
      {0x6F82A0, 0xB07A00, 0x7D8999, 0xA5602C}},
     {0x081C2B, 0x0E2B40, 0x081C2B, 0x27506E, 0x081C2B, 0x14405F, 0xFFFFFF, 0x14405F, 0xFFFFFF, 0xE3E6EC, 0x5CC0F7,
      0xA9E1FF, 0x5CC0F7, 0x5CC0F7, 0xEAF6FD, 0xC3DCEB, 0x93B4C8, 0x56758A, 0x8FE08A, 0xFF8A8A, 0xFFFFFF, 0x06202F,
      {0xD5E2F2, 0xE8C15A, 0xB3BECB, 0xCF8F5E}}},
    {"goal-light", "Goal Light", "Siren red on clean grey",
     {0xEAEBEE, 0xFAFAFB, 0xEAEBEE, 0xCCCED4, 0xFFFFFF, 0x26282E, 0xFFFFFF, 0x26282E, 0xFFFFFF, 0xE3E6EC, 0xC8172B,
      0xFF8A8A, 0xC8172B, 0xC8172B, 0x1A1B20, 0x3C3E46, 0x5F626C, 0xA9ACB5, 0x1E7F3B, 0xC0262D, 0x1A1B20, 0xFFFFFF,
      {0x6F82A0, 0xB07A00, 0x7D8999, 0xA5602C}},
     {0x131417, 0x1E2025, 0x131417, 0x3D4048, 0x131417, 0x2C2F36, 0xFFFFFF, 0x2C2F36, 0xFFFFFF, 0xE3E6EC, 0xFF6464,
      0xFFA8A0, 0xFF6464, 0xFF6464, 0xF2F2F4, 0xD0D2D8, 0xA2A5AF, 0x62656F, 0x8FE08A, 0xFF8A8A, 0xFFFFFF, 0x1C0508,
      {0xD5E2F2, 0xE8C15A, 0xB3BECB, 0xCF8F5E}}},
    {"outdoor-classic", "Outdoor Classic", "Pine green and lamp gold",
     {0xE5EDE7, 0xF8FBF8, 0xE5EDE7, 0xBFCFC3, 0xFFFFFF, 0x173D2B, 0xFFFFFF, 0x173D2B, 0xFFFFFF, 0xE3E6EC, 0x1A7346,
      0xF2C14E, 0x1A7346, 0x1A7346, 0x12261B, 0x32493C, 0x536A5C, 0xA2B3A7, 0x1E7F3B, 0xC0262D, 0x173D2B, 0xFFFFFF,
      {0x6F82A0, 0xB07A00, 0x7D8999, 0xA5602C}},
     {0x0B1C14, 0x12291E, 0x0B1C14, 0x30503F, 0x0B1C14, 0x1B4230, 0xFFFFFF, 0x1B4230, 0xFFFFFF, 0xE3E6EC, 0xF2C14E,
      0xFFDD8C, 0xF2C14E, 0xF2C14E, 0xEDF5EF, 0xC8DACE, 0x98B2A2, 0x587263, 0x8FE08A, 0xFF8A8A, 0xFFFFFF, 0x231900,
      {0xD5E2F2, 0xE8C15A, 0xB3BECB, 0xCF8F5E}}},
    {"overtime", "Overtime", "Violet and pink",
     {0xECE8F6, 0xFBFAFE, 0xECE8F6, 0xCEC5E3, 0xFFFFFF, 0x2E1F5E, 0xFFFFFF, 0x2E1F5E, 0xFFFFFF, 0xE3E6EC, 0x7A35D0,
      0xFF9BD2, 0x7A35D0, 0x7A35D0, 0x1E1636, 0x443A63, 0x675C88, 0xB0A7C6, 0x1E7F3B, 0xC0262D, 0x2E1F5E, 0xFFFFFF,
      {0x6F82A0, 0xB07A00, 0x7D8999, 0xA5602C}},
     {0x150E2B, 0x1F1640, 0x150E2B, 0x43356F, 0x150E2B, 0x33246A, 0xFFFFFF, 0x33246A, 0xFFFFFF, 0xE3E6EC, 0xFF7AC3,
      0xFFB3DD, 0xFF7AC3, 0xFF7AC3, 0xF4F0FC, 0xD5CCEA, 0xA99CC9, 0x685B8C, 0x8FE08A, 0xFF8A8A, 0xFFFFFF, 0x2A0619,
      {0xD5E2F2, 0xE8C15A, 0xB3BECB, 0xCF8F5E}}},
    {"vintage", "Vintage", "Wool-sweater maroon and cream",
     {0xEFE6D6, 0xFBF7EE, 0xEFE6D6, 0xD6C7AC, 0xFFFFFF, 0x4A1A20, 0xFFFFFF, 0x4A1A20, 0xFFFFFF, 0xE3E6EC, 0x97262F,
      0xF0C27B, 0x97262F, 0x97262F, 0x2B1719, 0x533B3A, 0x75594F, 0xBBA78F, 0x1E7F3B, 0xC0262D, 0x4A1A20, 0xFFF8EA,
      {0x6F82A0, 0xB07A00, 0x7D8999, 0xA5602C}},
     {0x1E1012, 0x2C181B, 0x1E1012, 0x573437, 0x1E1012, 0x4A2429, 0xFFFFFF, 0x4A2429, 0xFFFFFF, 0xE3E6EC, 0xEDBE74,
      0xFFDDA6, 0xEDBE74, 0xEDBE74, 0xF8EFE0, 0xDFCDB8, 0xBBA18D, 0x79605A, 0x8FE08A, 0xFF8A8A, 0xFFF6E6, 0x2A1604,
      {0xD5E2F2, 0xE8C15A, 0xB3BECB, 0xCF8F5E}}},
};
constexpr int kThemeCount = int(sizeof kThemes / sizeof *kThemes);
const Theme* g_theme = &kThemes[0].light;
const Theme& T() { return *g_theme; }
ImU32 Col(unsigned rgb, float a = 1.0f) { return ImGui::GetColorU32(Hex(rgb, a)); }
// How a message reads: its colour comes from the theme in use.
enum class Tone { Plain, Ok, Warn, Bad };
unsigned ToneColour(Tone t) { return t == Tone::Ok ? T().ok : t == Tone::Warn ? T().accent : t == Tone::Bad ? T().bad : T().dim; }

std::string Join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    return a.back() == kSep || a.back() == '/' ? a + b : a + kSep + b;
}
std::string Parent(std::string path) {
    while (path.size() > 1 && (path.back() == '/' || path.back() == '\\')) path.pop_back();
    const auto cut = path.find_last_of("/\\");
    return cut == std::string::npos ? std::string() : path.substr(0, cut == 0 ? 1 : cut);
}
std::string Basename(std::string path) {
    while (path.size() > 1 && (path.back() == '/' || path.back() == '\\')) path.pop_back();
    const auto cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}
bool IsFile(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) && info.type == SDL_PATHTYPE_FILE;
}
bool IsDir(const std::string& path) {
    SDL_PathInfo info;
    return SDL_GetPathInfo(path.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY;
}
std::string Env(const char* name) {
    const char* v = SDL_getenv(name);
    return v ? v : "";
}
std::string Trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

// ---- where things are ----
struct Places {
    std::string root;     // the package folder (the starter is here)
    std::string data;     // settings, saves, shader cache
    std::string starter;  // the Windows launcher / the Linux script
    std::string version;  // the package's VERSION, or the build's
};
Places FindPlaces() {
    Places p;
    const char* base = SDL_GetBasePath();
    p.root = base ? base : "";
    while (!p.root.empty() && (p.root.back() == '/' || p.root.back() == '\\')) p.root.pop_back();
    // On Linux this program sits in the package's bin folder.
    if (Basename(p.root) == "bin") p.root = Parent(p.root);
    if (!Env("BB_DATA_DIR").empty()) {
        p.data = Env("BB_DATA_DIR");
    } else {
#ifdef _WIN32
        p.data = Join(Env("LOCALAPPDATA"), GAME_PRODUCT);
#else
        const std::string xdg = Env("XDG_DATA_HOME");
        p.data = Join(xdg.empty() ? Join(Env("HOME"), ".local/share") : xdg, GAME_PRODUCT);
#endif
    }
    SDL_CreateDirectory(p.data.c_str());
#ifdef _WIN32
    p.starter = Join(p.root, GAME_STARTER_WINDOWS);
#else
    p.starter = Join(p.root, GAME_STARTER_LINUX);
#endif
    p.version = BB_BUILD_VERSION;
    size_t size = 0;
    if (char* text = static_cast<char*>(SDL_LoadFile(Join(p.root, "VERSION").c_str(), &size))) {
        const std::string v = Trim(std::string(text, size));
        if (!v.empty()) p.version = v;
        SDL_free(text);
    }
    return p;
}
std::string LogFolder(const Places& p, const std::string& log_dir) {
    if (!log_dir.empty()) return log_dir;
    if (!Env("BB_LOG_DIR").empty()) return Env("BB_LOG_DIR");
    // Beside the AppImage (the Linux script does the same), or beside the launcher.
    if (!Env("APPIMAGE").empty()) return Join(Parent(Env("APPIMAGE")), "logs");
    return Join(p.root, "logs");
}

// ---- sacredfire.ini: key=value lines, the order and unknown keys kept ----
struct Ini {
    std::string path;
    std::vector<std::pair<std::string, std::string>> items;
    void Load() {
        items.clear();
        size_t size = 0;
        char* text = static_cast<char*>(SDL_LoadFile(path.c_str(), &size));
        if (!text) return;
        std::string all(text, size);
        SDL_free(text);
        if (all.compare(0, 3, "\xEF\xBB\xBF") == 0) all.erase(0, 3);  // the Windows launcher writes a BOM
        size_t at = 0;
        while (at < all.size()) {
            size_t end = all.find('\n', at);
            if (end == std::string::npos) end = all.size();
            const std::string line = Trim(all.substr(at, end - at));
            at = end + 1;
            const auto eq = line.find('=');
            if (eq != std::string::npos) items.emplace_back(line.substr(0, eq), line.substr(eq + 1));
        }
    }
    bool Save() const {
        std::string all;
        for (const auto& [k, v] : items) all += k + "=" + v + "\n";
        return SDL_SaveFile(path.c_str(), all.data(), all.size());
    }
    std::string Get(const std::string& key, const std::string& fallback = "") const {
        for (const auto& [k, v] : items) if (k == key) return v;
        return fallback;
    }
    int GetInt(const std::string& key, int fallback, int count) const {
        const std::string v = Get(key);
        if (v.empty()) return fallback;
        const int i = std::atoi(v.c_str());
        return i >= 0 && i < count ? i : fallback;
    }
    void Set(const std::string& key, const std::string& value) {
        for (auto& [k, v] : items) if (k == key) { v = value; return; }
        items.emplace_back(key, value);
    }
};

// ---- the choices (the Windows launcher's, saved the same way) ----
const char* const kLanguageNames[] = {GAME_LANGUAGES};
const char* const kLanguageIds[] = {GAME_LANGUAGE_IDS};
// The size the game draws at, saved as its height (render=). 1440p and 4K are a patch (by Kravickas,
// patches/<game>-Resolution.xml) that the starter turns on, with more memory for the game.
const char* const kRenderNames[] = {"900p", "1080p", "1440p", "4K"};
const char* const kRenderIds[] = {"900", "1080", "1440", "2160"};
constexpr int kRenders = GAME_RENDERS;
constexpr bool kOnline = GAME_HAS_ONLINE;
const char* const kDisplayNames[] = {"Same as the game", "1080p", "1440p", "4K"};
const char* const kFpsBoxNames[] = {"0%", "20%", "40%", "60%", "80%", "100%"};  // bbport.ini fps_box, in percent
constexpr int kFpsBoxNormal = 4;
const char* const kFpsNames[] = {"60", "90", "120", "144", "240", "No limit"};
const char* const kFpsLimits[] = {"60", "90", "120", "144", "240", "0"};
const char* const kPresentNames[] = {"Mailbox", "VSync", "Immediate"};
const char* const kUpscalerNames[] = {"Bilinear", "FSR 1.0"};
// v0.4.3 also offered "FSR 3.1" (2), which never started in this game: a saved 2 is FSR 1.0.
int UpscalerOf(int saved) { return saved == 2 ? 1 : saved; }
const char* const kOffOn[] = {"Off", "On"};
const char* const kSharpnessNames[] = {"Off", "Low", "Medium", "High"};
// Online play (online_mode= in sacredfire.ini). Join and Host server (a game between two PCs, the
// address in online_server= / host_address=) are the Windows launcher's: Play there starts the host's server,
// so they are offered on Windows only; elsewhere such a choice is kept until another one is picked.
#ifdef _WIN32
const char* const kOnlineIds[] = {"offline", "overtime", "host", "join"};
const char* const kOnlineNames[] = {"Offline", "Overtime online", "Host server", "Join server"};
#else
const char* const kOnlineIds[] = {"offline", "overtime"};
const char* const kOnlineNames[] = {"Offline", "Overtime online"};
#endif
template <size_t N> constexpr int Count(const char* const (&)[N]) { return int(N); }
int IndexOf(const char* const* list, int count, const std::string& value, int fallback) {
    for (int i = 0; i < count; ++i) if (value == list[i]) return i;
    return fallback;
}

// The ShadNet password in sacredfire.ini. Windows: "dpapi:<hex>", encrypted for this Windows user
// (the Windows launcher reads and writes the same); Linux: "plain:<text>" in a file only the user
// reads (the Linux script passes it on). Anything else reads as no password.
std::string PasswordToIni(const std::string& password) {
    if (password.empty()) return "";
#ifdef _WIN32
    static const char digits[] = "0123456789abcdef";
    DATA_BLOB in = {static_cast<DWORD>(password.size()), reinterpret_cast<BYTE*>(const_cast<char*>(password.data()))}, blob = {};
    if (!CryptProtectData(&in, L"ShadNet password", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &blob)) return "";
    std::string out = "dpapi:";
    for (DWORD i = 0; i < blob.cbData; ++i) { out += digits[blob.pbData[i] >> 4]; out += digits[blob.pbData[i] & 15]; }
    LocalFree(blob.pbData);
    return out;
#else
    return "plain:" + password;
#endif
}
std::string PasswordFromIni(const std::string& value) {
    if (value.rfind("plain:", 0) == 0) return value.substr(6);
#ifdef _WIN32
    if (value.rfind("dpapi:", 0) != 0 || value.size() % 2) return "";
    std::string bytes;
    for (size_t i = 6; i + 1 < value.size(); i += 2) {
        const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        const int hi = digit(value[i]), lo = digit(value[i + 1]);
        if (hi < 0 || lo < 0) return "";
        bytes += static_cast<char>(hi << 4 | lo);
    }
    DATA_BLOB in = {static_cast<DWORD>(bytes.size()), reinterpret_cast<BYTE*>(bytes.data())}, plain = {};
    if (bytes.empty() || !CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain)) return "";
    std::string out(reinterpret_cast<const char*>(plain.pbData), plain.cbData);
    SecureZeroMemory(plain.pbData, plain.cbData);
    LocalFree(plain.pbData);
    return out;
#else
    return "";
#endif
}


struct Settings {
    std::string game, gamepad, log_dir, online_mode;
    std::string update;  // the update's folder when it is not beside the game folder (empty: found there)
    char player[17] = "";
    char shadnet_id[17] = "", shadnet_password[128] = "";  // Overtime online: the player's ShadNet account
    char join_address[256] = "", host_address[64] = "";    // Join / Host server (Windows)
    char welcome_text[401] = "", welcome_box[201] = "";    // Host server: the words of the game's welcome screen
    int language = 0, render = 0, display = 0, fps = 5, upscaler = 0, sharpness = 2;
#ifdef _WIN32
    int present = 2;  // Immediate: the Windows launcher's default
#else
    int present = 1;  // VSync
#endif
    std::string monitor_name;  // Monitor: 0 the primary, else its number in SDL's order (BB_DISPLAY), and its name to find it again
    int monitor = 0;
    bool update_never = false, menu_trace = false;
    bool fullscreen = false, clear_cache = false, frame_stats = false, validation = false;
    bool dark = false;  // the Windows launcher's Dark mode switch (light is its default)

    static int RenderOf(const Ini& ini) {  // before v0.4.4: neo=1 was 1080p
        return IndexOf(kRenderIds, kRenders, ini.Get("render"), ini.Get("neo") == "1" ? 1 : 0);
    }
    // The picture sent to the screen: the display size, or the game's own (1080p for 900p).
    const char* Shown() const { return display ? kDisplayNames[display] : kRenderNames[std::max(render, 1)]; }
    void From(const Ini& ini) {
        game = ini.Get("game");
        update = ini.Get("update");
        gamepad = ini.Get("gamepad");
        log_dir = ini.Get("log_dir");
        online_mode = ini.Get("online_mode");
        SDL_strlcpy(player, ini.Get("player").c_str(), sizeof player);
        SDL_strlcpy(shadnet_id, ini.Get("shadnet_id").c_str(), sizeof shadnet_id);
        SDL_strlcpy(shadnet_password, PasswordFromIni(ini.Get("shadnet_password")).c_str(), sizeof shadnet_password);
        SDL_strlcpy(join_address, ini.Get("online_server").c_str(), sizeof join_address);
        SDL_strlcpy(host_address, ini.Get("host_address").c_str(), sizeof host_address);
        SDL_utf8strlcpy(welcome_text, ini.Get("welcome_text").c_str(), sizeof welcome_text);
        SDL_utf8strlcpy(welcome_box, ini.Get("welcome_box").c_str(), sizeof welcome_box);
        language = IndexOf(kLanguageIds, Count(kLanguageIds), ini.Get("language"), 0);
        render = RenderOf(ini);
        display = ini.GetInt("display", 0, Count(kDisplayNames));
        fps = IndexOf(kFpsLimits, Count(kFpsLimits), ini.Get("fps_limit"), 5);
        present = ini.GetInt("present_mode", present, Count(kPresentNames));
        upscaler = UpscalerOf(ini.GetInt("upscaler", 0, 3));
        sharpness = ini.GetInt("sharpness", 2, Count(kSharpnessNames));
        fullscreen = ini.Get("fullscreen") == "1";
        monitor = std::max(0, std::atoi(ini.Get("monitor").c_str()));
        monitor_name = monitor ? ini.Get("monitor_name") : "";
        update_never = ini.Get("update_check") == "0";
        menu_trace = ini.Get("menu_trace") == "1";
        clear_cache = ini.Get("clear_cache") == "1";
        frame_stats = ini.Get("frame_stats") == "1";
        validation = ini.Get("validation") == "1";
        dark = ini.Get("dark") == "1";
    }
    void To(Ini& ini) const {
        ini.Set("game", game);
        ini.Set("update", update);
        ini.Set("gamepad", gamepad);
        ini.Set("player", player);
        ini.Set("language", kLanguageIds[language]);
        ini.Set("render", kRenderIds[render]);
        ini.Set("display", std::to_string(display));
        ini.Set("fps_limit", kFpsLimits[fps]);
        ini.Set("present_mode", std::to_string(present));
        ini.Set("upscaler", std::to_string(upscaler));
        ini.Set("sharpness", std::to_string(sharpness));
        ini.Set("fullscreen", fullscreen ? "1" : "0");
        ini.Set("monitor", std::to_string(monitor));
        ini.Set("monitor_name", monitor_name);
        ini.Set("update_check", update_never ? "0" : "1");
        ini.Set("menu_trace", menu_trace ? "1" : "0");
        ini.Set("clear_cache", clear_cache ? "1" : "0");
        ini.Set("frame_stats", frame_stats ? "1" : "0");
        ini.Set("validation", validation ? "1" : "0");
        ini.Set("log_dir", log_dir);
        if (!online_mode.empty()) ini.Set("online_mode", online_mode);
        ini.Set("online_server", join_address);
        ini.Set("host_address", host_address);
        ini.Set("welcome_text", welcome_text);
        ini.Set("welcome_box", welcome_box);
        ini.Set("shadnet_id", shadnet_id);
        ini.Set("shadnet_password", PasswordToIni(shadnet_password));
        ini.Set("dark", dark ? "1" : "0");
    }
};


// ---- the game folder: what sce_sys/param.sfo says ----
struct Sfo { std::string title, version; };  // version: APP_VER, or VERSION when that is higher (a backport's)
bool ReadSfo(const std::string& folder, Sfo& out) {
    size_t size = 0;
    auto* d = static_cast<unsigned char*>(SDL_LoadFile(Join(Join(folder, "sce_sys"), "param.sfo").c_str(), &size));
    if (!d) return false;
    auto u16 = [&](size_t o) { return o + 2 <= size ? unsigned(d[o] | d[o + 1] << 8) : 0u; };
    auto u32 = [&](size_t o) { return o + 4 <= size ? unsigned(d[o] | d[o + 1] << 8 | d[o + 2] << 16 | unsigned(d[o + 3]) << 24) : 0u; };
    bool ok = size >= 20 && !std::memcmp(d, "\0PSF", 4);
    if (ok) {
        const unsigned keys = u32(8), values = u32(12), count = u32(16);
        for (unsigned i = 0; i < count && 20 + i * 16 + 16 <= size; ++i) {
            const size_t e = 20 + size_t(i) * 16;
            const size_t key = keys + u16(e), value = values + size_t(u32(e + 12)), length = u32(e + 4);
            if (key >= size || value + length > size) continue;
            const std::string name(reinterpret_cast<const char*>(d + key), strnlen(reinterpret_cast<const char*>(d + key), size - key));
            std::string text(reinterpret_cast<const char*>(d + value), length);
            text = text.substr(0, text.find('\0'));
            if (name == "TITLE_ID") out.title = text;
            else if (name == "APP_VER") { if (text > out.version) out.version = text; }
            else if (name == "VERSION") { if (text > out.version) out.version = text; }
        }
    }
    SDL_free(d);
    return ok;
}
// Release folders (EP0006-CUSA11116_00-NHLICEHOCKEY2019-A0100-V0100_CZAR, ...-V0160_CZAR): the
// other releases of the same game beside a folder, as (version, folder); scripts/merge_update.py
// pairs them the same way (the oldest is the base game, the newest the update).
bool ReleaseKey(const std::string& name, std::string& game, int& version) {
    static const std::regex release(R"((CUSA\d{5}).*-A(\d{4})-V(\d{4}))", std::regex::icase);
    std::smatch m;
    if (name.size() >= 7 && SDL_strcasecmp(name.c_str() + name.size() - 7, "-merged") == 0) return false;
    if (!std::regex_search(name, m, release)) return false;
    game = m[1].str() + "-A" + m[2].str();
    for (auto& ch : game) ch = char(SDL_toupper(ch));
    version = std::stoi(m[3].str());
    return true;
}
struct Releases { std::string parent, self, game; std::vector<std::pair<int, std::string>> found; };
SDL_EnumerationResult SDLCALL ReleaseEntry(void* data, const char*, const char* name) {
    auto& r = *static_cast<Releases*>(data);
    std::string game;
    int version = 0;
    const std::string path = Join(r.parent, name);
    if (name != r.self && ReleaseKey(name, game, version) && game == r.game && IsFile(Join(path, "eboot.bin")))
        r.found.emplace_back(version, path);
    return SDL_ENUM_CONTINUE;
}
std::vector<std::pair<int, std::string>> OtherReleases(const std::string& folder, int& version) {
    Releases r;
    r.self = Basename(folder);
    if (!ReleaseKey(r.self, r.game, version)) return {};
    r.parent = Parent(folder);
    SDL_EnumerateDirectory(r.parent.c_str(), ReleaseEntry, &r);
    return r.found;
}

enum class FolderState { None, Ready, MergeOnPlay, NoUpdate, OtherGame, NotAGame };
struct FolderCheck {
    FolderState state = FolderState::None;
    std::string message;
};
FolderCheck CheckFolder(const std::string& folder, const std::string& update = "") {
    FolderCheck c;
    if (folder.empty()) {
        c.message = std::string(GAME_TITLE_ID_2) != GAME_TITLE_ID
                        ? "Choose the " GAME_TITLE_ID " or " GAME_TITLE_ID_2 " folder of your PS4 dump."
                        : "Choose the " GAME_TITLE_ID " folder of your PS4 dump.";
        return c;
    }
    Sfo sfo;
    if (!IsFile(Join(folder, "eboot.bin")) || !ReadSfo(folder, sfo)) {
        c.state = FolderState::NotAGame;
        c.message = "This isn't a PS4 game folder: choose the one with eboot.bin and sce_sys in it.";
        return c;
    }
    if (sfo.title != GAME_TITLE_ID && sfo.title != GAME_TITLE_ID_2) {
        c.state = FolderState::OtherGame;
        c.message = std::string(GAME_TITLE_ID_2) != GAME_TITLE_ID
                        ? "This is " + sfo.title + ", not " GAME_NAME " " GAME_TITLE_ID " (" GAME_REGION ") or " GAME_TITLE_ID_2
                              " (" GAME_REGION_2 ")."
                        : "This is " + sfo.title + ", not " GAME_NAME " " GAME_TITLE_ID " (" GAME_REGION ").";
        return c;
    }
    // The update folder the player chose (dumped somewhere else): merged over this folder at Play.
    if (!update.empty() && update != folder) {
        Sfo patch;
        if (!IsFile(Join(update, "eboot.bin")) || !ReadSfo(update, patch)) {
            c.state = FolderState::NoUpdate;
            c.message = "The update folder has no eboot.bin and sce_sys: choose the folder of the dumped " GAME_UPDATE " update.";
        } else if (patch.title != sfo.title) {
            c.state = FolderState::NoUpdate;
            c.message = "The update folder is " + patch.title + ", the game folder " + sfo.title + ": choose the update of this game.";
        } else if (patch.version < GAME_UPDATE) {
            c.state = FolderState::NoUpdate;
            c.message = "The update folder holds " + patch.version + ", not the " GAME_UPDATE " update.";
        } else {
            c.state = FolderState::MergeOnPlay;
            c.message = "Game found, with update " + patch.version + " from the update folder: they're merged when you press Play.";
        }
        return c;
    }
    // Release folders: the base game and its update side by side under their release names.
    int own = 0;
    const auto releases = OtherReleases(folder, own);
    for (const auto& [version, path] : releases) {
        Sfo other;
        if (version < own && ReadSfo(path, other)) {
            c.state = FolderState::MergeOnPlay;
            c.message = "Update " + sfo.version + " found, with the base game beside it: they're merged when you press Play.";
            return c;
        }
        if (version > own && ReadSfo(path, other) && other.version >= GAME_UPDATE) {
            c.state = FolderState::MergeOnPlay;
            c.message = "Base game found, with update " + other.version + " beside it: they're merged when you press Play.";
            return c;
        }
    }
    if (sfo.version >= GAME_UPDATE) {
        c.state = FolderState::Ready;
        c.message = GAME_NAME " " + sfo.version + " found. Ready to play.";
        return c;
    }
    // The base game: the update dumped beside it is merged when the game starts.
    for (const char* suffix : {"-patch", "-PATCH", "-update", "_patch"}) {
        Sfo patch;
        const std::string candidate = folder + suffix;
        if (IsDir(candidate) && ReadSfo(candidate, patch) && patch.version >= GAME_UPDATE) {
            c.state = FolderState::MergeOnPlay;
            c.message = "Base game found, with update " + patch.version + " beside it: they're merged when you press Play.";
            return c;
        }
    }
    c.state = FolderState::NoUpdate;
    c.message = "This is the base game (" + sfo.version + "). Put the " GAME_UPDATE " update next to it as " +
                Basename(folder) + "-patch.";
    return c;
}

// ---- the folder dialogs (their answers can come from another thread) ----
std::mutex g_dialog_lock;
std::string g_dialog_answer;
bool g_dialog_answered = false;
int g_dialog_target = 0;  // 0 the game folder, 1 the update folder, 2 the logs folder
void DialogAnswer(const char* const* files, int target) {
    std::lock_guard<std::mutex> lock(g_dialog_lock);
    if (files && files[0]) { g_dialog_answer = files[0]; g_dialog_answered = true; g_dialog_target = target; }
}
void SDLCALL FolderChosen(void* update, const char* const* files, int) { DialogAnswer(files, update ? 1 : 0); }
void SDLCALL LogFolderChosen(void*, const char* const* files, int) { DialogAnswer(files, 2); }

struct Gamepad { std::string guid, name; };
std::vector<Gamepad> ListGamepads() {
    std::vector<Gamepad> list;
    int count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; ++i) {
            char guid[64];
            SDL_GUIDToString(SDL_GetGamepadGUIDForID(ids[i]), guid, sizeof guid);
            const char* name = SDL_GetGamepadNameForID(ids[i]);
            list.push_back({guid, name ? name : "Controller"});
        }
        SDL_free(ids);
    }
    return list;
}

// ---- small helpers for the pages ----
std::string Lower(std::string s) {
    for (auto& ch : s) ch = char(SDL_tolower(ch));
    return s;
}
bool EndsWith(const std::string& s, const char* tail) {
    const size_t n = std::strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}
// "22 Dec 2026, 9:14 pm" in local time (ns: SDL_Time).
std::string FormatTime(Sint64 ns, bool with_time = true) {
    SDL_DateTime dt;
    if (ns <= 0 || !SDL_TimeToDateTime(ns, &dt, true)) return "";
    static const char* const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char out[64];
    if (with_time)
        SDL_snprintf(out, sizeof out, "%d %s %d, %d:%02d %s", dt.day, months[(dt.month + 11) % 12], dt.year,
                     dt.hour % 12 ? dt.hour % 12 : 12, dt.minute, dt.hour < 12 ? "am" : "pm");
    else
        SDL_snprintf(out, sizeof out, "%d %s %d", dt.day, months[(dt.month + 11) % 12], dt.year);
    return out;
}
std::string FormatBytes(Uint64 bytes) {
    char out[32];
    if (bytes >= (Uint64(1) << 30)) SDL_snprintf(out, sizeof out, "%.1f GB", double(bytes) / double(Uint64(1) << 30));
    else if (bytes >= (Uint64(1) << 20)) SDL_snprintf(out, sizeof out, "%.1f MB", double(bytes) / double(Uint64(1) << 20));
    else SDL_snprintf(out, sizeof out, "%u KB", unsigned((bytes + 1023) / 1024));
    return out;
}
std::string Stamp() {  // a folder name for now: "2026-12-22 21-40-05"
    SDL_Time now = 0;
    SDL_DateTime dt;
    if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &dt, true)) return "backup";
    char out[40];
    SDL_snprintf(out, sizeof out, "%04d-%02d-%02d %02d-%02d-%02d", dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
    return out;
}
std::vector<std::string> ListDir(const std::string& folder) {
    std::vector<std::string> names;
    SDL_EnumerateDirectory(folder.c_str(), [](void* data, const char*, const char* name) {
        static_cast<std::vector<std::string>*>(data)->push_back(name);
        return SDL_ENUM_CONTINUE;
    }, &names);
    std::sort(names.begin(), names.end());
    return names;
}
Uint64 TreeSize(const std::string& path) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path.c_str(), &info)) return 0;
    if (info.type == SDL_PATHTYPE_FILE) return info.size;
    Uint64 total = 0;
    if (info.type == SDL_PATHTYPE_DIRECTORY) for (const auto& name : ListDir(path)) total += TreeSize(Join(path, name));
    return total;
}
bool CopyTree(const std::string& from, const std::string& to) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(from.c_str(), &info)) return false;
    if (info.type == SDL_PATHTYPE_FILE) return SDL_CopyFile(from.c_str(), to.c_str());
    if (info.type != SDL_PATHTYPE_DIRECTORY || !SDL_CreateDirectory(to.c_str())) return false;
    bool ok = true;
    for (const auto& name : ListDir(from)) ok = CopyTree(Join(from, name), Join(to, name)) && ok;
    return ok;
}
bool RemoveTree(const std::string& path) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path.c_str(), &info)) return true;
    if (info.type == SDL_PATHTYPE_DIRECTORY) for (const auto& name : ListDir(path)) RemoveTree(Join(path, name));
    return SDL_RemovePath(path.c_str());
}

// ---- AES-128 (FIPS-197), for the trophy names: the player's own trophy key decrypts TROP.ESFM the
// way the game's runtime does (gpu/shim/bbgpu.cpp bbgpu_trophy_decrypt) ----
struct Aes128 {
    unsigned char rk[176];
    static unsigned char Sbox(int i) {
        static unsigned char box[256];
        static bool made = false;
        if (!made) {  // the S-box from the multiplicative inverse in GF(2^8) and the affine map
            unsigned char p = 1, q = 1;
            do {
                p = static_cast<unsigned char>(p ^ (p << 1) ^ (p & 0x80 ? 0x1B : 0));
                q ^= static_cast<unsigned char>(q << 1); q ^= static_cast<unsigned char>(q << 2); q ^= static_cast<unsigned char>(q << 4);
                if (q & 0x80) q ^= 0x09;
                const unsigned char x = static_cast<unsigned char>(q ^ ((q << 1) | (q >> 7)) ^ ((q << 2) | (q >> 6)) ^
                                                                   ((q << 3) | (q >> 5)) ^ ((q << 4) | (q >> 4)));
                box[p] = static_cast<unsigned char>(x ^ 0x63);
            } while (p != 1);
            box[0] = 0x63;
            made = true;
        }
        return box[i];
    }
    static unsigned char InvSbox(int i) {
        static unsigned char inv[256];
        static bool made = false;
        if (!made) { for (int k = 0; k < 256; ++k) inv[Sbox(k)] = static_cast<unsigned char>(k); made = true; }
        return inv[i];
    }
    static unsigned char Mul(unsigned char a, unsigned char b) {
        unsigned char r = 0;
        while (b) { if (b & 1) r ^= a; a = static_cast<unsigned char>((a << 1) ^ (a & 0x80 ? 0x1B : 0)); b >>= 1; }
        return r;
    }
    explicit Aes128(const unsigned char key[16]) {
        std::memcpy(rk, key, 16);
        unsigned char rcon = 1;
        for (int i = 16; i < 176; i += 4) {
            unsigned char t[4] = {rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1]};
            if (i % 16 == 0) {
                const unsigned char first = t[0];
                t[0] = static_cast<unsigned char>(Sbox(t[1]) ^ rcon); t[1] = Sbox(t[2]); t[2] = Sbox(t[3]); t[3] = Sbox(first);
                rcon = Mul(rcon, 2);
            }
            for (int k = 0; k < 4; ++k) rk[i + k] = static_cast<unsigned char>(rk[i - 16 + k] ^ t[k]);
        }
    }
    ~Aes128() { std::memset(rk, 0, sizeof rk); }
    void Encrypt(unsigned char s[16]) const {
        for (int k = 0; k < 16; ++k) s[k] ^= rk[k];
        for (int round = 1; round <= 10; ++round) {
            unsigned char t[16];
            for (int k = 0; k < 16; ++k) t[k] = Sbox(s[(k + 4 * (k % 4)) % 16]);  // SubBytes + ShiftRows
            for (int c = 0; c < 4 && round < 10; ++c) {
                unsigned char* col = t + 4 * c;
                const unsigned char a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                col[0] = static_cast<unsigned char>(Mul(a0, 2) ^ Mul(a1, 3) ^ a2 ^ a3);
                col[1] = static_cast<unsigned char>(a0 ^ Mul(a1, 2) ^ Mul(a2, 3) ^ a3);
                col[2] = static_cast<unsigned char>(a0 ^ a1 ^ Mul(a2, 2) ^ Mul(a3, 3));
                col[3] = static_cast<unsigned char>(Mul(a0, 3) ^ a1 ^ a2 ^ Mul(a3, 2));
            }
            for (int k = 0; k < 16; ++k) s[k] = static_cast<unsigned char>(t[k] ^ rk[16 * round + k]);
        }
    }
    void Decrypt(unsigned char s[16]) const {
        for (int k = 0; k < 16; ++k) s[k] ^= rk[160 + k];
        for (int round = 9; round >= 0; --round) {
            unsigned char t[16];
            for (int k = 0; k < 16; ++k) t[(k + 4 * (k % 4)) % 16] = InvSbox(s[k]);  // InvShiftRows + InvSubBytes
            for (int k = 0; k < 16; ++k) t[k] ^= rk[16 * round + k];
            for (int c = 0; c < 4 && round > 0; ++c) {
                unsigned char* col = t + 4 * c;
                const unsigned char a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                col[0] = static_cast<unsigned char>(Mul(a0, 14) ^ Mul(a1, 11) ^ Mul(a2, 13) ^ Mul(a3, 9));
                col[1] = static_cast<unsigned char>(Mul(a0, 9) ^ Mul(a1, 14) ^ Mul(a2, 11) ^ Mul(a3, 13));
                col[2] = static_cast<unsigned char>(Mul(a0, 13) ^ Mul(a1, 9) ^ Mul(a2, 14) ^ Mul(a3, 11));
                col[3] = static_cast<unsigned char>(Mul(a0, 11) ^ Mul(a1, 13) ^ Mul(a2, 9) ^ Mul(a3, 14));
            }
            std::memcpy(s, t, 16);
        }
    }
};

// ---- trophies: what the game's runtime keeps (src/runtime_trophy.c) ----
struct TrophyItem {
    int id = 0;
    char grade = 0;        // P, G, S, B; 0 without the names
    bool hidden = false;
    std::string name, detail;
    Sint64 unlocked = 0;   // unix seconds, 0 locked
    std::vector<unsigned char> picture;  // kPicture x kPicture RGBA, empty without one
};
constexpr int kPicture = 96;
struct Trophies {
    std::vector<TrophyItem> items;
    bool have_trp = false, have_names = false;
    bool key_helps = true;
    std::string key_note;  // why there are no names
};
unsigned Be32(const unsigned char* p) { return unsigned(p[0]) << 24 | unsigned(p[1]) << 16 | unsigned(p[2]) << 8 | p[3]; }
Uint64 Be64(const unsigned char* p) { return Uint64(Be32(p)) << 32 | Be32(p + 4); }
bool HexKey(const char* s, unsigned char key[16]) {
    while (*s == ' ' || *s == '\t' || *s == '"') ++s;
    for (int i = 0; i < 16; ++i) {
        if (!SDL_isxdigit(s[2 * i]) || !SDL_isxdigit(s[2 * i + 1])) return false;
        const char pair[3] = {s[2 * i], s[2 * i + 1], 0};
        key[i] = static_cast<unsigned char>(std::strtoul(pair, nullptr, 16));
    }
    return true;
}
std::string LoadText(const std::string& path) {
    size_t size = 0;
    char* text = static_cast<char*>(SDL_LoadFile(path.c_str(), &size));
    if (!text) return "";
    std::string out(text, size);
    SDL_free(text);
    return out;
}
// The release trophy key in a shadPS4 keys.json: a hex string, or the byte array nlohmann writes.
bool TrophyKeyInJson(const std::string& path, unsigned char key[16]);
// The trophy key: trophy_key= in bbport.ini, else keys.json in the port's own user folder (as the
// runtime looks for it), else the key the player already set in shadPS4 (its user folder; older
// versions keep it in config.toml). Read only: it is never copied or logged.
bool FindTrophyKey(const std::string& data, unsigned char key[16]) {
    std::vector<std::string> inis;
    if (!Env("BB_CONFIG").empty()) inis.push_back(Env("BB_CONFIG"));
    inis.push_back(Join(data, "bbport.ini"));
    for (const auto& ini : inis) {
        const std::string text = LoadText(ini);
        const size_t at = text.find("trophy_key=");
        if (at != std::string::npos && (at == 0 || text[at - 1] == '\n') && HexKey(text.c_str() + at + 11, key)) return true;
    }
    if (TrophyKeyInJson(Join(Join(data, "user"), "keys.json"), key)) return true;
#ifdef _WIN32
    const std::string base = Env("APPDATA");
#else
    const std::string base = Env("XDG_DATA_HOME").empty() ? Join(Env("HOME"), ".local/share") : Env("XDG_DATA_HOME");
#endif
    if (base.empty()) return false;
    const std::string shad = Join(base, "shadPS4");
    if (TrophyKeyInJson(Join(shad, "keys.json"), key)) return true;
    const std::string toml = LoadText(Join(shad, "config.toml"));
    for (size_t at = toml.find("TrophyKey"); at != std::string::npos; at = toml.find("TrophyKey", at + 9)) {
        if (at != 0 && toml[at - 1] != '\n') continue;
        const size_t quote = toml.find_first_not_of(" =", at + 9);
        if (quote != std::string::npos && toml[quote] == '"' && HexKey(toml.c_str() + quote + 1, key)) return true;
    }
    return false;
}
bool TrophyKeyInJson(const std::string& path, unsigned char key[16]) {
    const std::string json = LoadText(path);
    size_t at = json.find("\"ReleaseTrophyKey\"");
    if (at == std::string::npos) return false;
    at += 18;
    while (at < json.size() && (json[at] == ' ' || json[at] == ':' || json[at] == '\n' || json[at] == '\r' || json[at] == '\t')) ++at;
    if (at < json.size() && json[at] == '"') return HexKey(json.c_str() + at + 1, key);
    if (at >= json.size() || json[at] != '[') return false;
    const char* p = json.c_str() + at + 1;
    for (int i = 0; i < 16; ++i) {
        while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') ++p;
        if (!SDL_isdigit(*p)) return false;
        char* end = nullptr;
        key[i] = static_cast<unsigned char>(std::strtoul(p, &end, 10));
        p = end;
        while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') ++p;
        if (*p != (i == 15 ? ']' : ',')) return false;
        ++p;
    }
    return true;
}
std::string XmlText(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        static const struct { const char* entity; char ch; } entities[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
        bool done = false;
        for (const auto& e : entities) {
            const size_t n = std::strlen(e.entity);
            if (s.compare(i, n, e.entity) == 0) { out += e.ch; i += n; done = true; break; }
        }
        if (!done) out += s[i++];
    }
    return out;
}
std::string XmlAttribute(const std::string& tag, const char* name) {
    const std::string pattern = std::string(" ") + name + "=\"";
    const size_t at = tag.find(pattern);
    if (at == std::string::npos) return "";
    const size_t from = at + pattern.size(), to = tag.find('"', from);
    return to == std::string::npos ? "" : XmlText(tag.substr(from, to - from));
}
std::string XmlElement(const std::string& body, const char* name) {
    const std::string open = std::string("<") + name + ">", close = std::string("</") + name + ">";
    const size_t at = body.find(open);
    if (at == std::string::npos) return "";
    const size_t from = at + open.size(), to = body.find(close, from);
    return to == std::string::npos ? "" : XmlText(body.substr(from, to - from));
}
// A PNG of the trophy file, scaled to kPicture (the average of the pixels under each one).
std::vector<unsigned char> TrophyPicture(const unsigned char* png, Uint64 length) {
    std::vector<unsigned char> out;
    int w = 0, h = 0, channels = 0;
    if (length > (8u << 20) || !stbi_info_from_memory(png, int(length), &w, &h, &channels) || w < 1 || h < 1 || w > 2048 || h > 2048) return out;
    unsigned char* rgba = stbi_load_from_memory(png, int(length), &w, &h, &channels, 4);
    if (!rgba) return out;
    out.resize(size_t(kPicture) * kPicture * 4);
    for (int y = 0; y < kPicture; ++y) for (int x = 0; x < kPicture; ++x) {
        const int x0 = x * w / kPicture, x1 = std::max(x0 + 1, (x + 1) * w / kPicture), y0 = y * h / kPicture, y1 = std::max(y0 + 1, (y + 1) * h / kPicture);
        unsigned sum[4] = {}, n = 0;
        for (int v = y0; v < y1; ++v) for (int u = x0; u < x1; ++u, ++n)
            for (int c = 0; c < 4; ++c) sum[c] += rgba[(size_t(v) * size_t(w) + size_t(u)) * 4 + size_t(c)];
        for (int c = 0; c < 4; ++c) out[(size_t(y) * kPicture + size_t(x)) * 4 + size_t(c)] = static_cast<unsigned char>(sum[c] / n);
    }
    stbi_image_free(rgba);
    return out;
}
// The port's own settings file (bbport.ini, BB_CONFIG), shared with the menu in the game: one key read or
// written, the other lines and comments kept as they are.
std::string PortFile(const std::string& data) { return Env("BB_CONFIG").empty() ? Join(data, "bbport.ini") : Env("BB_CONFIG"); }
std::string PortValue(const std::string& data, const std::string& key) {
    const std::string all = "\n" + LoadText(PortFile(data)), find = "\n" + key + "=";
    const size_t at = all.find(find);
    return at == std::string::npos ? "" : Trim(all.substr(at + find.size(), all.find('\n', at + 1) - at - find.size()));
}
bool SetPortValue(const std::string& data, const std::string& key, const std::string& value) {
    const std::string path = PortFile(data), all = LoadText(path), find = key + "=";
    std::string out;
    for (size_t at = 0; at < all.size();) {
        size_t end = all.find('\n', at);
        end = end == std::string::npos ? all.size() : end + 1;
        if (all.compare(at, find.size(), find)) out += all.substr(at, end - at);
        at = end;
    }
    if (!out.empty() && out.back() != '\n') out += '\n';
    out += find + value + "\n";
    return SDL_SaveFile(path.c_str(), out.data(), out.size());
}
Trophies LoadTrophies(const std::string& game, const std::string& data, bool pictures) {
    Trophies t;
    // Unlocks: trophies.json, {"id": N, ..., "unix": T} objects.
    std::vector<Sint64> unlocked(128, 0);
    const std::string json = LoadText(Join(Join(data, "user"), "trophies.json"));
    for (size_t p = 0; (p = json.find("\"id\"", p)) != std::string::npos;) {
        p += 4;
        while (p < json.size() && (json[p] == ' ' || json[p] == ':')) ++p;
        const int id = std::atoi(json.c_str() + p);
        const size_t end = json.find('}', p), when = json.find("\"unix\"", p);
        if (when == std::string::npos || (end != std::string::npos && when > end)) continue;
        size_t v = when + 6;
        while (v < json.size() && (json[v] == ' ' || json[v] == ':')) ++v;
        const long long seconds = std::atoll(json.c_str() + v);
        if (id >= 0 && id < 128) unlocked[size_t(id)] = seconds > 0 ? seconds : 1;
    }
    // The game's trophy file: TROPnnn.PNG for each trophy, TROP.ESFM (encrypted) for the names.
    size_t size = 0;
    const std::string sce_sys = Join(game, "sce_sys");
    auto* trp = static_cast<unsigned char*>(game.empty() ? nullptr : SDL_LoadFile(Join(Join(sce_sys, "trophy"), "trophy00.trp").c_str(), &size));
    int count = 0;
    std::vector<std::vector<unsigned char>> art(128);
    Uint64 esfm_offset = 0, esfm_length = 0;
    if (trp && size >= 0x60 && Be32(trp) == 0xDCA24D00u) {
        const unsigned entries = Be32(trp + 0x10), entry_size = Be32(trp + 0x14);
        if (entry_size >= 0x40 && entries < 4096 && 0x60 + Uint64(entries) * entry_size <= size) {
            t.have_trp = true;
            for (unsigned i = 0; i < entries; ++i) {
                const unsigned char* e = trp + 0x60 + size_t(i) * entry_size;
                const std::string name(reinterpret_cast<const char*>(e), strnlen(reinterpret_cast<const char*>(e), 32));
                const Uint64 offset = Be64(e + 32), length = Be64(e + 40);
                if (offset > size || length > size - offset) continue;
                int id = 0;
                char tail[8] = "";
                if (std::sscanf(name.c_str(), "TROP%3d.%3s", &id, tail) == 2 && Lower(tail) == "png" && id >= 0 && id < 128) {
                    count = std::max(count, id + 1);
                    if (pictures) art[size_t(id)] = TrophyPicture(trp + offset, length);
                }
                if (Lower(name) == "trop.esfm") esfm_offset = offset, esfm_length = length;
            }
        }
    }
    // Names: the player's trophy key and the game's NP communication id (sce_sys/npbind.dat).
    std::string xml;
    unsigned char key[16];
    if (!t.have_trp) {
        t.key_note = "";
    } else if (esfm_length <= 32 || (esfm_length - 16) % 16) {
        t.key_note = "The trophy file has no names to read.";
        t.key_helps = false;
    } else if (!FindTrophyKey(data, key)) {
        t.key_note = "No trophy key found, so trophies are numbered.";
    } else {
        const std::string npbind = LoadText(Join(sce_sys, "npbind.dat"));
        std::string comm;
        for (size_t i = 0; i + 12 <= npbind.size() && comm.empty(); ++i) {
            if (npbind.compare(i, 4, "NPWR") || npbind[i + 9] != '_') continue;
            bool ok = true;
            for (size_t k = 4; k < 12 && ok; ++k) ok = k == 9 || SDL_isdigit(npbind[i + k]);
            if (ok) comm = npbind.substr(i, 12);
        }
        if (comm.empty()) {
            t.key_note = "The game's npbind.dat has no NP communication id: trophies are numbered.";
        } else {
            unsigned char derived[16] = {};
            std::memcpy(derived, comm.data(), comm.size());
            Aes128(key).Encrypt(derived);  // CBC with a zero IV over one block
            const Aes128 aes(derived);
            std::memset(derived, 0, sizeof derived);
            unsigned char iv[16];
            std::memcpy(iv, trp + esfm_offset, 16);
            const unsigned char* in = trp + esfm_offset + 16;
            xml.resize(size_t(esfm_length - 16));
            for (size_t b = 0; b < xml.size(); b += 16) {
                unsigned char block[16];
                std::memcpy(block, in + b, 16);
                aes.Decrypt(block);
                for (int k = 0; k < 16; ++k) xml[b + size_t(k)] = char(block[k] ^ iv[k]);
                std::memcpy(iv, in + b, 16);
            }
            if (xml.find("<trophyconf") == std::string::npos) {
                xml.clear();
                t.key_note = "The trophy key doesn't open this game's trophy names: trophies are numbered.";
            }
        }
        std::memset(key, 0, sizeof key);
    }
    SDL_free(trp);
    std::vector<TrophyItem> named;
    for (size_t p = 0; !xml.empty() && (p = xml.find("<trophy ", p)) != std::string::npos;) {
        const size_t tag_end = xml.find('>', p);
        if (tag_end == std::string::npos) break;
        size_t close = xml.find("</trophy>", tag_end);
        if (close == std::string::npos) close = xml.size();
        const std::string tag = xml.substr(p, tag_end - p), body = xml.substr(tag_end, close - tag_end);
        TrophyItem item;
        item.id = std::atoi(XmlAttribute(tag, "id").c_str());
        item.grade = XmlAttribute(tag, "ttype").c_str()[0];
        item.hidden = XmlAttribute(tag, "hidden") == "yes";
        item.name = XmlElement(body, "name");
        item.detail = XmlElement(body, "detail");
        if (item.id >= 0 && item.id < 128) { named.push_back(item); count = std::max(count, item.id + 1); }
        p = tag_end;
    }
    t.have_names = !named.empty();
    for (int id = 0; id < count; ++id) {
        TrophyItem item;
        item.id = id;
        for (const auto& n : named) if (n.id == id) item = n;
        item.unlocked = unlocked[size_t(id)];
        item.picture = std::move(art[size_t(id)]);
        t.items.push_back(item);
    }
    return t;
}

// ---- saves: <data>/user/savedata/<user>/<title>/<dir> and <dir>.sce_sys/param.bin (src/runtime_savedata.c) ----
struct SaveItem { std::string title, subtitle, path, meta, relative; Sint64 modified = 0; Uint64 bytes = 0; };
struct Backup { std::string name, path; Sint64 modified = 0; Uint64 bytes = 0; };
std::vector<SaveItem> ListSaves(const std::string& root) {
    std::vector<SaveItem> saves;
    for (const auto& user : ListDir(root)) {
        const std::string user_dir = Join(root, user);
        if (!IsDir(user_dir)) continue;
        for (const auto& title : ListDir(user_dir)) {
            const std::string title_dir = Join(user_dir, title);
            if (!IsDir(title_dir) || title.find('.') != std::string::npos) continue;
            for (const auto& name : ListDir(title_dir)) {
                const std::string path = Join(title_dir, name);
                if (EndsWith(name, ".sce_sys") || !IsDir(path)) continue;
                SaveItem s;
                s.path = path;
                s.meta = path + ".sce_sys";
                s.relative = Join(Join(user, title), name);
                size_t size = 0;
                if (auto* p = static_cast<char*>(SDL_LoadFile(Join(s.meta, "param.bin").c_str(), &size))) {
                    if (size >= 256) {
                        s.title.assign(p, strnlen(p, 128));
                        s.subtitle.assign(p + 128, strnlen(p + 128, 128));
                    }
                    SDL_free(p);
                }
                if (s.title.empty()) s.title = name;
                SDL_PathInfo info;
                if (SDL_GetPathInfo(Join(s.meta, "param.bin").c_str(), &info) || SDL_GetPathInfo(path.c_str(), &info))
                    s.modified = info.modify_time;
                s.bytes = TreeSize(path) + TreeSize(s.meta);
                saves.push_back(s);
            }
        }
    }
    std::sort(saves.begin(), saves.end(), [](const SaveItem& a, const SaveItem& b) { return a.modified > b.modified; });
    return saves;
}
std::vector<Backup> ListBackups(const std::string& folder) {
    std::vector<Backup> list;
    for (const auto& name : ListDir(folder)) {
        Backup b;
        b.name = name;
        b.path = Join(folder, name);
        SDL_PathInfo info;
        if (!SDL_GetPathInfo(b.path.c_str(), &info) || info.type != SDL_PATHTYPE_DIRECTORY) continue;
        b.modified = info.modify_time;
        b.bytes = TreeSize(b.path);
        list.push_back(b);
    }
    std::sort(list.begin(), list.end(), [](const Backup& a, const Backup& b) { return a.name > b.name; });
    return list;
}

// ---- Host server: this PC's IPv4 addresses a friend can reach (the Windows launcher checks the one chosen) ----
struct Address { std::string ip, label; };
std::vector<Address> LocalAddresses() {
    std::vector<Address> list;
#ifdef _WIN32
    using GetAdapters = ULONG(WINAPI*)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG);
    HMODULE module = LoadLibraryW(L"iphlpapi.dll");
    if (!module) return list;
    GetAdapters get = nullptr;
    if (FARPROC f = GetProcAddress(module, "GetAdaptersAddresses")) std::memcpy(&get, &f, sizeof get);
    ULONG size = 32768;
    std::vector<unsigned char> buffer(size);
    auto* first = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
    ULONG r = get ? get(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, first, &size) : ERROR_NOT_SUPPORTED;
    if (r == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(size);
        first = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
        r = get(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, first, &size);
    }
    for (auto* a = r == NO_ERROR ? first : nullptr; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        char name[128] = "";
        WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, name, sizeof name, nullptr, nullptr);
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const auto* in = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
            const auto* b = reinterpret_cast<const unsigned char*>(&in->sin_addr);
            if (b[0] == 127 || (b[0] == 169 && b[1] == 254)) continue;
            char ip[32];
            SDL_snprintf(ip, sizeof ip, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
            const std::string adapter = name;
            const bool vpn = Lower(adapter).find("tailscale") != std::string::npos || Lower(adapter).find("zerotier") != std::string::npos ||
                             Lower(adapter).find("hamachi") != std::string::npos || Lower(adapter).find("radmin") != std::string::npos;
            list.push_back({ip, vpn ? adapter : (b[0] == 100 && b[1] >= 64 && b[1] < 128) ? "Tailscale" : "LAN"});
        }
    }
    FreeLibrary(module);
#endif
    return list;
}

int PlayerNameFilter(ImGuiInputTextCallbackData* data) {
    return data->EventChar >= 32 && data->EventChar < 127 ? 0 : 1;  // the game shows ASCII names
}

// ---- settings profiles: <data>/profiles/<name>.ini holds the graphics, online mode and controls of
// sacredfire.ini (kProfileKeys). Picking one copies them into sacredfire.ini, so what runs the game
// needs to know nothing about profiles. Folders, the ShadNet account and Advanced are shared, and the
// password is never written to a profile: players may pass them on. ----
const char* const kProfileKeys[] = {"render", "display", "monitor", "monitor_name", "fullscreen", "fps_limit", "present_mode", "upscaler", "sharpness",
                                    "online_mode", "online_server", "player", "gamepad", "language"};
constexpr size_t kProfileNameMax = 24;
struct Profile { std::string name; Ini values; };
// The file name of a profile: its name without what Windows doesn't allow in one.
std::string ProfileStem(const std::string& name) {
    std::string out;
    for (char ch : name) out += (static_cast<unsigned char>(ch) < 32 || std::strchr("<>:\"/\\|?*", ch)) ? '_' : ch;
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    static const std::regex reserved("(con|prn|aux|nul|com[0-9]|lpt[0-9])(\\..*)?", std::regex::icase);
    if (out.empty() || std::regex_match(out, reserved)) out += "_";
    return out;
}
struct Profiles {
    std::string folder;
    std::vector<Profile> list;
    int active = 0;

    static Ini Pick(const Ini& all) {
        Ini out;
        for (const char* key : kProfileKeys) out.Set(key, all.Get(key));
        return out;
    }
    // The defaults a new profile starts with (and what a key missing from a file means).
    static Ini Defaults() {
        Ini all;
        Settings().To(all);
        Ini out = Pick(all);
        out.Set("online_mode", "offline");
        return out;
    }
    std::string Path(const std::string& name) const { return Join(folder, ProfileStem(name) + ".ini"); }
    int Find(const std::string& name) const {  // by file name, so two profiles never share a file
        for (size_t i = 0; i < list.size(); ++i) if (Lower(ProfileStem(list[i].name)) == Lower(ProfileStem(name))) return int(i);
        return -1;
    }
    std::string Free(const std::string& base) const {
        std::string name = base;
        for (int i = 2; Find(name) >= 0; ++i) name = base + " " + std::to_string(i);
        return name;
    }
    bool Write(const Profile& p) const {
        if (!SDL_CreateDirectory(folder.c_str())) return false;
        Ini file;
        file.path = Path(p.name);
        file.items = Pick(p.values).items;
        return file.Save();
    }
    // The folder's profiles; the one named active takes the settings in use now (the Windows launcher may have
    // changed them). None, or that one gone: the settings in use become a profile, nothing is lost.
    void Load(const std::string& data, const std::string& active_name, const Ini& current) {
        folder = Join(data, "profiles");
        list.clear();
        for (const auto& file : ListDir(folder)) {
            if (file.size() < 5 || Lower(file.substr(file.size() - 4)) != ".ini") continue;
            Profile p;
            p.name = file.substr(0, file.size() - 4);
            Ini read;
            read.path = Join(folder, file);
            read.Load();
            p.values = Defaults();
            for (const char* key : kProfileKeys)
                for (const auto& item : read.items) if (item.first == key) p.values.Set(key, item.second);
            list.push_back(p);
        }
        Sort();
        active = active_name.empty() ? -1 : Find(active_name);
        if (active < 0) {
            const std::string name = Free("Default");
            list.push_back({name, Pick(current)});
            Write(list.back());
            Sort();
            active = Find(name);
        } else {
            list[size_t(active)].values = Pick(current);
        }
    }
    void Sort() {  // Default first, then by name
        std::stable_sort(list.begin(), list.end(), [](const Profile& a, const Profile& b) {
            const bool da = a.name == "Default", db = b.name == "Default";
            return da != db ? da : Lower(a.name) < Lower(b.name);
        });
    }
    // "1080p to 1440p, FSR 1.0"
    static std::string Summary(const Ini& v) {
        const std::string game = kRenderNames[Settings::RenderOf(v)];
        const int display = v.GetInt("display", 0, Count(kDisplayNames));
        return game + (display == 0 || game == kDisplayNames[display] ? "" : std::string(" to ") + kDisplayNames[display]) + ", " +
               kUpscalerNames[UpscalerOf(v.GetInt("upscaler", 0, 3))];
    }
};

// ---- the window's title bar ----
// Windows 11 draws it in the theme's colours (Windows 10 ignores them and gets its light or dark one).
#ifdef _WIN32
void StyleTitleBar(SDL_Window* window, const Theme& t, bool dark) {
    auto* hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    static HRESULT(WINAPI * set)(HWND, DWORD, LPCVOID, DWORD) = nullptr;
    if (!set) {
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        if (FARPROC f = dwm ? GetProcAddress(dwm, "DwmSetWindowAttribute") : nullptr) std::memcpy(&set, &f, sizeof set);
    }
    // No icon and no name in the bar (the window shows its own); the taskbar and Alt+Tab keep both.
    static bool bare = false;
    if (hwnd && !bare) {
        bare = true;
        HRESULT(WINAPI * attribute)(HWND, int, void*, DWORD) = nullptr;
        HMODULE theme = LoadLibraryW(L"uxtheme.dll");
        if (FARPROC f = theme ? GetProcAddress(theme, "SetWindowThemeAttribute") : nullptr) std::memcpy(&attribute, &f, sizeof attribute);
        struct { DWORD flags, mask; } options = {7, 7};  // WTNCA_NODRAWCAPTION | WTNCA_NODRAWICON | WTNCA_NOSYSMENU
        if (attribute) attribute(hwnd, 1, &options, sizeof options);  // WTA_NONCLIENT
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    if (!hwnd || !set) return;
    const auto ref = [](unsigned rgb) { return COLORREF(RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255)); };
    const BOOL on = dark;
    const COLORREF caption = ref(t.bg), text = ref(t.title), border = ref(t.border);
    set(hwnd, 20, &on, sizeof on);  // DWMWA_USE_IMMERSIVE_DARK_MODE
    set(hwnd, 34, &border, sizeof border);    // DWMWA_BORDER_COLOR
    set(hwnd, 35, &caption, sizeof caption);  // DWMWA_CAPTION_COLOR
    set(hwnd, 36, &text, sizeof text);        // DWMWA_TEXT_COLOR
}
#else
void StyleTitleBar(SDL_Window*, const Theme&, bool) {}
#endif
// The graphics card's name, for the side panel ("" when it isn't known).
std::string GraphicsCard() {
#ifdef _WIN32
    DISPLAY_DEVICEW d = {};
    d.cb = sizeof d;
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &d, 0); ++i) {
        if (!(d.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE)) continue;
        char name[256] = "";
        WideCharToMultiByte(CP_UTF8, 0, d.DeviceString, -1, name, sizeof name, nullptr, nullptr);
        std::string out = name;
        for (const char* brand : {"NVIDIA GeForce ", "NVIDIA ", "AMD "}) if (out.rfind(brand, 0) == 0) { out.erase(0, std::strlen(brand)); break; }
        return out;
    }
#endif
    return "";
}

// ---- the game run ----
struct Run {
    SDL_Process* process = nullptr;
    Uint64 started = 0;
    std::string status;   // the last run's outcome, shown in the Play bar
    Tone tone = Tone::Plain;
};

// The fonts: Inter for the text, Barlow Condensed for the titles (launcher/imgui/fonts).
enum Face { Regular, Medium, SemiBold, Title, Heavy, HeavyItalic, kFaces };
struct Fonts { ImFont* face[kFaces] = {}; };
// ImGui sizes a font by its ascent + descent, the design by its em.
constexpr float kLine[kFaces] = {1.21f, 1.21f, 1.21f, 1.2f, 1.2f, 1.2f};

enum class Page { Settings, Trophies, Saves };
constexpr int kPages = 3;

// The design: 1280 x 836 below the title bar. The window opens at that size and no smaller; a larger
// window shows the same design larger, a screen without room for it (a Steam Deck) a little smaller.
constexpr float kDesignW = 1280.0f, kDesignH = 836.0f, kTopH = 58.0f, kSubH = 56.0f, kBarH = 84.0f, kPadX = 44.0f;
constexpr float kControlW = 290.0f, kControlH = 48.0f, kAsideW = 330.0f, kAsideGap = 44.0f;
constexpr float kLean = 0.158f;  // skewX(-9deg), the tabs' and buttons' lean

// The newest release, asked in the background: scripts/self_update.py check, as the Windows launcher does.
struct UpdateCheck {
    enum State { Idle, Asking, Latest, Newer, Failed } state = Idle;
    SDL_Process* process = nullptr;
    std::string text, latest;
    void Start(const Places& p) {
        if (process) return;
        const std::string script = Join(Join(p.root, "scripts"), "self_update.py");
#ifdef _WIN32
        const std::string python = Join(Join(p.root, "python"), "python.exe");
#else
        const std::string python = "python3";
#endif
        text.clear();
        state = Failed;
        if (!IsFile(script)) return;
        const char* args[] = {python.c_str(), script.c_str(), "check", p.version.c_str(), nullptr};
        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
#ifdef _WIN32
        SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);  // no console window
#endif
        process = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
        if (process) state = Asking;
    }
    void Poll() {
        if (!process) return;
        const auto read = [&] {
            char buffer[512];
            SDL_IOStream* out = SDL_GetProcessOutput(process);
            for (size_t n; out && text.size() < 65536 && (n = SDL_ReadIO(out, buffer, sizeof buffer)) > 0;) text.append(buffer, n);
        };
        read();
        int code = 0;
        if (!SDL_WaitProcess(process, false, &code)) return;
        read();
        SDL_DestroyProcess(process);
        process = nullptr;
        const auto value = [&](const std::string& key) {
            const size_t at = ("\n" + text).find("\n" + key + "=");
            return at == std::string::npos ? std::string() : Trim(text.substr(at + key.size() + 1, text.find('\n', at) - at - key.size() - 1));
        };
        latest = value("latest");
        state = latest.empty() ? Failed : value("newer") == "1" ? Newer : Latest;
    }
    ~UpdateCheck() { if (process) SDL_DestroyProcess(process); }
};

class Launcher {
public:
    Launcher(SDL_Window* window, SDL_Renderer* renderer, Fonts fonts) : window_(window), renderer_(renderer), fonts_(fonts) {
        places_ = FindPlaces();
        ini_.path = Join(places_.data, "sacredfire.ini");
        ini_.Load();
        settings_.From(ini_);
        if (!Env("BB_GAME_DIR").empty()) settings_.game = Env("BB_GAME_DIR"), settings_.update.clear();  // its update: beside it
        if (!Env("BB_LAUNCHER_DARK").empty()) settings_.dark = Env("BB_LAUNCHER_DARK") == "1";
        // This launcher's own choices: the Windows launcher keeps only the sacredfire.ini keys it knows.
        own_.path = Join(places_.data, "launcher.ini");
        own_.Load();
        const std::string theme = Env("BB_LAUNCHER_THEME").empty() ? own_.Get("theme") : Env("BB_LAUNCHER_THEME");
        for (int i = 0; i < kThemeCount; ++i) if (theme == kThemes[i].id) theme_ = i;
        ApplyTheme();
        Ini now;
        settings_.To(now);
        if (now.Get("online_mode").empty()) now.Set("online_mode", "offline");
        profiles_.Load(places_.data, own_.Get("profile"), now);
        SaveOwn();
        SDL_strlcpy(update_edit_, settings_.update.c_str(), sizeof update_edit_);
        SDL_strlcpy(folder_edit_, settings_.game.c_str(), sizeof folder_edit_);
        SDL_strlcpy(log_edit_, settings_.log_dir.c_str(), sizeof log_edit_);
        update_choose_ = !settings_.update.empty();
        log_choose_ = !settings_.log_dir.empty();
        Check();
        card_ = GraphicsCard();
        addresses_ = LocalAddresses();
        const std::string page = Env("BB_LAUNCHER_PAGE"), tab = Env("BB_LAUNCHER_TAB");
        if (page == "trophies") ShowTrophies();
        else if (page == "saves") ShowSaves();
        if (!tab.empty()) tab_ = std::clamp(std::atoi(tab.c_str()), 0, kTabs - 1);
        else if (check_.state == FolderState::None) tab_ = 3;  // the first start: the game folder
        SDL_strlcpy(find_, Env("BB_LAUNCHER_FIND").c_str(), sizeof find_);
        only_ = Env("BB_LAUNCHER_CHANGED") == "1";
        // On until the player turns it off, as in the Windows launcher; the game's own default is off, so it is written.
        const std::string counter = PortValue(places_.data, "show_fps");
        show_fps_ = counter.empty() || counter == "1";
        if (counter.empty()) SetPortValue(places_.data, "show_fps", "1");
        // The in-game menu sets it by the percent: the nearest step is shown, and only a change here is written.
        const std::string box = PortValue(places_.data, "fps_box");
        if (!box.empty()) fps_box_ = std::clamp((std::atoi(box.c_str()) + 10) / 20, 0, Count(kFpsBoxNames) - 1);
        ListMonitors();
        if (Env("BB_LAUNCHER_SCREENSHOT").empty() && !settings_.update_never) update_.Start(places_);
    }
    ~Launcher() { DropPictures(); }
    Launcher(const Launcher&) = delete;
    Launcher& operator=(const Launcher&) = delete;

    bool Running() const { return run_.process != nullptr; }

    void Frame() {
        PollDialog();
        PollRun();
        update_.Poll();
        if (++frames_ % 120 == 1) { gamepads_ = ListGamepads(); ListMonitors(); }
        const bool typing = ImGui::GetIO().WantTextInput;
        if (!Running() && !renaming_ && ImGui::IsKeyPressed(ImGuiKey_GamepadStart, false)) Play();
        if (frames_ == 2 && Env("BB_LAUNCHER_PLAY") == "1") Play();
        // L2 / R2: the pages; L1 / R1: the Settings tabs.
        if (!typing && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL2, false)) Go(Page((int(page_) + kPages - 1) % kPages));
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadR2, false)) Go(Page((int(page_) + 1) % kPages));
            if (page_ == Page::Settings && ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false)) next_tab_ = NextTab(-1);
            if (page_ == Page::Settings && ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) next_tab_ = NextTab(1);
        }

        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const ImVec2 size = vp->WorkSize;
        s_ = std::max(0.25f, std::min(size.x / kDesignW, size.y / kDesignH));
        ImGuiStyle& st = ImGui::GetStyle();
        st.ScrollbarSize = S(10);
        st.ScrollbarRounding = S(5);
        st.FrameRounding = S(9);
        const bool settings = page_ == Page::Settings;  // Go changes page_ while the top is drawn
        const float top_h = std::round(S(kTopH + (settings ? kSubH : 0))), bar_h = std::round(S(kBarH));
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(size);
        const ImGuiWindowFlags still = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        ImGui::Begin("##launcher", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | still);

        CountChanged();
        Child("##top", vp->WorkPos, ImVec2(size.x, top_h), T().bg, still, [&] { TopBar(); if (settings) SubBar(); });
        Child(settings ? "##settings" : page_ == Page::Trophies ? "##trophies" : "##saves", ImVec2(vp->WorkPos.x, vp->WorkPos.y + top_h),
              ImVec2(size.x, size.y - bar_h - top_h), T().bg, 0, [&] {
            if (settings) SettingsPage();
            else if (page_ == Page::Trophies) TrophiesPage();
            else SavesPage();
        });
        Child("##bar", ImVec2(vp->WorkPos.x, vp->WorkPos.y + size.y - bar_h), ImVec2(size.x, bar_h), T().bg, still, [&] { PlayBar(); });
        ImGui::End();
        if (changed_) { changed_ = false; Save(); }
    }

    void Save() {
        settings_.To(ini_);
        if (!ini_.Save()) Report("Settings couldn't be saved to " + ini_.path + ": " + SDL_GetError(), Tone::Bad);
#ifndef _WIN32
        else if (settings_.shadnet_password[0]) chmod(ini_.path.c_str(), 0600);  // the password: this user only
#endif
        Profile& p = Active();
        p.values = Profiles::Pick(ini_);
        if (p.values.Get("online_mode").empty()) p.values.Set("online_mode", "offline");
        if (!profiles_.Write(p)) Report("The profile couldn't be saved to " + profiles_.Path(p.name) + ": " + SDL_GetError(), Tone::Bad);
    }

private:
    static constexpr int kTabs = 6;
    // The tabs shown, in order (their numbers are Tab()'s): a game without online play has no Online.
#if GAME_HAS_ONLINE
    static constexpr int kTabOrder[] = {0, 1, 2, 3, 4, 5};
#else
    static constexpr int kTabOrder[] = {0, 2, 3, 4, 5};
#endif
    static constexpr const char* kTabNames[kTabs] = {"Graphics", "Online", "Controls", "Game & Paths", "Appearance", "Advanced"};
#ifdef _WIN32
    static constexpr int kMoreItems = kOnline ? 4 : 3;
#else
    static constexpr int kMoreItems = kOnline ? 2 : 1;
#endif

    void Report(const std::string& text, Tone tone) { run_.status = text; run_.tone = tone; }
    float S(float v) const { return v * s_; }
    Profile& Active() { return profiles_.list[size_t(profiles_.active)]; }

    // ---- drawing, in the design's units from the current child's corner ----
    template <typename Body> void Child(const char* id, ImVec2 pos, ImVec2 size, unsigned colour, ImGuiWindowFlags flags, Body body) {
        ImGui::SetCursorScreenPos(pos);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, Hex(colour));
        ImGui::BeginChild(id, size, ImGuiChildFlags_NavFlattened, flags);
        o_ = ImGui::GetCursorScreenPos();
        w_ = size.x / s_;
        h_ = size.y / s_;
        d_ = ImGui::GetWindowDrawList();
        body();
        ImGui::EndChild();
        ImGui::PopStyleColor();
        d_ = ImGui::GetWindowDrawList();
    }
    ImVec2 At(float x, float y) const { return ImVec2(o_.x + S(x), o_.y + S(y)); }
    ImVec2 Px(float x, float y) const { const ImVec2 p = At(x, y); return ImVec2(std::round(p.x), std::round(p.y)); }
    void Fill(float x, float y, float w, float h, unsigned colour, float r = 0, float a = 1) {
        d_->AddRectFilled(Px(x, y), Px(x + w, y + h), Col(colour, a), S(r));
    }
    void Line(float x, float y, float w) {  // a 1 px rule
        const ImVec2 p = Px(x, y);
        d_->AddRectFilled(p, ImVec2(std::round(o_.x + S(x + w)), p.y + std::max(1.0f, std::round(s_))), Col(T().border));
    }
    void Outline(float x, float y, float w, float h, unsigned colour, float r, float thick = 1) {
        const float t = std::max(1.0f, std::round(S(thick)));
        const ImVec2 a = Px(x, y), b = Px(x + w, y + h);
        d_->AddRect(ImVec2(a.x + t * 0.5f, a.y + t * 0.5f), ImVec2(b.x - t * 0.5f, b.y - t * 0.5f), Col(colour), S(r), 0, t);
    }
    void Box(float x, float y, float w, float h, unsigned fill, unsigned line, float r) { Fill(x, y, w, h, fill, r); Outline(x, y, w, h, line, r); }
    void Dot(float x, float y, float d, unsigned colour) { d_->AddCircleFilled(At(x + d / 2, y + d / 2), S(d / 2), Col(colour), 24); }
    // A stroke with round ends, points in the design's units.
    void Stroke(std::initializer_list<ImVec2> points, float thick, unsigned colour, bool closed = false) {
        std::vector<ImVec2> p;
        for (const auto& q : points) p.push_back(At(q.x, q.y));
        d_->AddPolyline(p.data(), int(p.size()), Col(colour), closed ? ImDrawFlags_Closed : 0, S(thick));
        if (!closed) for (const auto& q : {p.front(), p.back()}) d_->AddCircleFilled(q, S(thick / 2), Col(colour), 12);
    }
    float FontPx(Face f, float size) const { return S(size) * kLine[f]; }
    float TextW(const std::string& text, Face f, float size, float spacing = 0) const {
        const float w = fonts_.face[f]->CalcTextSizeA(FontPx(f, size), FLT_MAX, 0.0f, text.c_str()).x / s_;
        return w + spacing * float(text.size());
    }
    // One line of text; y is the top of its line (size x kLine high). Longer than max_w: cut with "...".
    float Text(float x, float y, const std::string& text, unsigned colour, Face f, float size, float max_w = 0, float spacing = 0) {
        std::string shown = text;
        if (max_w > 0 && TextW(shown, f, size) > max_w) {
            while (!shown.empty() && TextW(shown + "\xE2\x80\xA6", f, size) > max_w) {
                do shown.pop_back(); while (!shown.empty() && (static_cast<unsigned char>(shown.back()) & 0xC0) == 0x80);
            }
            shown += "\xE2\x80\xA6";
        }
        const float px = FontPx(f, size);
        if (spacing == 0) {
            d_->AddText(fonts_.face[f], px, Px(x, y), Col(colour), shown.c_str());
            return TextW(shown, f, size);
        }
        float at = x;
        for (char ch : shown) {
            const std::string one(1, ch);
            const ImVec2 p = At(at, y);
            d_->AddText(fonts_.face[f], px, ImVec2(p.x, std::round(p.y)), Col(colour), one.c_str());
            at += TextW(one, f, size) + spacing;
        }
        return at - x;
    }
    void TextMid(float x, float cy, const std::string& text, unsigned colour, Face f, float size, float max_w = 0) {
        Text(x, cy - size * kLine[f] / 2, text, colour, f, size, max_w);
    }
    void TextCentre(float x, float y, float w, float h, const std::string& text, unsigned colour, Face f, float size, float spacing = 0) {
        const float tw = std::min(w, TextW(text, f, size, spacing) - spacing);
        Text(x + (w - tw) / 2, y + (h - size * kLine[f]) / 2, text, colour, f, size, spacing == 0 ? w : 0, spacing);
    }
    std::vector<std::string> Wrap(const std::string& text, Face f, float size, float w) const {
        std::vector<std::string> lines;
        std::string line, word;
        const auto flush = [&] {
            if (word.empty()) return;
            const std::string next = line.empty() ? word : line + " " + word;
            if (!line.empty() && TextW(next, f, size) > w) { lines.push_back(line); line = word; } else line = next;
            word.clear();
        };
        for (char ch : text) {
            if (ch == '\n') { flush(); lines.push_back(line); line.clear(); }
            else if (ch == ' ') flush();
            else word += ch;
        }
        flush();
        lines.push_back(line);
        return lines;
    }
    float Paragraph(float x, float y, const std::string& text, unsigned colour, Face f, float size, float w, float line) {
        const auto lines = Wrap(text, f, size, w);
        for (size_t i = 0; i < lines.size(); ++i) Text(x, y + float(i) * line + (line - size * kLine[f]) / 2, lines[i], colour, f, size, w);
        return float(lines.size()) * line;
    }
    // Something to press: mouse, Enter / Space, A. hot_ is set while it's under the mouse.
    bool Hit(const char* id, float x, float y, float w, float h, float ring_r = 9, bool enabled = true) {
        ImGui::SetCursorScreenPos(Px(x, y));
        ImGui::BeginDisabled(!enabled);
        const bool pressed = ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, S(w)), std::max(1.0f, S(h))));
        ImGui::EndDisabled();
        hot_ = enabled && ImGui::IsItemHovered();
        if (hot_) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (Focused(ImGui::GetItemID())) Outline(x - 4, y - 4, w + 8, h + 8, T().accent, ring_r + 4, 2);
        return pressed && enabled;
    }
    static bool Focused(ImGuiID id) { const ImGuiContext& g = *GImGui; return g.NavId == id && g.NavCursorVisible; }
    void Hover(float x, float y, float w, float h, float r) { if (hot_) Fill(x, y, w, h, settings_.dark ? 0xFFFFFF : 0x0E1A33, r, 0.08f); }
    bool Link(const char* id, float right, float cy, const std::string& text, unsigned colour, Face f, float size) {
        const float w = TextW(text, f, size), h = size * kLine[f];
        const bool pressed = Hit(id, right - w - 5, cy - h / 2 - 5, w + 10, h + 10, 4);
        TextMid(right - w, cy, text, colour, f, size);
        if (hot_) Fill(right - w, cy + h / 2 - 1, w, 1, colour);
        return pressed;
    }
    enum class Look { Accent, Dark, Lined };
    bool Button(const char* id, float x, float y, float w, float h, const std::string& text, Look look, float size = 13, float r = 9, bool enabled = true) {
        const bool pressed = Hit(id, x, y, w, h, r, enabled);
        if (look == Look::Accent) Fill(x, y, w, h, enabled ? T().accent : T().border, r);
        if (look == Look::Dark) Fill(x, y, w, h, T().button, r);
        if (look == Look::Lined) Box(x, y, w, h, T().panel, T().border, r);
        Hover(x, y, w, h, r);
        TextCentre(x, y, w, h, text, !enabled ? T().dim : look == Look::Accent ? T().on_accent : look == Look::Dark ? T().button_text : T().text, SemiBold, size);
        return pressed;
    }
    // What draw() adds, leaning like the wordmark, around the height cy.
    template <typename Draw> void Lean(float cy, Draw draw) {
        const int first = d_->VtxBuffer.Size;
        draw();
        const float mid = At(0, cy).y;
        for (int i = first; i < d_->VtxBuffer.Size; ++i) d_->VtxBuffer[i].pos.x += (mid - d_->VtxBuffer[i].pos.y) * kLean;
    }
    // A leaning button; its text (or what the caller draws on it) stands straight.
    bool LeanButton(const char* id, float x, float y, float w, float h, unsigned fill, float r = 9, bool enabled = true, float alpha = 1) {
        const bool pressed = Hit(id, x, y, w, h, r, enabled);
        Lean(y + h / 2, [&] { Fill(x, y, w, h, fill, r, alpha); Hover(x, y, w, h, r); });
        return pressed;
    }
    void ChevronDown(float cx, float cy, float box, unsigned colour, bool up = false) {
        const float u = box / 24 * (up ? -1.0f : 1.0f), k = box / 24;
        Stroke({ImVec2(cx - 6 * k, cy - 3 * u), ImVec2(cx, cy + 3 * u), ImVec2(cx + 6 * k, cy - 3 * u)}, 2.4f * k, colour);
    }
    void Chevron(float cx, float cy, bool left, float box, unsigned colour) {  // 6 x 12 of a 24 box
        const float u = box / 24, dx = left ? 3 * u : -3 * u;
        Stroke({ImVec2(cx + dx, cy - 6 * u), ImVec2(cx - dx, cy), ImVec2(cx + dx, cy + 6 * u)}, 2.4f * u, colour);
    }

    // The option slider: < value >, and with bars one per choice under it. A click on the left or right
    // half, Enter / A (the next one) and left / right while it is focused change it.
    bool Slider(const char* id, float x, float y, float w, float h, int* value, const char* const* names, int count, bool bars, float size) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImGuiID gid = window->GetID(id);
        const ImRect frame(Px(x, y), Px(x + w, y + h));
        ImGui::SetCursorScreenPos(frame.Min);
        ImGui::ItemSize(frame.GetSize());
        bool hovered = false, held = false, pressed = false;
        const ImGuiContext& g = *GImGui;
        int step = 0;
        if (ImGui::ItemAdd(frame, gid)) {
            pressed = ImGui::ButtonBehavior(frame, gid, &hovered, &held);
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        const bool left = ImGui::GetIO().MousePos.x < (frame.Min.x + frame.Max.x) * 0.5f;
        if (pressed) step = g.NavActivateId != gid && left ? -1 : 1;
        if (g.NavId == gid && g.NavWindow && g.NavWindow->RootWindow == window->RootWindow) {
            for (ImGuiKey key : {ImGuiKey_LeftArrow, ImGuiKey_RightArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight,
                                 ImGuiKey_GamepadLStickLeft, ImGuiKey_GamepadLStickRight}) {
                ImGui::SetKeyOwner(key, gid);
                if (ImGui::IsKeyPressed(key, ImGuiInputFlags_Repeat, gid))
                    step = key == ImGuiKey_LeftArrow || key == ImGuiKey_GamepadDpadLeft || key == ImGuiKey_GamepadLStickLeft ? -1 : 1;
            }
        }
        if (step && count > 1) *value = (*value + step + count) % count;
        else step = 0;
        Box(x, y, w, h, bars ? T().panel : T().input, T().border, 9);
        const float cy = y + h / 2, arrow = bars ? 18.0f : 16.0f;
        if (hovered) Fill(left ? x + 1 : x + w - h - 1, y + 1, h, h - 2, settings_.dark ? 0xFFFFFF : 0x0E1A33, 8, 0.06f);
        const float side = bars ? 45.0f : h, line = size * kLine[SemiBold];
        Chevron(x + side / 2, cy, true, arrow, T().arrow);
        Chevron(x + w - side / 2, cy, false, arrow, T().arrow);
        const std::string shown = count > 0 ? names[std::clamp(*value, 0, count - 1)] : "";
        if (bars && count > 1) {
            const float top = y + (h - line - 9) / 2, gap = 4, bw = std::min(16.0f, (w - 2 * side - gap * float(count - 1)) / float(count));
            TextCentre(x + side, top, w - 2 * side, line, shown, T().text, SemiBold, size);
            float at = x + (w - bw * float(count) - gap * float(count - 1)) / 2;
            for (int i = 0; i < count; ++i, at += bw + gap) Fill(at, top + line + 6, bw, 3, i == *value ? T().accent : T().border, 1.5f);
        } else TextCentre(x + side, y, w - 2 * side, h, shown, T().text, SemiBold, size);
        if (Focused(gid)) Outline(x - 4, y - 4, w + 8, h + 8, T().accent, 13, 2);
        return step != 0;
    }
    bool Input(const char* id, float x, float y, float w, float h, char* buffer, size_t size, const char* hint, ImGuiInputTextFlags flags = 0,
               ImGuiInputTextCallback filter = nullptr, bool framed = true, float text = 14) {
        const float px = FontPx(Medium, text);
        ImGui::PushFont(fonts_.face[Medium], px);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(framed ? S(14) : 0, (std::round(S(h)) - px) * 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));
        const bool active = ImGui::GetActiveID() == ImGui::GetID(id) || Focused(ImGui::GetID(id));
        if (framed) { Fill(x, y, w, h, T().input, 9); Outline(x, y, w, h, active ? T().accent : T().border, 9, active ? 2.0f : 1.0f); }
        ImGui::SetCursorScreenPos(Px(x, y));
        ImGui::SetNextItemWidth(S(w));
        const bool edited = ImGui::InputTextWithHint(id, hint, buffer, size, flags, filter);
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(2);
        ImGui::PopFont();
        return edited;
    }

    // ---- the settings rows: y_ runs down the page ----
    // The same rows make a tab, the search's results, the changed ones and their number (mode_).
    enum class Mode { Count, Tab, Find, Changed };
    float X() const { return kPadX; }
    float W() const { return w_ - 2 * kPadX; }
    float RowW() const { return W() - kAsideW - kAsideGap; }
    bool Gate(const std::string& title, const std::string& hint, bool changed) {
        if (changed && mode_ == Mode::Count) ++changed_count_;
        const bool show = mode_ == Mode::Tab || (mode_ == Mode::Changed && changed) ||
                          (mode_ == Mode::Find && Lower(title + " " + hint).find(Lower(Trim(find_))) != std::string::npos);
        rows_ += show ? 1 : 0;
        return show;
    }
    // The title and its hint on the left, the control (w x h at x, y) on the right.
    template <typename Control> void Row(const char* title, const std::string& hint, bool changed, float w, float h, Control control) {
        if (!Gate(title, hint, changed)) return;
        const float text_w = RowW() - w - 24, line = 17.5f, name_h = 15 * kLine[SemiBold];
        const auto lines = Wrap(hint, Regular, 13, text_w);
        const float text_h = name_h + 3 + line * float(lines.size()), row = std::max(58.0f, text_h + 8);
        float ty = y_ + (row - text_h) / 2;
        Text(X(), ty, title, T().text, SemiBold, 15, text_w);
        if (changed) {
            const float mx = X() + TextW(title, SemiBold, 15) + 9, my = ty + name_h / 2;
            Lean(my, [&] { Fill(mx, my - 4, 8, 8, T().accent, 2); });
        }
        ty += name_h + 3;
        for (const auto& l : lines) { Text(X(), ty + 1, l, T().soft, Regular, 13); ty += line; }
        ImGui::PushID(title);
        control(X() + RowW() - w, y_ + (row - h) / 2);
        const bool focused = ImGui::IsItemFocused() && GImGui->NavCursorVisible;
        ImGui::PopID();
        // The setting under the mouse, else the focused one, is explained in the side panel.
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
            ImGui::IsMouseHoveringRect(Px(X() - 12, y_), Px(X() + RowW() + 12, y_ + row))) explain_ = title;
        else if (focused && explain_.empty()) explain_ = title;
        y_ += row;
    }
    void Head(const char* text) {
        if (mode_ != Mode::Tab) return;
        y_ += 12;
        Text(X(), y_, text, T().title, Face::Title, 21);
        y_ += 27;
    }
    bool SliderRow(const char* title, const std::string& hint, int* value, const char* const* names, int count, int normal) {
        bool c = false;
        Row(title, hint, *value != normal, kControlW, kControlH, [&](float x, float y) { c = Slider("##slider", x, y, kControlW, kControlH, value, names, count, true, 14); });
        changed_ |= c;
        return c;
    }
    bool SwitchRow(const char* title, const std::string& hint, bool* value, bool normal = false) {
        int v = *value ? 1 : 0;
        const bool c = SliderRow(title, hint, &v, kOffOn, 2, normal ? 1 : 0);
        *value = v == 1;
        return c;
    }
    void FieldRow(const char* title, const std::string& hint, char* buffer, size_t size, const char* placeholder, ImGuiInputTextFlags flags = 0,
                  ImGuiInputTextCallback filter = nullptr) {
        Row(title, hint, false, kControlW, kControlH, [&](float x, float y) {
            changed_ |= Input("##field", x, y, kControlW, kControlH, buffer, size, placeholder, flags, filter);
        });
    }
    // A folder: its path (it can be typed) and Browse.
    bool PathRow(const char* title, const std::string& hint, char* buffer, size_t size, bool* browse) {
        bool edited = false;
        *browse = false;
        Row(title, hint, false, 360, kControlH, [&](float x, float y) {
            Box(x, y, 360, kControlH, T().input, T().border, 9);
            const float bw = TextW("Browse\xE2\x80\xA6", SemiBold, 13) + 26;
            edited = Input("##path", x + 14, y, 360 - 14 - bw - 6 - 9, kControlH, buffer, size, "No folder chosen", 0, nullptr, false, 13.5f);
            *browse = Button("##browse", x + 360 - bw - 6, y + (kControlH - 36) / 2, bw, 36, "Browse\xE2\x80\xA6", Look::Dark, 13, 7);
        });
        return edited;
    }
    void Note(const std::string& text, Tone tone = Tone::Plain, float width = 0) {
        y_ += 18;
        const float all = width > 0 ? width : W(), line = 13 * 1.5f, w = all - 36 - 30;
        const auto lines = Wrap(text, Regular, 13, w);
        const float h = 28 + line * float(lines.size());
        Fill(X(), y_, all, h, T().panel, 11);
        const float cx = X() + 27, cy = y_ + 14 + 10;
        const unsigned ink = tone == Tone::Plain ? T().accent : ToneColour(tone);
        d_->AddCircle(At(cx, cy), S(6.75f), Col(ink), 32, S(1.5f));
        Stroke({ImVec2(cx, cy - 0.7f), ImVec2(cx, cy + 3)}, 1.5f, ink);
        d_->AddCircleFilled(At(cx, cy - 3.2f), S(0.9f), Col(ink), 12);
        Paragraph(X() + 48, y_ + 14, text, tone == Tone::Plain ? T().soft : ToneColour(tone), Regular, 13, w, line);
        y_ += h;
    }
    // The page's title and note (Trophies, Saves); y_ is left under them.
    void Heading(const std::string& title, const std::string& note) {
        Text(X(), 22 - 4, title, T().title, Face::Title, 40);
        Text(X(), 22 + 40 + 7, note, T().soft, Regular, 15, W());
        y_ = 22 + 40 + 7 + 18;
    }
    void EndPage() {  // how far the page scrolls
        ImGui::SetCursorScreenPos(At(0, y_ + 18));
        ImGui::Dummy(ImVec2(1, 0));
    }

    // ---- the top: the wordmark, the pages, the mode and the links ----
    void TopBar() {
        // GAME_NAME as a wordmark: the name in the title colour, its number in the accent, leaning a
        // little further than the italic.
        const std::string name = GAME_NAME;
        const size_t space = name.find_last_of(' ');
        const std::string word = space == std::string::npos ? name : name.substr(0, space), number = space == std::string::npos ? "" : name.substr(space + 1);
        const float size = 46, line = size * 0.82f, top = (kTopH - line) / 2, ty = top - (size * kLine[HeavyItalic] - line) / 2;
        const int first = d_->VtxBuffer.Size;
        float at = kPadX + Text(kPadX, ty, word, T().title, HeavyItalic, size) + 2;
        at += Text(at, ty, number, T().accent, HeavyItalic, size) + 4;
        const float base = At(0, top + line).y;
        for (int i = first; i < d_->VtxBuffer.Size; ++i) d_->VtxBuffer[i].pos.x += (base - d_->VtxBuffer[i].pos.y) * 0.105f;  // skewX(-6deg)
        at += 16;
        Text(at, 11, "PC port", T().title, Face::Title, 17);
        Text(at, 31.5f, "Sacredfire", T().soft, Regular, 13);
        at += TextW("Sacredfire", Regular, 13) + 36;
        static const char* const labels[kPages] = {"Settings", "Trophies", "Saves"};
        const int current = int(page_);
        for (int i = 0; i < kPages; ++i) {
            const bool on = i == current;
            const float w = TextW(labels[i], HeavyItalic, 26) + 40;
            if (LeanButton(labels[i], at, 6, w, 46, T().accent, 9, true, on ? 1.0f : 0.0f)) Go(Page(i));
            TextCentre(at, 5, w, 46, labels[i], on ? T().on_accent : hot_ ? T().text : T().soft, HeavyItalic, 26);
            at += w + 6;
        }
        float x = w_ - kPadX;
        const float gw = TextW("GitHub", SemiBold, 14) + 40;
#ifdef GAME_DISCORD_URL
        const float dw = TextW(GAME_DISCORD_TEXT, SemiBold, 14) + 40;
        x -= dw;
        if (LeanButton("##discord", x, 7, dw, 44, T().strip)) OpenUrl(GAME_DISCORD_URL);
        TextCentre(x, 7, dw, 44, GAME_DISCORD_TEXT, T().strip_text, SemiBold, 14);
        x -= 8;
#endif
        x -= gw;
        if (LeanButton("##github", x, 7, gw, 44, T().panel)) OpenUrl(GAME_REPO_URL);
        TextCentre(x, 7, gw, 44, "GitHub", T().text, SemiBold, 14);
        x -= 8 + 46;
        if (LeanButton("##mode", x, 7, 46, 44, T().panel)) SetDark(!settings_.dark);
        if (hot_) Tip(settings_.dark ? "Switch to light mode" : "Switch to dark mode");
        if (settings_.dark) Sun(x + 23, 29, 20, T().text); else Moon(x + 23, 29, 20, T().text, T().panel);
    }
    void Tip(const char* text) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(8)));
        ImGui::PushFont(fonts_.face[Regular], FontPx(Regular, 13));
        ImGui::SetTooltip("%s", text);
        ImGui::PopFont();
        ImGui::PopStyleVar();
    }
    void Sun(float x, float y, float box, unsigned colour) {
        const float u = box / 24;
        d_->AddCircle(At(x, y), S(4 * u), Col(colour), 24, S(2 * u));
        for (int i = 0; i < 8; ++i) {
            const float a = float(i) * IM_PI / 4, c = std::cos(a), n = std::sin(a);
            Stroke({ImVec2(x + c * 7.2f * u, y + n * 7.2f * u), ImVec2(x + c * 9.4f * u, y + n * 9.4f * u)}, 2 * u, colour);
        }
    }
    void Moon(float x, float y, float box, unsigned colour, unsigned behind) {  // a disc, and one of the background on it
        const float r = box / 24 * 8.5f;
        d_->AddCircleFilled(At(x, y), S(r), Col(colour), 32);
        d_->AddCircleFilled(At(x + r * 0.5f, y - r * 0.45f), S(r * 0.88f), Col(behind), 32);
    }

    // ---- Settings' own row: its tabs, the search and the profile ----
    void SubBar() {
        Line(0, kTopH + kSubH - 1, w_);
        const bool plain = !Finding() && !only_;
        float x = X();
        for (const int i : kTabOrder) {
            const float w = TextW(kTabNames[i], SemiBold, 15);
            const bool on = plain && i == tab_;
            if (Hit(kTabNames[i], x - 4, kTopH + 6, w + 8, kSubH - 12, 4)) { next_tab_ = i; find_[0] = 0; only_ = false; }
            TextMid(x, kTopH + kSubH / 2 - 1, kTabNames[i], on ? T().title : hot_ ? T().text : T().soft, SemiBold, 15);
            if (on) Fill(x, kTopH + kSubH - 3, w, 3, T().tab_on);
            x += w + 28;
        }
        const float y = kTopH + 6, w = 196, sx = w_ - kPadX - 2 * w - 10;
        Fill(sx, y, w, 44, T().panel, 9);
        const float u = 17.0f / 24, ix = sx + 13, iy = y + 22 - 8.5f;
        d_->AddCircle(At(ix + 10.5f * u, iy + 10.5f * u), S(6.5f * u), Col(T().soft), 24, S(2.2f * u));
        Stroke({ImVec2(ix + 15.5f * u, iy + 15.5f * u), ImVec2(ix + 20 * u, iy + 20 * u)}, 2.2f * u, T().soft);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, Hex(T().soft));
        if (Input("##find", sx + 39, y, w - 39 - 8, 44, find_, sizeof find_, "Find a setting", ImGuiInputTextFlags_EscapeClearsAll, nullptr, false)) only_ = false;
        ImGui::PopStyleColor();
        const bool active = ImGui::IsItemActive() || Focused(ImGui::GetItemID());
        Outline(sx, y, w, 44, active ? T().accent : T().border, 9, active ? 2.0f : 1.0f);
        ProfilePicker(w_ - kPadX - w, y, w);
    }
    int NextTab(int step) const {
        const int count = int(std::size(kTabOrder));
        for (int i = 0; i < count; ++i) if (kTabOrder[i] == tab_) return kTabOrder[(i + step + count) % count];
        return kTabOrder[0];
    }
    bool Finding() const { return find_[0] && !Trim(find_).empty(); }

    bool Good() const { return check_.state == FolderState::Ready || check_.state == FolderState::MergeOnPlay; }
    bool CanPlay() const { return !Running() && Good(); }
    std::string State() const {
        return Running() ? "Playing" : Good() ? "Ready to play" : check_.state == FolderState::None ? "Choose your game folder" : "Check your game folder";
    }

    // ---- the settings profile: the picker, its menu, naming ----
    void ProfilePicker(float x, float y, float w) {
        if (renaming_) {
            const float bw = TextW("Save", SemiBold, 14) + 26;
            if (focus_name_) { ImGui::SetKeyboardFocusHere(); }
            const std::string error = NameError();
            bool save = false;
            Input("##name", x, y, w - bw - 6, 44, name_edit_, sizeof name_edit_, "Profile name", ImGuiInputTextFlags_AutoSelectAll);
            if (ImGui::IsItemActive()) focus_name_ = false;
            if (ImGui::IsItemDeactivated()) {
                if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) save = true;
                else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) renaming_ = false;
            }
            save |= Button("##save", x + w - bw, y, bw, 44, "Save", Look::Accent, 14, 9, error.empty());
            if (save && error.empty()) Rename(Trim(name_edit_));
            else if (save) focus_name_ = true;
            return;
        }
        const bool open = ImGui::IsPopupOpen("##profiles");
        const bool pressed = Hit("##profile", x, y, w, 44);
        if (hot_ && !open) Tip("Settings profile");
        Box(x, y, w, 44, T().panel, open || hot_ ? T().accent : T().border, 9);
        TextMid(x + 13, y + 22, Active().name, T().text, SemiBold, 14, w - 26 - 28);
        ChevronDown(x + w - 22, y + 22, 18, T().text);
        if (pressed) { ImGui::OpenPopup("##profiles"); delete_sure_ = false; }
        ProfileMenu(x + w - 280, y + 52);
    }
    // A menu (a popup) at x, y of the current child: body() draws in its own units from its corner.
    template <typename Body> void Menu(const char* id, float x, float y, float w, float h, Body body) {
        const ImVec2 pos = Px(x, y), size(std::round(S(w)), std::round(S(h)));
        ImGui::SetNextWindowPos(pos);
        ImGui::SetNextWindowSize(size);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
        if (ImGui::BeginPopup(id, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            const ImVec2 o = o_;
            ImDrawList* d = d_;
            o_ = pos;
            d_ = ImGui::GetWindowDrawList();
            d_->PushClipRectFullScreen();  // the shadow falls outside the menu
            for (int i = 12; i > 0; --i) {
                const float g = float(i) * 1.8f;
                Fill(-g, 10 - g, w + 2 * g, h + 2 * g, 0x08112A, 10 + g, 0.011f);
            }
            d_->PopClipRect();
            Box(0, 0, w, h, T().panel, T().border, 10);
            if (body()) ImGui::CloseCurrentPopup();
            o_ = o;
            d_ = d;
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }
    bool MenuItem(const char* id, float* y, float w, float h, float pad, const std::string& text, unsigned colour, bool enabled = true) {
        const bool pressed = Hit(id, 1, *y, w - 2, h, -4, enabled);
        Hover(1, *y, w - 2, h, 0);
        TextMid(pad, *y + h / 2, text, enabled ? colour : T().dim, Medium, 14, w - 2 * pad);
        *y += h;
        return pressed;
    }
    void ProfileMenu(float x, float y) {
        const int count = int(profiles_.list.size()), shown = std::min(count, 7);
        const bool many = count > 1;
        const float w = 280, item = 51, act = 36, list_h = item * float(shown), h = 6 + list_h + 13 + act * (many ? 4 : 3) + 6;
        Menu("##profiles", x, y, w, h, [&] {
            int pick = -1;
            // More than seven: the list scrolls.
            const ImVec2 menu = o_;
            ImGui::SetCursorScreenPos(Px(1, 6));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
            ImGui::BeginChild("##list", ImVec2(std::round(S(w)) - S(2), std::round(S(list_h))), ImGuiChildFlags_NavFlattened);
            o_ = ImGui::GetCursorScreenPos();
            ImDrawList* menu_list = d_;
            d_ = ImGui::GetWindowDrawList();
            for (int i = 0; i < count; ++i) {
                const Profile& p = profiles_.list[size_t(i)];
                const float iy = item * float(i);
                ImGui::PushID(i);
                if (Hit("##pick", 0, iy, w - 2, item, -4)) pick = i;
                ImGui::PopID();
                Hover(0, iy, w - 2, item, 0);
                if (i == profiles_.active) Fill(13, iy + item / 2 - 4, 8, 8, T().accent, 2);
                Text(31, iy + 8, p.name, T().text, SemiBold, 15, w - 47);
                Text(31, iy + 27, Profiles::Summary(p.values), T().soft, Regular, 13, w - 47);
            }
            ImGui::SetCursorScreenPos(At(0, item * float(count)));
            ImGui::Dummy(ImVec2(0, 0));
            ImGui::EndChild();
            ImGui::PopStyleColor();
            o_ = menu;
            d_ = menu_list;
            float ay = 6 + list_h + 6;
            Fill(1, ay, w - 2, 1, T().border);
            ay += 7;
            const std::string name = Active().name;
            bool close = false;
            if (pick >= 0) { if (pick != profiles_.active) UseProfile(pick); close = true; }
            if (MenuItem("##new", &ay, w, act, 14, "New profile", T().text)) { AddProfile(profiles_.Free("New profile"), Profiles::Defaults()); close = true; }
            if (MenuItem("##copy", &ay, w, act, 14, "Duplicate " + name, T().text)) { AddProfile(profiles_.Free(Cut(name, 17) + " copy"), Active().values); close = true; }
            if (MenuItem("##rename", &ay, w, act, 14, "Rename " + name, T().text)) { StartRename(); close = true; }
            if (many && MenuItem("##delete", &ay, w, act, 14, delete_sure_ ? "Click again to delete " + name : "Delete " + name, delete_sure_ ? T().bad : T().text)) {
                if (delete_sure_) { DeleteProfile(); close = true; } else delete_sure_ = true;
            }
            return close;
        });
    }
    static std::string Cut(std::string s, size_t bytes) {
        while (s.size() > bytes) do s.pop_back(); while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80);
        return Trim(s);
    }
    std::string NameError() const {
        const std::string name = Trim(name_edit_);
        if (name.empty()) return "Enter a profile name.";
        if (ProfileStem(name) != name) return "A name can't have < > : \" / \\ | ? * in it.";
        const int same = profiles_.Find(name);
        return same >= 0 && same != profiles_.active ? "That profile name is already used." : "";
    }
    void StartRename() { SDL_strlcpy(name_edit_, Active().name.c_str(), sizeof name_edit_); renaming_ = focus_name_ = true; }
    void UseProfile(int index) {
        profiles_.active = index;
        for (const auto& [key, value] : Profiles::Pick(Active().values).items) ini_.Set(key, value);
        const Settings before = settings_;
        settings_.From(ini_);
        // What this window may hold unsaved (BB_GAME_DIR's folder) isn't a profile's.
        settings_.game = before.game;
        settings_.update = before.update;
        settings_.dark = before.dark;
        SaveOwn();
        changed_ = true;
    }
    void AddProfile(const std::string& name, const Ini& values) {
        profiles_.list.push_back({name, values});
        if (!profiles_.Write(profiles_.list.back())) {
            Report("The profile couldn't be made in " + profiles_.folder + ": " + SDL_GetError(), Tone::Bad);
            profiles_.list.pop_back();
            return;
        }
        profiles_.Sort();
        UseProfile(profiles_.Find(name));
        StartRename();
    }
    void Rename(const std::string& name) {
        renaming_ = false;
        const std::string old = Active().name;
        if (name == old) return;
        // The new file first, then the old one goes; a change of capitals only is a rename of the file.
        Profile next = Active();
        next.name = name;
        const bool same_file = Lower(name) == Lower(old);
        const bool ok = same_file ? SDL_RenamePath(profiles_.Path(old).c_str(), profiles_.Path(name).c_str()) : profiles_.Write(next);
        if (!ok) { Report("The profile couldn't be renamed: " + std::string(SDL_GetError()), Tone::Bad); return; }
        if (!same_file) SDL_RemovePath(profiles_.Path(old).c_str());
        Active() = next;
        profiles_.Sort();
        profiles_.active = profiles_.Find(name);
        SaveOwn();
    }
    void DeleteProfile() {
        if (profiles_.list.size() < 2) return;
        if (!SDL_RemovePath(profiles_.Path(Active().name).c_str())) {
            Report("The profile couldn't be deleted: " + std::string(SDL_GetError()), Tone::Bad);
            return;
        }
        profiles_.list.erase(profiles_.list.begin() + profiles_.active);
        UseProfile(0);
    }
    void SaveOwn() {
        own_.Set("theme", kThemes[theme_].id);
        own_.Set("profile", Active().name);
        if (!own_.Save()) Report("The launcher's choices couldn't be saved to " + own_.path + ": " + SDL_GetError(), Tone::Bad);
    }

    // ---- online: the mode, and the fields it needs ----
    void PlayerRow() {
        FieldRow("Player name", kOnline ? "Shown to the other player. No accents." : "Shown in the game. No accents.", settings_.player, sizeof settings_.player, "Your name",
                 ImGuiInputTextFlags_CallbackCharFilter, PlayerNameFilter);
    }
    void OnlineRows() {
#ifdef _WIN32
        const bool kept_lan = false;
#else
        const bool kept_lan = settings_.online_mode == "join" || settings_.online_mode == "host";
#endif
        int mode = IndexOf(kOnlineIds, Count(kOnlineIds), settings_.online_mode, 0);
        const std::string& m = settings_.online_mode;
        const std::string hint = kept_lan ? "Join / Host server was set on Windows; pick a mode here to change it."
                                 : m == "overtime" ? (settings_.shadnet_id[0] ? "Signs in as " + std::string(settings_.shadnet_id) + " on ShadNet." : "Enter your ShadNet ID and password below.")
                                 : m == "host" ? (settings_.host_address[0] ? "You host: your friend joins " + std::string(settings_.host_address) + "." : "Pick the address your friend connects to.")
                                 : m == "join" ? (settings_.join_address[0] ? "Joining your friend at " + std::string(settings_.join_address) + "." : "Enter your friend's address below.")
                                               : "Online Versus is off.";
        if (SliderRow("Online play", hint, &mode, kOnlineNames, Count(kOnlineNames), 0)) settings_.online_mode = kOnlineIds[mode];
        if (kept_lan) return;
        const bool on = m == "overtime" || m == "host" || m == "join";
        if (on)
            PlayerRow();
        if (m == "overtime") {
            FieldRow("ShadNet ID", "The account you use in shadPS4.", settings_.shadnet_id, sizeof settings_.shadnet_id, "ShadNet ID", ImGuiInputTextFlags_CharsNoBlank);
#ifdef _WIN32
            const char* const kept = "Kept encrypted on this PC, never in a profile.";
#else
            const char* const kept = "Kept on this PC for your user only, never in a profile.";
#endif
            FieldRow("ShadNet password", kept, settings_.shadnet_password, sizeof settings_.shadnet_password, "Password", ImGuiInputTextFlags_Password);
        } else if (m == "host") {
            HostRows();
            FieldRow("Welcome message", "Both players see it when they sign in.", settings_.welcome_text, sizeof settings_.welcome_text,
                     "The standard text");
            FieldRow("Welcome tip", "The blue box beside Accept.", settings_.welcome_box, sizeof settings_.welcome_box, "The standard text");
        } else if (m == "join") {
            FieldRow("Host's address", "Shown in your friend's launcher.", settings_.join_address, sizeof settings_.join_address,
                     "e.g. 192.168.1.20", ImGuiInputTextFlags_CharsNoBlank);
        }
    }
    void HostRows() {
        // This PC's addresses, the saved one first when it isn't one of them now.
        std::vector<std::string> labels, ips;
        bool found = false;
        for (const auto& a : addresses_) {
            ips.push_back(a.ip);
            labels.push_back(a.ip + " \xC2\xB7 " + a.label);
            found |= a.ip == settings_.host_address;
        }
        if (settings_.host_address[0] && !found) {
            ips.insert(ips.begin(), settings_.host_address);
            labels.insert(labels.begin(), std::string(settings_.host_address) + " \xC2\xB7 not now");
        }
        if (ips.empty()) {
            Row("Your address", "No network address was found: connect to your network or VPN.", false, kControlW, kControlH, [&](float x, float y) {
                if (Button("##again", x, y, kControlW, kControlH, "Look again", Look::Lined, 14)) addresses_ = LocalAddresses();
            });
            return;
        }
        std::vector<const char*> names;
        for (const auto& l : labels) names.push_back(l.c_str());
        int at = 0;
        for (size_t i = 0; i < ips.size(); ++i) if (ips[i] == settings_.host_address) at = int(i);
        if (SliderRow("Your address", "Tailscale works outside your home network.", &at, names.data(), int(names.size()), at) ||
            !settings_.host_address[0]) {
            SDL_strlcpy(settings_.host_address, ips[size_t(at)].c_str(), sizeof settings_.host_address);
            changed_ = true;
        }
        Row("Give your friend", "They enter it under Join server.", false, kControlW, kControlH, [&](float x, float y) {
            Box(x, y, kControlW, kControlH, T().panel, T().border, 9);
            const bool copied = copied_ == settings_.host_address;
            const float bw = TextW(copied ? "Copied" : "Copy", SemiBold, 13) + 24;
            TextMid(x + 14, y + kControlH / 2, settings_.host_address, T().text, SemiBold, 14, kControlW - bw - 30);
            if (Button("##copy", x + kControlW - bw - 6, y + (kControlH - 36) / 2, bw, 36, copied ? "Copied" : "Copy", Look::Dark, 13, 7) &&
                SDL_SetClipboardText(settings_.host_address))
                copied_ = settings_.host_address;
        });
    }

    // ---- Settings ----
    void Tab(int tab) {
        const Settings normal;
        if (tab == 0) {
            Head("Picture");
            SliderRow("Game resolution", "How large the game draws the rink and players.", &settings_.render, kRenderNames, kRenders, normal.render);
            SliderRow("Display size", "The window or screen the picture is scaled to.", &settings_.display, kDisplayNames, Count(kDisplayNames), normal.display);
            SliderRow("Upscaling", "How the picture is scaled to the display size.", &settings_.upscaler, kUpscalerNames, Count(kUpscalerNames), normal.upscaler);
            SliderRow("Sharpening", "Crisper edges after upscaling.", &settings_.sharpness, kSharpnessNames, Count(kSharpnessNames), normal.sharpness);
            Head("Window and frame rate");
            MonitorRow(normal);
            SwitchRow("Fullscreen", "Off: a window of the display size.", &settings_.fullscreen);
            SliderRow("FPS limit", "Above 60 is untested in matches.", &settings_.fps, kFpsNames, Count(kFpsNames), normal.fps);
            SliderRow("Present mode", "VSync never tears; Immediate has the least delay.", &settings_.present, kPresentNames, Count(kPresentNames), normal.present);
        } else if (tab == 1) {
            OnlineRows();
        } else if (tab == 2) {
            if (!kOnline) PlayerRow();
            ControllerRow();
            SliderRow("Game language", "The game's text and commentary.", &settings_.language, kLanguageNames, Count(kLanguageNames), normal.language);
        } else if (tab == 3) {
            PathsTab();
        } else if (tab == 4) {
            if (mode_ == Mode::Tab) { ThemeGrid(); return; }
            const char* names[kThemeCount];
            for (int i = 0; i < kThemeCount; ++i) names[i] = kThemes[i].name;
            if (SliderRow("Theme", kThemes[theme_].note, &theme_, names, kThemeCount, 0)) { ApplyTheme(); SaveOwn(); }
        } else {
            if (SwitchRow("FPS counter", "Shows the frame rate while you play.", &show_fps_, true)) SetPortValue(places_.data, "show_fps", show_fps_ ? "1" : "0");
            if (show_fps_ && SliderRow("FPS box opacity", "How solid the box behind the FPS counter is.", &fps_box_, kFpsBoxNames, Count(kFpsBoxNames), kFpsBoxNormal))
                SetPortValue(places_.data, "fps_box", std::to_string(fps_box_ * 20));
            static const char* const checks[] = {"At start", "Never"};
            int check = settings_.update_never ? 1 : 0;
            if (SliderRow("Check for updates", "Looks for a newer version on GitHub.", &check, checks, 2, 0)) settings_.update_never = check == 1;
            SwitchRow("Frame statistics", "Frame timing in the log, for reports about stutter.", &settings_.frame_stats);
            SwitchRow("Clear the shader cache", "At every start, until it's off again. For a broken picture after an update.", &settings_.clear_cache);
            SwitchRow("Vulkan validation", "For bug reports only. Slow.", &settings_.validation);
            SwitchRow("Menu trace", "For bug reports about the in-game menu.", &settings_.menu_trace);
            Row("Data folder", "Settings, profiles, saves and the shader cache.", false, kControlW, kControlH, [&](float x, float y) {
                if (Button("##data", x, y, kControlW, kControlH, "Open data folder", Look::Lined, 14)) OpenFolder(places_.data);
            });
        }
    }
    void MonitorRow(const Settings& normal) {
        if (monitors_.empty()) return;
        std::vector<std::string> labels = {"Primary: " + monitors_[size_t(primary_)]};
        for (size_t i = 0; i < monitors_.size(); ++i) labels.push_back(std::to_string(i + 1) + ": " + monitors_[i]);
        int at = MonitorIndex();
        if (settings_.monitor && !at) { labels.push_back("Not connected now"); at = int(labels.size()) - 1; }
        std::vector<const char*> names;
        for (const auto& l : labels) names.push_back(l.c_str());
        if (!SliderRow("Monitor", "The screen the game opens on.", &at, names.data(), int(names.size()), normal.monitor)) return;
        const bool one = at > 0 && at <= int(monitors_.size());
        settings_.monitor = one ? at : 0;
        settings_.monitor_name = one ? monitors_[size_t(at) - 1] : "";
    }
    // The saved monitor's number now: by its name when the order has changed, 0 when it isn't there.
    int MonitorIndex() const {
        const int n = settings_.monitor, count = int(monitors_.size());
        if (n <= 0) return 0;
        if (settings_.monitor_name.empty()) return n <= count ? n : 0;
        if (n <= count && monitors_[size_t(n) - 1] == settings_.monitor_name) return n;  // two of the same model
        for (int i = 0; i < count; ++i) if (monitors_[size_t(i)] == settings_.monitor_name) return i + 1;
        return 0;
    }
    void ListMonitors() {  // in SDL's order, as the game counts them (gpu/shim/window.cpp)
        int count = 0;
        SDL_DisplayID* ids = SDL_GetDisplays(&count);
        monitors_.clear();
        primary_ = 0;
        for (int i = 0; ids && i < count; ++i) {
            const char* name = SDL_GetDisplayName(ids[i]);
            monitors_.push_back(name && *name ? name : "Monitor");
            if (ids[i] == SDL_GetPrimaryDisplay()) primary_ = i;
        }
        SDL_free(ids);
    }
    void CountChanged() {
        mode_ = Mode::Count;
        changed_count_ = 0;
        for (const int i : kTabOrder) Tab(i);
        mode_ = Mode::Tab;
    }
    // A tab's choices back to the defaults; names, addresses, the account and the game folder stay.
    void Reset(int tab) {
        const Settings normal;
        if (tab == 0) {
            settings_.render = normal.render; settings_.display = normal.display; settings_.upscaler = normal.upscaler; settings_.sharpness = normal.sharpness;
            settings_.fullscreen = normal.fullscreen; settings_.monitor = 0; settings_.monitor_name.clear(); settings_.fps = normal.fps; settings_.present = normal.present;
        } else if (tab == 1) {
            settings_.online_mode = "offline";
        } else if (tab == 2) {
            settings_.gamepad.clear(); settings_.language = normal.language;
        } else if (tab == 3) {
            if (update_choose_) SetUpdate("");
            update_choose_ = log_choose_ = false;
            settings_.log_dir.clear(); log_edit_[0] = 0;
        } else if (tab == 4) {
            theme_ = 0; ApplyTheme(); SaveOwn();
        } else {
            settings_.frame_stats = settings_.clear_cache = settings_.validation = settings_.menu_trace = settings_.update_never = false;
            show_fps_ = true;
            SetPortValue(places_.data, "show_fps", "1");
            fps_box_ = kFpsBoxNormal;
            SetPortValue(places_.data, "fps_box", std::to_string(fps_box_ * 20));
        }
        changed_ = true;
    }
    void SettingsPage() {
        if (next_tab_ >= 0) { tab_ = next_tab_; next_tab_ = -1; reset_sure_ = false; ImGui::SetScrollY(0); }
        const bool finding = Finding(), plain = !finding && !only_;
        const std::string game = kRenderNames[settings_.render], screen = settings_.Shown();
        const std::string title = finding ? "Settings matching \xE2\x80\x9C" + Trim(find_) + "\xE2\x80\x9D" : only_ ? "Changed settings" : tab_ != 0 ? kTabNames[tab_]
                                  : game == screen ? game + " picture, shown at full size" : game + " picture, scaled to " + screen;
        const std::string error = renaming_ ? NameError() : "";
        const std::string note = !error.empty() ? error : !plain ? "" : tab_ > 2 ? "Shared by all profiles. Saves as you change it." : "Saves to " + Active().name + " as you change it.";
        const float nw = std::min(TextW(note, Regular, 13), 420.0f);
        Text(X(), 22 - 2.5f, title, T().title, Face::Title, 36, W() - nw - 24);
        TextMid(X() + W() - nw, 22 + 25, note, error.empty() ? T().soft : T().bad, Regular, 13, 420);
        const float top = 22 + 38 + 14;
        y_ = top;
        rows_ = 0;
        explain_.clear();
        if (plain) Tab(tab_);
        else {
            mode_ = finding ? Mode::Find : Mode::Changed;
            for (const int i : kTabOrder) Tab(i);
            mode_ = Mode::Tab;
            if (!rows_) { Text(X(), y_ + 12, finding ? "No setting matches. Try \xE2\x80\x9Cscreen\xE2\x80\x9D or \xE2\x80\x9Conline\xE2\x80\x9D." : "Everything is at its default.", T().soft, Regular, 15); y_ += 44; }
        }
        const float left = y_;
        y_ = top + 6;
        Cards();
        const std::string changed = only_ ? "Show all" : "Show changed (" + std::to_string(changed_count_) + ")";
        const float ax = X() + W() - kAsideW, cw = TextW(changed, SemiBold, 14) + 34;
        if (Hit("##changed", ax, y_, cw, 44)) { only_ = !only_; find_[0] = 0; ImGui::SetScrollY(0); }
        Box(ax, y_, cw, 44, T().panel, only_ ? T().accent : T().border, 9);
        Hover(ax, y_, cw, 44, 9);
        TextCentre(ax, y_, cw, 44, changed, T().text, SemiBold, 14);
        // One tab at once; everything asks for a second click.
        const std::string reset = plain ? std::string("Reset ") + kTabNames[tab_] : reset_sure_ ? "Click to confirm" : "Reset all";
        const float rx = ax + cw + 8, rw = TextW(reset, SemiBold, 14) + 24;
        if (Hit("##reset", rx, y_, rw, 44)) {
            if (plain) Reset(tab_);
            else if (!reset_sure_) reset_sure_ = true;
            else { for (const int i : kTabOrder) Reset(i); reset_sure_ = false; }
        } else if (reset_sure_ && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) reset_sure_ = false;
        TextCentre(rx, y_, rw, 44, reset, !plain && reset_sure_ ? T().bad : hot_ ? T().text : T().soft, SemiBold, 14);
        y_ = std::max(left, y_ + 44);
        EndPage();
    }
    // The themes, each drawn as a small window in its own colours.
    void ThemeGrid() {
        y_ += 6;
        Text(X(), y_, "Theme", T().text, SemiBold, 15);
        y_ += 30;
        const float gap = 14, w = (RowW() - 2 * gap) / 3, h = 118, all = h + 9 + 17 + 2 + 18;
        int pick = -1;
        for (int i = 0; i < kThemeCount; ++i) {
            const Theme& t = settings_.dark ? kThemes[i].dark : kThemes[i].light;
            const float x = X() + float(i % 3) * (w + gap), y = y_ + float(i / 3) * (all + gap + 4);
            if (Hit(kThemes[i].id, x, y, w, all, 11)) pick = i;
            const unsigned ring = i == theme_ ? T().accent : hot_ ? T().dim : T().border;
            Fill(x - 2, y - 2, w + 4, h + 4, ring, 13);
            Fill(x, y, w, h, t.bg, 11);
            const float ix = x + 14, iw = w - 28;
            static const std::string game = GAME_NAME;  // "NHL 20": the number in the accent, as in the title bar
            static const size_t number = game.rfind(' ') + 1;
            const float n = Text(ix, y + 10, game.substr(0, number), t.title, HeavyItalic, 20), m = Text(ix + n, y + 10, game.substr(number), t.accent, HeavyItalic, 20);
            float at = ix + n + m + 8;
            Lean(y + 22, [&] { Fill(at, y + 15, 44, 14, t.accent, 4); });
            Fill(at + 52, y + 19.5f, 30, 5, t.dim, 2.5f);
            Box(ix, y + 44, iw, 20, t.panel, t.border, 5);
            Fill(ix, y + 83, 70, 6, t.text, 3);
            Lean(y + 86, [&] { Fill(ix + iw - 52, y + 76, 52, 20, t.accent, 5); });
            Text(x, y + h + 9, kThemes[i].name, T().text, SemiBold, 14, w);
            Text(x, y + h + 9 + 19, kThemes[i].note, T().soft, Regular, 13, w);
        }
        y_ += float((kThemeCount + 2) / 3) * (all + gap + 4);
        if (pick >= 0) { theme_ = pick; ApplyTheme(); SaveOwn(); }
    }
    // ---- the side panel ----
    struct Fact { std::string name, value; };
    // What a setting does, for the card shown while it is under the mouse or focused.
    std::string About(const std::string& title) const {
        static const char* const sizes[] = {
            "The PS4's own size and the lightest to run, with 1080p menus. Best for older and laptop graphics cards.",
            "The PS4 Pro's size: 44% more pixels than 900p, so players and the crowd look sharper.",
            "2.6 times the pixels of 900p, drawn by the game itself, not upscaled. Needs a strong graphics card with more than 4 GB of memory, and about 4 GB more PC memory. If it stutters or won't start, try 1080p. " GAME_RENDER_CREDIT,
            "Almost 6 times the pixels of 900p, drawn by the game itself, not upscaled. Needs a very strong graphics card with well over 4 GB of memory, and about 4 GB more PC memory. If it stutters or won't start, try 1440p. " GAME_RENDER_CREDIT};
        if (title == "Game resolution") return sizes[settings_.render];
#ifdef _WIN32
        if (title == "Online play") return "Overtime online plays the community on Puck Peak's servers. Host server and Join server are for a private game between two PCs: Online Versus, Online Shootout or NHL Threes.";
#else
        if (title == "Online play") return "Overtime online plays the community on Puck Peak's servers.";
#endif
        static const char* const about[][2] = {
            {"Display size", "The size of the game's window. If it's larger than Game resolution, the picture is scaled up to fit. Fullscreen uses your monitor's size instead."},
            {"Upscaling", "Only matters when the display is larger than the game resolution. FSR 1.0 keeps edges crisp; Bilinear is softer."},
            {"Sharpening", "Makes edges stand out after upscaling. High can look harsh, mostly around text. Off leaves the picture as it is."},
            {"Monitor", "The screen the game opens on. Primary follows your main display. A numbered choice stays with that monitor."},
            {"Fullscreen", "On fills the whole monitor. Off plays in a window of the display size."},
            {"FPS limit", GAME_NAME " itself runs at 60 FPS, so a higher limit doesn't make matches smoother."},
            {"Present mode", "VSync never tears but adds a little delay. Mailbox doesn't tear either, with less delay. Immediate has the least delay and may tear."},
            {"Player name", kOnline ? "Up to 16 letters or numbers, without accents. Other players see it in the game." : "Up to 16 letters or numbers, without accents. The game shows it as your name."},
            {"ShadNet ID", "ShadNet is shadPS4's online account service. Overtime signs you in with it, so use the same ID as in shadPS4."},
            {"ShadNet password", "Only used to sign in to ShadNet. It stays on this PC and is never saved in a profile, so profiles are safe to share."},
            {"Your address", "Your friend connects to this address. Pick the LAN one on the same home network, or a VPN one such as Tailscale over the internet."},
            {"Give your friend", "Send this address to your friend. They choose Join server and type it in."},
            {"Welcome message", "The text of the game's Connect with the NHL screen. Leave it empty for the standard text. The title and buttons stay the game's own."},
            {"Welcome tip", "The text in the blue box beside Accept on the same screen. Leave it empty for the standard text."},
            {"Host's address", "The address your friend sees under Give your friend. They press Play first, then you do."},
            {"Player 1 controller", "Automatic picks a connected controller for you. Choose one by name if you have more than one."},
            {"Game language", "The language the game starts in. These are the ones " GAME_NAME " has."},
            {"Game folder", "The folder of your own PS4 dump, with eboot.bin in it: " GAME_TITLES "."},
            {"Update " GAME_UPDATE_SHORT, "The port needs update " GAME_UPDATE_SHORT ". It's found by itself in the game folder or next to it. Choose folder if yours is somewhere else."},
            {"Update folder", "The folder with the update's own eboot.bin in it. It's merged with the game when you press Play."},
            {"Logs", "A log is saved each time you play. Attach the newest one when you report a problem."},
            {"Logs folder", "Any folder you can write to. The launcher's and the game's logs go there."},
            {"Theme", "The launcher's colours. Every theme has a light and a dark version."},
            {"FPS counter", "Shows the frame rate, frame times, the clock, graphics memory, processor load and the picture's size while you play."},
            {"FPS box opacity", "100% is a solid box, 0% only the numbers. In the game, the port's own menu (hold L3 + R3, or press Insert) sets it finer, and you can see it change."},
            {"Check for updates", "Asks GitHub for the newest version when the launcher opens. It never installs anything by itself."},
            {"Frame statistics", "Writes frame timing to the log every few seconds. Turn it on to report stutter, then off again."},
            {"Clear the shader cache", "Rebuilds the game's shaders at every start, so it stutters at first. Use it once if the picture looks broken after an update, then turn it off."},
            {"Vulkan validation", "Checks every graphics command, for developers. The game runs much slower with it."},
            {"Menu trace", "Logs what the in-game menu does with your keys. Only needed if you're asked for it."},
            {"Data folder", "Holds your settings, profiles, saves, trophies and shader cache. Updating the port doesn't touch it."}};
        for (const auto& a : about) if (title == a[0]) return a[1];
        return "";
    }
    // The card that explains: the setting pointed at, or what the tab shows on its own. Its height
    // doesn't change with a longer or shorter text, so the buttons under it stay where they are.
    void Explain(const std::string& title, const std::string& text, const std::vector<Fact>& facts) {
        const std::string about = explain_.empty() ? "" : About(explain_);
        if (about.empty()) Card(title, text, facts, 5);
        else Card(explain_ == "Game resolution" ? std::string("Playing at ") + kRenderNames[settings_.render] : explain_, about, {}, 5);
    }
    void Card(const std::string& title, const std::string& text, const std::vector<Fact>& facts, int least_lines = 0) {
        const float x = X() + W() - kAsideW, w = kAsideW - 36, line = 13.5f * 1.5f, small = 18;
        const auto lines = text.empty() ? std::vector<std::string>() : Wrap(text, Regular, 13.5f, w);
        std::vector<std::vector<std::string>> values;
        float h = 32 + 19.5f + (lines.empty() ? 0 : 5 + line * float(lines.size()));
        for (const auto& f : facts) {
            values.push_back(Wrap(f.value, SemiBold, 13.5f, w - 14 - TextW(f.name, Regular, 13.5f)));
            h += 9 + small * float(values.back().size());
        }
        if (least_lines) h = std::max(h, 32 + 19.5f + 5 + line * float(least_lines));
        Box(x, y_, kAsideW, h, T().panel, T().border, 12);
        float y = y_ + 16;
        Text(x + 18, y, title, T().title, SemiBold, 16, w);
        y += 19.5f;
        if (!lines.empty()) y += 5 + Paragraph(x + 18, y + 5, text, T().soft, Regular, 13.5f, w, line);
        for (size_t i = 0; i < facts.size(); ++i) {
            y += 9;
            Text(x + 18, y, facts[i].name, T().soft, Regular, 13.5f);
            for (const auto& v : values[i]) { Text(x + 18 + w - TextW(v, SemiBold, 13.5f), y, v, T().text, SemiBold, 13.5f); y += small; }
        }
        y_ += h + 12;
    }
    void Cards() {
        const auto pc = [&] {
            std::vector<Fact> facts;
            if (!card_.empty()) facts.push_back({"Graphics card", card_});
            if (const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(window_)))
                facts.push_back({"Screen", std::to_string(int(std::lround(float(m->w) * m->pixel_density))) + " \xC3\x97 " + std::to_string(int(std::lround(float(m->h) * m->pixel_density)))});
            facts.push_back({"Game", Good() ? sfo_.title + ", update " GAME_UPDATE_SHORT : check_.state == FolderState::None ? "Not chosen yet" : "Folder needs a look"});
            Card("This PC", "", facts);
        };
        if (tab_ == 0) {
            pc();
            Explain(std::string("Playing at ") + kRenderNames[settings_.render], About("Game resolution"), {});
        } else if (tab_ == 1) {
            const std::string& m = settings_.online_mode;
            if (m == "overtime") Explain("Overtime online", "The game's own Online Versus on Puck Peak Overtime's servers, against shadPS4 players too.", {});
            else if (m == "host") Explain("Before you host", "The server starts and stops with the game. Allow these ports through your firewall.",
                                       {{"TCP", "42230, 40443, 40080, 10041, 10744, 10745, 17502"}, {"UDP", "17502"}});
            else if (m == "join") Explain("Before you join", "Your friend presses Play first, so the server is up when you connect.", {});
#ifdef _WIN32
            else Explain("Play with others", "Pick Overtime online to play the community, or host a private game for a friend.", {});
#else
            else Explain("Play with others", "Pick Overtime online to play the community.", {});
#endif
        } else if (tab_ == 2) {
            Explain("In the game", "", {{"Quit", "Hold B for 2 seconds"}, {"Port settings", "Hold L3 + R3 for 1 second, or Insert"}});
            Card("In this launcher", "", {{"Pages", "L2 and R2"}, {"Settings tabs", "L1 and R1"}, {"Play", "Start"}});
        } else if (tab_ == 3) {
            pc();
            Explain("About these folders", "Point at a setting to see what it does. The launcher remembers these for every profile.", {});
        } else if (tab_ == 4) {
            Card("Theme and mode", "Every theme has a light and a dark version. Switch with the sun or moon at the top.", {{"Theme", kThemes[theme_].name}, {"Mode", settings_.dark ? "Dark" : "Light"}});
        } else {
            Explain("Sending a report?", "Turn on frame statistics, play until it happens, then use Open logs in the menu beside Play.", {});
        }
    }
    void ControllerRow() {
        std::vector<std::string> labels = {"Automatic"}, guids = {""};
        bool connected = settings_.gamepad.empty();
        for (const auto& g : gamepads_) {
            labels.push_back(g.name);
            guids.push_back(g.guid);
            connected |= g.guid == settings_.gamepad;
        }
        if (!connected) { labels.push_back("Not connected now"); guids.push_back(settings_.gamepad); }
        std::vector<const char*> names;
        for (const auto& l : labels) names.push_back(l.c_str());
        int at = 0;
        for (size_t i = 0; i < guids.size(); ++i) if (guids[i] == settings_.gamepad) at = int(i);
        const std::string hint = gamepads_.empty() ? "No controller is connected. The keyboard works too." : "Connected: " + gamepads_[0].name +
                                 (gamepads_.size() > 1 ? " and " + std::to_string(gamepads_.size() - 1) + " more." : ".");
        if (SliderRow("Player 1 controller", hint, &at, names.data(), int(names.size()), 0)) settings_.gamepad = guids[size_t(at)];
    }
    void PathsTab() {
        bool browse = false;
        if (PathRow("Game folder", Good() ? sfo_.title + " found, update " GAME_UPDATE_SHORT "." : "Your dump: the folder with eboot.bin in it.", folder_edit_,
                    sizeof folder_edit_, &browse))
            SetGame(folder_edit_);
        if (browse) Browse(FolderChosen, nullptr, settings_.game);
        if (!Good() && mode_ == Mode::Tab) { y_ -= 10; Note(check_.message, check_.state == FolderState::None ? Tone::Plain : Tone::Bad, RowW()); y_ += 8; }
        static const char* const update_names[] = {"Beside the game", "Choose folder"};
        int update_mode = update_choose_ ? 1 : 0;
        if (SliderRow("Update " GAME_UPDATE_SHORT, update_choose_ ? "Read from its own folder and merged when you press Play."
                                                                  : "Found beside the game folder, or already in it.", &update_mode, update_names, 2, 0)) {
            update_choose_ = update_mode == 1;
            if (!update_choose_) SetUpdate("");
        }
        if (update_choose_) {
            if (PathRow("Update folder", "Holds the " GAME_UPDATE_SHORT " update's eboot.bin.", update_edit_, sizeof update_edit_, &browse))
                SetUpdate(update_edit_);
            if (browse) Browse(FolderChosen, this, settings_.update.empty() ? settings_.game : settings_.update);
        }
        static const char* const log_names[] = {"Launcher folder", "Choose folder"};
        int log_mode = log_choose_ ? 1 : 0;
        if (SliderRow("Logs", log_choose_ ? "Saved in a folder of your own." : "Saved next to the launcher.", &log_mode, log_names, 2, 0)) {
            log_choose_ = log_mode == 1;
            if (!log_choose_) { settings_.log_dir.clear(); log_edit_[0] = 0; }
        }
        if (log_choose_) {
            if (PathRow("Logs folder", "Where the launcher and game logs are written.", log_edit_, sizeof log_edit_, &browse)) {
                settings_.log_dir = Trim(log_edit_);
                changed_ = true;
            }
            if (browse) Browse(LogFolderChosen, nullptr, settings_.log_dir);
        }
    }
    void Browse(SDL_DialogFileCallback answer, void* target, const std::string& from) {
        const std::string start = from.empty() ? Env("HOME") : Parent(from);
        SDL_ShowOpenFolderDialog(answer, target, window_, start.empty() ? nullptr : start.c_str(), false);
    }

    // ---- Trophies ----
    void Cup(float x, float y, unsigned colour) {  // a 24 box
        const auto p = [&](float a, float b) { return ImVec2(x + a, y + b); };
        const float t = 1.8f;
        d_->PathLineTo(At(x + 8, y + 9)); d_->PathLineTo(At(x + 8, y + 4)); d_->PathLineTo(At(x + 16, y + 4)); d_->PathLineTo(At(x + 16, y + 9));
        d_->PathArcTo(At(x + 12, y + 9), S(4), 0, IM_PI, 16);
        d_->PathStroke(Col(colour), ImDrawFlags_Closed, S(t));
        for (float side : {-1.0f, 1.0f}) {
            const float cx = x + 12;
            d_->PathLineTo(At(cx + side * 4, y + 6)); d_->PathLineTo(At(cx + side * 7, y + 6)); d_->PathLineTo(At(cx + side * 7, y + 7));
            d_->PathArcTo(At(cx + side * 4, y + 7), S(3), side > 0 ? 0 : IM_PI, IM_PI * 0.5f, 10);
            d_->PathStroke(Col(colour), 0, S(t));
        }
        Stroke({p(12, 13), p(12, 17)}, t, colour);
        Stroke({p(10, 17), p(14, 17)}, t, colour);
        Stroke({p(9, 20), p(15, 20)}, t, colour);
    }
    // Whether the names are there, and a box for the player's own key when they aren't.
    void KeyLine(const Trophies& t) {
        const float cy = y_ + 18;
        Dot(X(), cy - 3.5f, 7, t.have_names ? T().ok : T().accent2);
        const std::string note = !key_error_.empty() ? key_error_ : t.have_names ? "Trophy key found: names and grades shown." : t.key_note;
        const float w = std::min(TextW(note, Regular, 13), W() - 16 - 233 - (t.have_names || !t.key_helps ? 0 : adding_key_ ? 380 : 130));
        TextMid(X() + 16, cy, note, key_error_.empty() ? T().soft : T().bad, Regular, 13, w);
        const float x = X() + 16 + w + 14;
        if (!t.have_names && t.key_helps && !adding_key_) {
            if (Link("##addkey", x + TextW("Add your key", SemiBold, 13), cy, "Add your key", T().text, SemiBold, 13)) adding_key_ = focus_key_ = true;
        } else if (!t.have_names && t.key_helps) {
            if (focus_key_) ImGui::SetKeyboardFocusHere();
            const float bw = TextW("Save", SemiBold, 13) + 26;
            Input("##key", x, y_, 290, 36, key_edit_, sizeof key_edit_, "Release trophy key, 32 characters", ImGuiInputTextFlags_Password | ImGuiInputTextFlags_CharsNoBlank, nullptr, true, 13);
            if (ImGui::IsItemActive()) focus_key_ = false;
            bool save = ImGui::IsItemDeactivated() && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
            save |= Button("##savekey", x + 298, y_, bw, 36, "Save", Look::Accent, 13, 9);
            if (save) key_save_ = true;  // after the page: it loads the trophies again
        }
        y_ += 50;
    }
    void SaveKey() {
        key_save_ = false;
        unsigned char key[16];
        const std::string text = Trim(key_edit_);
        if (text.size() != 32 || !HexKey(text.c_str(), key)) { key_error_ = "A key is exactly 32 characters, 0-9 and A-F."; return; }
        std::memset(key, 0, sizeof key);
        const bool ok = SetPortValue(places_.data, "trophy_key", text);
        SDL_memset(key_edit_, 0, sizeof key_edit_);
        adding_key_ = false;
        ShowTrophies();
        if (!ok) key_error_ = "The key couldn't be saved: " + std::string(SDL_GetError());
    }
    void TrophiesPage() {
        Heading("Trophies", "Unlocks are saved on this PC as you play. No PSN account needed.");
        const Trophies& t = trophies_;
        if (!t.have_trp) {
            Note(settings_.game.empty() ? "Choose your game folder first: the list comes from the game's own trophy file."
                                        : "The game folder has no sce_sys/trophy/trophy00.trp, so trophies can't be listed.", Tone::Plain);
            EndPage();
            return;
        }
        static const char grades[] = "PGSB";
        static const char* const grade_names[] = {"Platinum", "Gold", "Silver", "Bronze"};
        int got = 0, all_of[4] = {}, got_of[4] = {};
        for (const auto& i : t.items) {
            got += i.unlocked ? 1 : 0;
            for (int g = 0; g < 4; ++g) if (i.grade == grades[g]) { ++all_of[g]; got_of[g] += i.unlocked ? 1 : 0; }
        }
        y_ += 18;
        const float h = 20 + 42.5f + 4 + 16 + 20;
        Fill(X(), y_, W(), h, T().panel, 12);
        const float nx = X() + 23, ny = y_ + 20 - 42.5f * 0.1f;
        const float n = Text(nx, ny, std::to_string(got), T().title, Face::Title, 42.5f);
        const std::string of = " / " + std::to_string(t.items.size());
        Text(nx + n, ny + (42.5f - 26.5f), of, T().off, Face::Title, 26.5f);
        Text(nx, y_ + 20 + 46.5f, "unlocked", T().soft, Regular, 13);
        const float bx = nx + std::max(n + TextW(of, Face::Title, 26.5f), 54.0f) + 36, bw = X() + W() - 23 - bx;
        const float by = y_ + (h - (t.have_names ? 35.0f : 7.0f)) / 2;
        Fill(bx, by, bw, 7, T().border, 3.5f);
        if (got && !t.items.empty()) Fill(bx, by, std::max(7.0f, bw * float(got) / float(t.items.size())), 7, T().accent, 3.5f);
        if (t.have_names) {
            float gx = bx;
            for (int g = 0; g < 4; ++g) {
                const float cy = by + 27;
                Dot(gx, cy - 4.5f, 9, T().grade[g]);
                TextMid(gx + 16, cy, grade_names[g], T().soft, Regular, 13);
                gx += 23 + TextW(grade_names[g], Regular, 13);
                const std::string c = std::to_string(got_of[g]) + " / " + std::to_string(all_of[g]);
                TextMid(gx, cy, c, T().text, SemiBold, 13);
                gx += TextW(c, SemiBold, 13) + 25;
            }
        }
        y_ += h + 20;
        KeyLine(t);
        static const char* const filters[] = {"All", "Unlocked", "Locked"};
        Slider("##filter", X() + W() - 213, y_ - 50, 213, 36, &trophy_filter_, filters, 3, false, 13.5f);
        const float gap = 11, cw = (W() - 2 * gap) / 3, ch = 65;
        int shown = 0;
        for (const auto& i : t.items) {
            if ((trophy_filter_ == 1 && !i.unlocked) || (trophy_filter_ == 2 && i.unlocked)) continue;
            const float cx = X() + float(shown % 3) * (cw + gap), cy = y_ + float(shown / 3) * (ch + gap);
            ++shown;
            int g = -1;
            for (int k = 0; k < 4; ++k) if (i.grade == grades[k]) g = k;
            const bool secret = i.hidden && !i.unlocked;
            const std::string name = !t.have_names ? "Trophy " + std::to_string(i.id + 1) : secret ? "Hidden trophy" : i.name;
            const std::string meta = (g >= 0 ? std::string(grade_names[g]) + " \xC2\xB7 " : "") +
                                     (i.unlocked ? "Unlocked " + FormatTime(i.unlocked * SDL_NS_PER_SECOND, false) : "Locked");
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, i.unlocked ? 1.0f : 0.8f);
            Box(cx, cy, cw, ch, i.unlocked ? T().panel : T().bg, T().border, 11);
            Fill(cx + 15, cy + 13, 39, 39, T().input, 9);
            SDL_Texture* picture = !secret && size_t(i.id) < pictures_.size() ? pictures_[size_t(i.id)] : nullptr;
            if (picture) d_->AddImageRounded(ImTextureID(reinterpret_cast<intptr_t>(picture)), Px(cx + 15, cy + 13), Px(cx + 54, cy + 52), ImVec2(0, 0), ImVec2(1, 1),
                                             ImGui::GetColorU32(ImVec4(1, 1, 1, i.unlocked ? 1.0f : 0.45f)), S(9));
            else Cup(cx + 15 + 7.5f, cy + 13 + 7.5f, g >= 0 ? T().grade[g] : i.unlocked ? T().accent : T().off);
            Text(cx + 66, cy + 15, name, T().text, SemiBold, 13.5f, cw - 80);
            Text(cx + 66, cy + 34, meta, T().soft, Regular, 13, cw - 80);
            ImGui::PopStyleVar();
            if (!i.detail.empty() && !secret && ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(Px(cx, cy), Px(cx + cw, cy + ch))) Tip(i.detail.c_str());
        }
        if (!shown) { y_ -= 14; Note(trophy_filter_ == 1 ? "None unlocked yet." : "Every trophy is unlocked."); }
        y_ += float((shown + 2) / 3) * (ch + gap) - (shown ? gap : 0);
        EndPage();
        if (key_save_) SaveKey();
    }

    // ---- Saves ----
    template <typename Buttons> void SaveRow(const std::string& title, const std::string& sub, const std::string& when, const std::string& size, Buttons buttons) {
        const float inner = 14 * kLine[SemiBold] + 3 + 13 * kLine[Regular], cy = y_ + 12 + inner / 2, right = X() + W();
        const bool columns = !size.empty();
        Text(X(), y_ + 12, title, T().text, SemiBold, 14, W() - (columns ? 380 : 160));
        Text(X(), y_ + 12 + 14 * kLine[SemiBold] + 3, sub, T().soft, Regular, 13, W() - (columns ? 380 : 160));
        if (columns) {
            TextMid(right - 98 - 21 - 71 - 21 - 151, cy, when, T().soft, Regular, 13);
            TextMid(right - 98 - 21 - TextW(size, Regular, 13), cy, size, T().soft, Regular, 13);
        }
        buttons(right, cy);
        y_ += 24 + inner;
        Line(X(), y_, W());
        y_ += 1;
    }
    void Section(const char* text) {
        y_ += 27;
        Text(X(), y_, text, T().text, SemiBold, 15);
        y_ += 15 * kLine[SemiBold] + 11;
        Line(X(), y_, W());
        y_ += 5;
    }
    void SavesPage() {
        Heading("Saves", GAME_NAME "'s saves on this PC. Back them up before you update the port.");
        const std::string root = SaveRoot();
        const bool idle = !Running();
        y_ += 18;
        const float h = 28 + 36.9f;
        Fill(X(), y_, W(), h, T().panel, 11);
        Text(X() + 20, y_ + 14, "Save folder", T().soft, Regular, 13);
        const std::string all = all_done_ ? "Backed up" : "Back up all";
        const float bw = TextW("Back up all", SemiBold, 13) + 28, ow = TextW("Open folder", SemiBold, 13) + 28, by = y_ + h / 2 - 18, right = X() + W() - 20;
        Text(X() + 20, y_ + 14 + 18.7f, root, T().text, SemiBold, 15, W() - 40 - bw - ow - 30);
        if (Button("##backup", right - bw, by, bw, 36, all, Look::Accent, 13, 9, idle && !saves_.empty())) all_done_ = MakeBackup(root, Stamp(), "");
        if (Hit("##open", right - bw - 9 - ow, by, ow, 36)) OpenFolder(root);
        Outline(right - bw - 9 - ow, by, ow, 36, T().border, 9);
        Hover(right - bw - 9 - ow, by, ow, 36, 9);
        TextCentre(right - bw - 9 - ow, by, ow, 36, "Open folder", T().text, SemiBold, 13);
        y_ += h;
        if (!saves_note_.empty()) Note(saves_note_, saves_tone_);
        Section("On this PC");
        if (saves_.empty()) { y_ -= 4; Note("No saves yet: the game makes them the first time it saves."); }
        std::string one, one_name;
        for (size_t i = 0; i < saves_.size(); ++i) {
            const SaveItem& s = saves_[i];
            ImGui::PushID(int(i));
            SaveRow(s.title, s.subtitle.empty() ? s.relative : s.subtitle, FormatTime(s.modified), FormatBytes(s.bytes), [&](float r, float cy) {
                const bool done = std::find(done_.begin(), done_.end(), s.relative) != done_.end();
                if (Button("##one", r - 98, cy - 16, 98, 32, done || all_done_ ? "Backed up" : "Back up", Look::Lined, 13, 7, idle)) one = s.relative, one_name = s.title;
            });
            ImGui::PopID();
        }
        if (!one.empty() && MakeBackup(root, Stamp() + " " + SafeName(one_name), one)) done_.push_back(one);
        Section("Backups");
        if (backups_.empty()) { y_ -= 4; Note("No backups yet. They're kept in the save-backups folder beside your saves."); }
        int restore = -1;
        for (size_t i = 0; i < backups_.size(); ++i) {
            const Backup& b = backups_[i];
            ImGui::PushID(int(1000 + i));
            SaveRow(b.name, FormatTime(b.modified) + " \xC2\xB7 " + FormatBytes(b.bytes), "", "", [&](float r, float cy) {
                const bool sure = restore_armed_ == b.path && SDL_GetTicks() - restore_armed_at_ < 6000;
                const float rw = sure ? 134.0f : 98.0f;
                if (Button("##restore", r - rw, cy - 16, rw, 32, sure ? "Click to confirm" : "Restore", sure ? Look::Accent : Look::Lined, 13, 7, idle)) {
                    if (sure) restore = int(i); else { restore_armed_ = b.path; restore_armed_at_ = SDL_GetTicks(); }
                }
            });
            ImGui::PopID();
        }
        if (restore >= 0) Restore(Backup(backups_[size_t(restore)]));
        EndPage();
    }
    static std::string SafeName(const std::string& s) {
        std::string out;
        for (char ch : s) out += (SDL_isalnum(static_cast<unsigned char>(ch)) || ch == ' ' || ch == '-' || ch == '_') ? ch : '_';
        out = out.substr(0, 40);
        while (!out.empty() && out.back() == ' ') out.pop_back();
        return out;
    }
    // A backup: <data>/save-backups/<name>/savedata/..., the whole folder or one save (relative to it).
    bool MakeBackup(const std::string& root, const std::string& name, const std::string& relative) {
        const std::string target = Join(Join(BackupRoot(), name), "savedata");
        bool ok;
        if (relative.empty()) {
            ok = CopyTree(root, target);
        } else {
            const std::string from = Join(root, relative), to = Join(target, relative);
            ok = SDL_CreateDirectory(Parent(to).c_str()) && CopyTree(from, to) && (!IsDir(from + ".sce_sys") || CopyTree(from + ".sce_sys", to + ".sce_sys"));
        }
        saves_note_ = ok ? "" : "The backup couldn't be made completely: " + std::string(SDL_GetError());
        saves_tone_ = Tone::Bad;
        backups_ = ListBackups(BackupRoot());
        return ok;
    }
    // Restore: the saves there now are copied to a backup of their own first. The saves in
    // the backup replace theirs; a save that isn't in it stays as it is.
    void Restore(const Backup& b) {
        restore_armed_.clear();
        const std::string root = SaveRoot(), from = Join(b.path, "savedata");
        const auto wrong = [&](const std::string& text) { saves_note_ = text; saves_tone_ = Tone::Bad; };
        const auto items = ListSaves(from);
        if (items.empty()) return wrong("That backup has no saves in it, so nothing was changed.");
        if (IsDir(root)) {
            const std::string keep = Join(Join(BackupRoot(), Stamp() + " before restore"), "savedata");
            if (!CopyTree(root, keep)) return wrong("The saves there now couldn't be backed up first, so nothing was restored: " + std::string(SDL_GetError()));
        }
        bool ok = true;
        for (const auto& s : items) {
            const std::string to = Join(root, s.relative);
            ok = RemoveTree(to) && RemoveTree(to + ".sce_sys") && SDL_CreateDirectory(Parent(to).c_str()) && CopyTree(s.path, to) &&
                 (!IsDir(s.meta) || CopyTree(s.meta, to + ".sce_sys")) && ok;
        }
        saves_note_ = ok ? "Restored " + b.name + ". The saves from before are in a backup of their own." : "The restore wasn't complete: " + std::string(SDL_GetError());
        saves_tone_ = ok ? Tone::Ok : Tone::Bad;
        saves_ = ListSaves(root);
        backups_ = ListBackups(BackupRoot());
        done_.clear();
        all_done_ = false;
    }

    // ---- the bar: the version, how things stand, Play and its menu ----
    void PlayBar() {
        Line(0, 0, w_);
        const float cy = kBarH / 2;
        // "v0.4.4"; a build between releases (v0.4.4-2-g1234567) reads "v0.4.4+".
        const size_t dash = places_.version.find('-');
        const std::string version = dash == std::string::npos ? places_.version : places_.version.substr(0, dash) + "+";
        const std::string news = update_.state == UpdateCheck::Asking ? "Checking\xE2\x80\xA6" : update_.state == UpdateCheck::Latest ? "Up to date"
                                 : update_.state == UpdateCheck::Newer ? update_.latest + " is out" : update_.state == UpdateCheck::Failed ? "Open releases" : "Check for updates";
        const float vw = std::max({TextW(version, SemiBold, 14), TextW(news, Regular, 13), 88.0f}) + 32;
        if (Hit("##version", kPadX, cy - 27, vw, 54, 10)) {
            if (update_.state == UpdateCheck::Newer || update_.state == UpdateCheck::Failed) OpenUrl(GAME_RELEASES_URL);
            else update_.Start(places_);
        }
        Fill(kPadX, cy - 27, vw, 54, T().panel, 10);
        if (update_.state == UpdateCheck::Newer) Outline(kPadX, cy - 27, vw, 54, T().accent, 10, 2);
        Hover(kPadX, cy - 27, vw, 54, 10);
        Text(kPadX + 16, cy - 18, version, T().text, SemiBold, 14, vw - 32);
        Text(kPadX + 16, cy + 1, news, T().soft, Regular, 13, vw - 32);

        const float caret = w_ - kPadX - 5 - 52, play = caret - 7 - 206, x = kPadX + vw + 22, left = play - 28 - x;
        const bool told = !run_.status.empty();
        const Tone tone = told ? run_.tone : Good() ? Tone::Ok : check_.state == FolderState::None ? Tone::Plain : Tone::Bad;
        Dot(x, cy - 13 - 0.5f, 9, tone == Tone::Plain ? T().dim : ToneColour(tone));
        const unsigned ink = tone == Tone::Bad ? T().bad : T().text;
        const auto lines = Wrap(told ? run_.status : State(), SemiBold, told ? 13.5f : 15.0f, left - 18);
        if (lines.size() > 1) {  // a long message: up to three lines in place of the summary
            const size_t n = std::min<size_t>(lines.size(), 3);
            for (size_t i = 0; i < n; ++i) TextMid(x + 18, cy + (float(i) - float(n - 1) / 2) * 17, lines[i] + (i == 2 && lines.size() > 3 ? "\xE2\x80\xA6" : ""), ink, Medium, 13);
        } else {
            TextMid(x + 18, cy - 9, lines[0], ink, SemiBold, told ? 13.5f : 15.0f);
            const std::string mode = kOnlineNames[IndexOf(kOnlineIds, Count(kOnlineIds), settings_.online_mode, 0)], game = kRenderNames[settings_.render], screen = settings_.Shown();
            const std::string sum = Good() ? game + (game == screen ? "" : " to " + screen) + ", " + kUpscalerNames[settings_.upscaler] + ", " + (kOnline ? mode + ", " : "") + Active().name + " profile"
                                           : check_.message;
            TextMid(x, cy + 11.5f, sum, T().soft, Regular, 13.5f, left);
        }

        const bool choose = !Running() && !Good();
        if (LeanButton("##play", play, cy - 28, 206, 56, Running() ? T().border : T().accent, 11, !Running())) {
            if (choose) { Go(Page::Settings); next_tab_ = 3; find_[0] = 0; only_ = false; Browse(FolderChosen, nullptr, settings_.game); }
            else Play();
        }
        if (frames_ == 1 && CanPlay()) ImGui::SetItemDefaultFocus();
        const unsigned on = Running() ? T().dim : T().on_accent;
        if (Running() || choose) TextCentre(play, cy - 29, 206, 56, Running() ? "PLAYING" : "CHOOSE GAME", on, HeavyItalic, 26);
        else {
            const float pw = TextW("PLAY", HeavyItalic, 31), px = play + (206 - 17 - 12 - pw) / 2;
            d_->AddTriangleFilled(At(px + 1.5f, cy - 8.5f), At(px + 16, cy), At(px + 1.5f, cy + 8.5f), Col(on));
            d_->AddTriangle(At(px + 1.5f, cy - 8.5f), At(px + 16, cy), At(px + 1.5f, cy + 8.5f), Col(on), S(1.5f));
            Text(px + 29, cy - 31 * kLine[HeavyItalic] / 2 - 1, "PLAY", on, HeavyItalic, 31);
        }
        const bool open = ImGui::IsPopupOpen("##more");
        if (LeanButton("##caret", caret, cy - 28, 52, 56, T().accent, 11)) ImGui::OpenPopup("##more");
        if (hot_ && !open) Tip("More ways to play");
        ChevronDown(caret + 26, cy, 18, T().on_accent, !open);
        const float h = 12 + 42 * float(kMoreItems);
        Menu("##more", caret + 52 - 264, cy - 28 - 10 - h, 264, h, [&] {
            float y = 6;
            bool close = false;
            if (kOnline && MenuItem("##offline", &y, 264, 42, 16, "Play offline this time", T().text, CanPlay())) { Play(true); close = true; }
#ifdef _WIN32
            if (MenuItem("##steam", &y, 264, 42, 16, "Add to Steam", T().text, !Running())) { AddToSteam(); close = true; }
            if (MenuItem("##old", &y, 264, 42, 16, "Open the old launcher", T().text, !Running())) { OldLauncher(); close = true; }
#endif
            if (MenuItem("##logs", &y, 264, 42, 16, "Open logs", T().text)) { OpenFolder(LogFolder(places_, settings_.log_dir)); close = true; }
            return close;
        });
    }

    // ---- themes ----
    void SetDark(bool dark) {
        settings_.dark = dark;
        ApplyTheme();
        changed_ = true;
    }
    void ApplyTheme() {
        g_theme = settings_.dark ? &kThemes[theme_].dark : &kThemes[theme_].light;
        StyleTitleBar(window_, T(), settings_.dark);
        ImVec4* c = ImGui::GetStyle().Colors;
        c[ImGuiCol_WindowBg] = Hex(T().bg);
        c[ImGuiCol_PopupBg] = Hex(T().panel);
        c[ImGuiCol_Text] = Hex(T().text);
        c[ImGuiCol_TextDisabled] = Hex(T().dim);
        c[ImGuiCol_Border] = Hex(T().border);
        c[ImGuiCol_TextSelectedBg] = Hex(T().accent, 0.35f);
        c[ImGuiCol_InputTextCursor] = Hex(T().accent);
        c[ImGuiCol_NavCursor] = ImVec4(0, 0, 0, 0);  // the launcher draws its own
        c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_ScrollbarGrab] = Hex(T().border);
        c[ImGuiCol_ScrollbarGrabHovered] = c[ImGuiCol_ScrollbarGrabActive] = Hex(T().dim);
    }

    // ---- the pages, the folders and the game ----
    void Go(Page p) {
        if (p == Page::Trophies) ShowTrophies();
        else if (p == Page::Saves) ShowSaves();
        page_ = p;
        renaming_ = reset_sure_ = false;
    }
    void ShowTrophies() {
        const bool art = pictures_game_ != settings_.game || pictures_.empty();
        trophies_ = LoadTrophies(settings_.game, places_.data, art);
        key_error_.clear();
        page_ = Page::Trophies;
        if (!art) return;
        DropPictures();
        pictures_game_ = settings_.game;
        for (auto& i : trophies_.items) {
            SDL_Texture* t = i.picture.empty() ? nullptr : SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, kPicture, kPicture);
            if (t) { SDL_UpdateTexture(t, nullptr, i.picture.data(), kPicture * 4); SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND); }
            pictures_.push_back(t);
            i.picture = {};
        }
    }
    void DropPictures() {
        for (SDL_Texture* t : pictures_) if (t) SDL_DestroyTexture(t);
        pictures_.clear();
    }
    void ShowSaves() {
        saves_ = ListSaves(SaveRoot());
        backups_ = ListBackups(BackupRoot());
        saves_note_.clear();
        done_.clear();
        all_done_ = false;
        page_ = Page::Saves;
    }
    std::string SaveRoot() const { return Join(Join(places_.data, "user"), "savedata"); }
    std::string BackupRoot() const { return Join(places_.data, "save-backups"); }
    void Check() {
        check_ = CheckFolder(settings_.game, settings_.update);
        sfo_ = Sfo();
        if (!settings_.game.empty()) ReadSfo(settings_.game, sfo_);
    }
    void SetGame(const std::string& folder) {
        settings_.game = Trim(folder);
        if (folder_edit_ != folder) SDL_strlcpy(folder_edit_, settings_.game.c_str(), sizeof folder_edit_);
        Check();
        changed_ = true;
    }
    void SetUpdate(const std::string& folder) {
        settings_.update = Trim(folder);
        if (update_edit_ != folder) SDL_strlcpy(update_edit_, settings_.update.c_str(), sizeof update_edit_);
        Check();
        changed_ = true;
    }
    void PollDialog() {
        std::lock_guard<std::mutex> lock(g_dialog_lock);
        if (!g_dialog_answered) return;
        g_dialog_answered = false;
        if (g_dialog_target == 1) SetUpdate(g_dialog_answer);
        else if (g_dialog_target == 2) { settings_.log_dir = g_dialog_answer; SDL_strlcpy(log_edit_, g_dialog_answer.c_str(), sizeof log_edit_); changed_ = true; }
        else SetGame(g_dialog_answer);
    }
    void OpenUrl(const char* url) { if (!SDL_OpenURL(url)) Report(std::string("Couldn't open ") + url + ": " + SDL_GetError(), Tone::Bad); }
    void OpenFolder(const std::string& folder) {
        SDL_CreateDirectory(folder.c_str());
        std::string url = "file://";
#ifdef _WIN32
        url += "/";
#endif
        for (char ch : folder) url += ch == '\\' ? '/' : ch;
        if (!SDL_OpenURL(url.c_str())) Report("Couldn't open " + folder + ": " + SDL_GetError(), Tone::Bad);
    }

#ifdef _WIN32
    void OldLauncher() {  // the window with the controller's buttons and keys; both write sacredfire.ini, so this one closes
        if (!IsFile(places_.starter)) { Report(Basename(places_.starter) + " is missing beside the launcher: unpack the whole release again.", Tone::Bad); return; }
        Save();
        const char* args[] = {places_.starter.c_str(), "--classic", nullptr};
        SDL_Process* p = SDL_CreateProcess(args, false);
        if (!p) { Report(std::string("The old launcher couldn't be started: ") + SDL_GetError(), Tone::Bad); return; }
        SDL_DestroyProcess(p);
        SDL_Event quit = {};
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit);
    }
    void AddToSteam() {  // the Windows launcher writes the shortcut and says how it went
        if (!IsFile(places_.starter)) { Report(Basename(places_.starter) + " is missing beside the launcher: unpack the whole release again.", Tone::Bad); return; }
        const char* args[] = {places_.starter.c_str(), "--add-to-steam", nullptr};
        SDL_Process* p = SDL_CreateProcess(args, false);
        if (p) SDL_DestroyProcess(p);
        else Report(std::string("The Steam shortcut couldn't be made: ") + SDL_GetError(), Tone::Bad);
    }
#endif
    void Play(bool offline = false) {
        Check();
        if (!Good()) return;
        if (const int monitor = MonitorIndex()) settings_.monitor = monitor;  // its number now
        if (!IsFile(places_.starter)) {
            Report(Basename(places_.starter) + " is missing beside the launcher: unpack the whole release again.", Tone::Bad);
            return;
        }
        Save();
        const char* args[] = {places_.starter.c_str(), "--play", offline ? "--offline" : nullptr, nullptr};
        run_.process = SDL_CreateProcess(args, false);
        if (!run_.process) {
            Report(std::string("The game couldn't be started: ") + SDL_GetError(), Tone::Bad);
            return;
        }
        run_.started = SDL_GetTicks();
        Report("Starting " GAME_NAME ". The first start takes a minute or so.", Tone::Plain);
        if (Env("BB_LAUNCHER_SCREENSHOT").empty()) SDL_MinimizeWindow(window_);
    }
    void PollRun() {
        if (!run_.process) return;
        int code = 0;
        if (!SDL_WaitProcess(run_.process, false, &code)) return;
        SDL_DestroyProcess(run_.process);
        run_.process = nullptr;
        SDL_RestoreWindow(window_);
        SDL_RaiseWindow(window_);
        const Uint64 minutes = (SDL_GetTicks() - run_.started) / 60000;
        if (code == 0) Report(GAME_NAME " closed after " + std::to_string(minutes) + " min.", Tone::Plain);
        else Report(GAME_NAME " stopped with an error (code " + std::to_string(code) + "). Please attach its log to a report: Open logs shows it.", Tone::Bad);
        if (page_ == Page::Trophies) ShowTrophies();
        if (page_ == Page::Saves) ShowSaves();
    }

    SDL_Window* window_;
    SDL_Renderer* renderer_;
    Fonts fonts_;
    Places places_;
    Ini ini_, own_;
    Settings settings_;
    Profiles profiles_;
    FolderCheck check_;
    Sfo sfo_;
    Run run_;
    UpdateCheck update_;
    std::string card_;
    std::vector<Gamepad> gamepads_;
    std::vector<Address> addresses_;
    Trophies trophies_;
    std::vector<SDL_Texture*> pictures_;
    std::string pictures_game_, key_error_;
    char key_edit_[80] = "", find_[48] = "";
    bool adding_key_ = false, focus_key_ = false, key_save_ = false, only_ = false, reset_sure_ = false;
    Mode mode_ = Mode::Tab;
    std::vector<std::string> monitors_;
    std::string explain_;  // the setting pointed at this frame
    bool show_fps_ = true;
    int fps_box_ = kFpsBoxNormal;
    int primary_ = 0, changed_count_ = 0, rows_ = 0;
    std::vector<SaveItem> saves_;
    std::vector<Backup> backups_;
    std::vector<std::string> done_;
    std::string saves_note_, copied_, restore_armed_;
    Uint64 restore_armed_at_ = 0;
    Tone saves_tone_ = Tone::Plain;
    char folder_edit_[2048] = "", update_edit_[2048] = "", log_edit_[2048] = "", name_edit_[kProfileNameMax + 1] = "";
    bool update_choose_ = false, log_choose_ = false, changed_ = false, all_done_ = false;
    bool renaming_ = false, focus_name_ = false, delete_sure_ = false, hot_ = false;
    int trophy_filter_ = 0, theme_ = 0, tab_ = 0, next_tab_ = -1;
    Page page_ = Page::Settings;
    ImDrawList* d_ = nullptr;
    ImVec2 o_;
    float s_ = 1, w_ = 0, h_ = 0, y_ = 0;
    unsigned frames_ = 0;
};

// The ImGui context's fonts and style.
Fonts SetupImGui() {
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowPadding = ImVec2(0, 0);
    s.ItemSpacing = ImVec2(0, 0);
    s.WindowBorderSize = s.ChildBorderSize = 0.0f;
    s.WindowMinSize = ImVec2(1, 1);
    s.DisabledAlpha = 1.0f;
    ImFontConfig config;
    config.FontDataOwnedByAtlas = false;
    Fonts fonts;
    const struct { const unsigned char *from, *to; } data[kFaces] = {
        {bb_font_regular, bb_font_regular_end}, {bb_font_medium, bb_font_medium_end}, {bb_font_semibold, bb_font_semibold_end},
        {bb_font_title, bb_font_title_end}, {bb_font_heavy, bb_font_heavy_end}, {bb_font_italic, bb_font_italic_end}};
    for (int i = 0; i < kFaces; ++i)
        fonts.face[i] = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data[i].from), int(data[i].to - data[i].from), 16.0f, &config);
    return fonts;
}

// The window's size: the design at the display's scale, or what fits on the screen (the title bar and
// the taskbar left out). It is also the smallest size the window can have.
void SizeWindow(SDL_Window* window, bool resize) {
    float scale = SDL_GetWindowDisplayScale(window) / std::max(0.01f, SDL_GetWindowPixelDensity(window));
    if (scale <= 0.0f) scale = 1.0f;
    SDL_Rect area;
    if (SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(window), &area) && area.w > 0 && area.h > 0)
        scale = std::min({scale, (float(area.w) - 16 * scale) / kDesignW, (float(area.h) - 48 * scale) / kDesignH});
    scale = std::max(scale, 0.4f);
    const int w = int(std::lround(kDesignW * scale)), h = int(std::lround(kDesignH * scale));
    SDL_SetWindowMinimumSize(window, w, h);
    if (resize) SDL_SetWindowSize(window, w, h);
}

}  // namespace

int main(int, char**) {
    SDL_SetHint(SDL_HINT_APP_NAME, GAME_NAME " launcher");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, GAME_NAME, SDL_GetError(), nullptr);
        return 1;
    }
    const std::string screenshot = Env("BB_LAUNCHER_SCREENSHOT");
    const bool deck = Env("SteamDeck") == "1" || Env("SteamGamepadUI") == "1";
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
    if (deck) flags |= SDL_WINDOW_FULLSCREEN;
    // BB_LAUNCHER_SIZE=<w>x<h>: another size, for screenshots.
    int want_w = int(kDesignW), want_h = int(kDesignH);
    const bool sized = std::sscanf(Env("BB_LAUNCHER_SIZE").c_str(), "%dx%d", &want_w, &want_h) == 2;
    SDL_Window* window = SDL_CreateWindow(GAME_NAME, want_w, want_h, flags);
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, nullptr) : nullptr;
    if (!renderer) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, GAME_NAME, SDL_GetError(), nullptr);
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);
    if (!sized && screenshot.empty() && !deck) SizeWindow(window, true);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    const Fonts fonts = SetupImGui();
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    {
    Launcher launcher(window, renderer, fonts);  // sets the title bar's colours before the window shows
    SDL_ShowWindow(window);
    int shot_frames = 0, redraw = 3;
    const int shot_at = std::max(6, std::atoi(Env("BB_LAUNCHER_FRAMES").c_str()));
    bool quit = false;
    while (!quit) {
        SDL_Event event;
        const auto handle = [&] {
            ImGui_ImplSDL3_ProcessEvent(&event);
            redraw = 3;  // hover, focus and menus settle over a few frames
            if (event.type == SDL_EVENT_QUIT) quit = true;
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == SDL_GetWindowID(window)) quit = true;
            if ((event.type == SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED || event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED) && !deck) SizeWindow(window, false);
        };
        // Idle: wait for input (the run and the dialog are polled four times a second).
        if (redraw > 0) --redraw;
        else if (screenshot.empty() && SDL_WaitEventTimeout(&event, 250)) handle();
        while (SDL_PollEvent(&event)) handle();
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        launcher.Frame();  // while minimised too: it polls the game
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED && screenshot.empty()) {
            ImGui::EndFrame();
            continue;
        }
        ImGui::Render();
        SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        const ImVec4 clear = Hex(T().bg);
        SDL_SetRenderDrawColorFloat(renderer, clear.x, clear.y, clear.z, 1.0f);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        if (!screenshot.empty() && ++shot_frames >= shot_at && !launcher.Running()) {
            if (SDL_Surface* shot = SDL_RenderReadPixels(renderer, nullptr)) {
                SDL_SaveBMP(shot, screenshot.c_str());
                SDL_DestroySurface(shot);
            }
            quit = true;
        }
        SDL_RenderPresent(renderer);
    }
    }
    // A game still running keeps running: it doesn't depend on this window.
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
