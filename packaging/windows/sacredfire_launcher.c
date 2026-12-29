/* SacredFire.exe (Windows): the launcher, a native Win32 program (the Linux one is GTK4/Python,
 * which cannot be produced from Linux for the bundled Python; this one is built by the cross
 * toolchain with no dependency beyond Windows). GPL-2.0-or-later.
 *
 * Window: the game folder (picker; the game check decides), the game language, online play
 * (Offline, Join server: the host's address, Host server: this PC runs tools\nhl19_server.py for
 * the session, see "Host server" below), the controller for port 1, the game patches (written to bbport.ini as the in-game menu does), fullscreen,
 * the developer switches (frame statistics, Vulkan validation, clear the shader cache, menu
 * trace), the log folder (empty: logs beside the launcher; BB_LOG_DIR wins over the window), Play/Stop, the
 * log of the run, and buttons for the logs and data folders. Settings are kept in
 * <data>\sacredfire.ini.
 * Built with -DUFC3_DIAGNOSTIC_PACKAGE (the UFC-42 diagnostic test), the launcher keeps its
 * data beside the exe in diagnostic-data and forces the write windows with their audit
 * (BB_WRITE_STEP=1, BB_WRITE_WINDOW=1, BB_WRITE_WINDOW_DIAG=1, BB_WRITE_LOG=0), no .cmd needed.
 * Play does what run.sh does on Linux: the preparation scripts with the bundled Python
 * (python\python.exe, the official embeddable package; game_check, prepare, link_libc,
 * link_modules, gen_import_names with the bundled aerolib.inl, content_profile, patches),
 * then bin\sacredfire-game.exe with the same arguments and BB_RESTART_COMMAND for the in-game
 * restart. Everything printed goes to the window, to <launcher folder>\logs\<time>.log (or
 * <data>\logs when the launcher's folder cannot be written), and to the console
 * when started from one.
 * Command line: `--play` starts the game at once with the saved settings and no window (Steam
 * shortcuts); `--offline` with it plays without the online mode this once; `--game <folder>` sets the
 * folder; `--add-to-steam` adds the Steam shortcut and quits; other arguments go to the game. With no
 * arguments the new launcher opens (bin\NHL19Launcher.exe, launcher/imgui; new_launcher below); `--classic`
 * opens this window, as does a new launcher that is missing or cannot start.
 * Look: the player's game art across the top (banner.png beside this program, or the dump's own
 * sce_sys\pic1.png, read with WIC: no EA art is shipped), a gold stripe, the title with the
 * launcher version and game line, a row of tabs (Game, Display, Online, Controls, Advanced, Log) on a
 * navy page of two columns of sections, < value > selectors for choices, switches for on/off, an orange
 * Play. Updates: the newest GitHub
 * release (scripts\self_update.py), shown in a strip under the header.
 * Game resolution (render= in sacredfire.ini): 900p, the PS4's; 1080p, the PS4 Pro's (BB_NEO=1);
 * 1440p and 4K, patches\NHL19-Resolution.xml (by Kravickas; BB_RENDER) and more memory (BB_DMEM_MB).
 * Data (generated files, saves, shader cache, bbport.ini, logs): %LOCALAPPDATA%\SacredFire, or
 * BB_DATA_DIR; BB_DATA_DIR=. keeps everything beside the executable. UTF-8 inside (the manifest
 * selects the UTF-8 code page), UTF-16 at the Win32 calls. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
/* Winsock and IP Helper are loaded at run time (net_load): the launcher links neither. */
#include <winsock2.h>
#include "../../src/build_version.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <commctrl.h>
#ifndef EM_SETCUEBANNER /* the grey hint in an empty edit (Common Controls 6) */
#define EM_SETCUEBANNER 0x1501
#endif
#include <shlobj.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <wincodec.h>
#include <wincrypt.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define PATHW (MAX_PATH * 4)
static wchar_t root[PATHW];   /* the folder this program runs from */
static wchar_t data[PATHW];   /* data directory */
static wchar_t python[PATHW], game_exe[PATHW], caps_exe[PATHW];

/* ---- settings (<data>\sacredfire.ini) ---- */
typedef struct {
    wchar_t game[PATHW], gamepad[128], player[32];
    wchar_t update[PATHW]; /* the update's folder when it is not beside the game folder (empty: found there) */
    /* Online play: offline, join the server at join_address, or host one at host_address (an
     * IPv4 address of this PC the friend reaches: LAN or VPN). BB_ONLINE_SERVER is the one in use. */
    int online_mode;
    wchar_t join_address[256], host_address[64];
    /* Host server: the words of the "Connect with the NHL" screen (empty: nhl19_server.py's own). Written
     * in the launcher's own window (nhl_launcher.cpp); this one keeps them and passes them on. */
    wchar_t welcome_text[401], welcome_box[201];
    /* Overtime online: the player's ShadNet account (shadPS4's PSN service). sacredfire.ini keeps the
     * password encrypted for this Windows user (DPAPI, "dpapi:<hex>"). */
    wchar_t shadnet_id[17], shadnet_password[128];
    int fullscreen, clear_cache, validation, frame_stats, menu_trace;
    /* UFC 3, as the GoW3R launcher's Video panel: the PS4 output size, the frame-rate cap,
     * the swapchain present mode; show_fps mirrors bbport.ini. */
    int resolution, fps_mode, present_mode, show_fps, upscaler, sharpness;
    /* The window (presented image) size the game's picture is scaled to. */
    int display;
    int skip_movies; /* the EA intro and the first-start video replaced by a short black clip */
    int language;    /* index into languages[] */
    /* The folder the run logs (and the frame/readback CSVs) go to; empty: <data>\logs.
     * BB_LOG_DIR wins over it. */
    wchar_t log_dir[PATHW];
    int update_never; /* Advanced > Updates: Never (no check at start) */
    int dark;         /* the footer's Dark mode switch: the navy theme; off (the default): light */
    int monitor;              /* Display > Monitor: 0 the primary, else its number in SDL's order (BB_DISPLAY) */
    wchar_t monitor_name[128]; /* and its name, to find it again when the order changes */
} Settings;
static Settings settings = {.resolution = 0, .fps_mode = 5, .present_mode = 2, .upscaler = 0, .sharpness = 2, .skip_movies = 0};
/* Choices of the Video panel (index = the saved value). */
/* The size the game draws at, saved as its height (render=). 900p is the PS4's (its menus and output are
 * 1080p); 1080p the PS4 Pro's (BB_NEO=1); 1440p and 4K, menus and output too, patches\NHL19-Resolution.xml
 * (Kravickas), which patches.py applies for BB_RENDER; the game then asks for about 4 GiB more memory.
 * Tested 2026-12-23 on a 4080 Super. Before v0.4.4: neo= for 1080p, and resolution= for the output. */
static const wchar_t *const resolution_names[] = {L"1600x900", L"1920x1080", L"2560x1440", L"3840x2160"};
static const wchar_t *const resolution_ids[] = {L"900", L"1080", L"1440", L"2160"};
static int resolution_index_of(const wchar_t *id) {
    for (int i = 0; i < (int)(sizeof(resolution_ids) / sizeof(resolution_ids[0])); ++i) if (!wcscmp(resolution_ids[i], id)) return i;
    return -1;
}
static const wchar_t *const display_names[] = {L"Same as the game", L"1920x1080 (Full HD)", L"2560x1440 (2K)", L"3840x2160 (4K)"};
static const wchar_t *const display_sizes[] = {NULL, L"1920x1080", L"2560x1440", L"3840x2160"};
static const wchar_t *const fps_names[] = {L"60 FPS", L"90 FPS", L"120 FPS", L"144 FPS", L"240 FPS", L"Unlimited"};
static const wchar_t *const fps_limits[] = {L"60", L"90", L"120", L"144", L"240", L"0"};
/* sacredfire.ini before 90 FPS stored the index into {60, 120, 144, 240, unlimited}; the limit
 * itself is saved now (fps_limit=), and an old fps_mode index is mapped onto the new list. */
static const int legacy_fps_index[] = {0, 2, 3, 4, 5};
static int fps_index_of(const wchar_t *limit) {
    for (int i = 0; i < (int)(sizeof(fps_limits) / sizeof(fps_limits[0])); ++i) if (!wcscmp(fps_limits[i], limit)) return i;
    return -1;
}
/* Immediate is the default on Windows: NVIDIA's Mailbox there paced the menu at twice the
 * display refresh (120 on a 60 Hz laptop panel, Omen 16 in discrete mode; Immediate 240). */
static const wchar_t *const present_names[] = {L"Mailbox (capped at 2x refresh on NVIDIA)", L"VSync (FIFO)", L"Immediate (uncapped, may tear)"};
static const wchar_t *const present_modes[] = {L"Mailbox", L"Fifo", L"Immediate"};
/* Upscaling at present (spatial, so it fits any game): FSR 1.0 when the window or screen is
 * larger than the game's output; RCAS sharpening with it (attenuation in stops: lower = sharper). */
/* v0.4.3 also offered "FSR 3.1" (2), which never started in this game: a saved 2 is FSR 1.0. */
static const wchar_t *const upscaler_names[] = {L"Off (bilinear)", L"AMD FSR 1.0"};
static const wchar_t *const sharpness_names[] = {L"Off", L"Low", L"Medium", L"High"};
static const wchar_t *const sharpness_attenuation[] = {L"2000", L"1000", L"500", L"200"};
#define COUNT(a) (int)(sizeof(a) / sizeof((a)[0]))
/* The PS4 system language (BB_LANGUAGE, the system parameter the game reads): NHL 19's text
 * languages (the 1.60 executable's table: ENG_US, FRE_FR, GER_DE, SWE_SE, FIN_FI, CZE_CZ, RUS_RU),
 * English as both US and UK. The first is the default; the id is saved (language=); an id saved for
 * another language (the UFC 3 list) reads as the default. */
static const wchar_t *const language_names[] = {
    L"English (US)", L"English (UK)", L"French", L"German", L"Swedish", L"Finnish", L"Czech", L"Russian"};
static const wchar_t *const language_ids[] = {L"1", L"18", L"2", L"4", L"13", L"12", L"23", L"8"};
static int language_index_of(const wchar_t *id) {
    for (int i = 0; i < COUNT(language_ids); ++i) if (!wcscmp(language_ids[i], id)) return i;
    return -1;
}
/* Variables the launcher sets for the game: their values from the environment the launcher was
 * started with (a value there wins over the window), captured once, because Play sets them in
 * this process and a second Play must not take the first one's values for the user's. */
static const wchar_t *const managed_env[] = {
    L"BB_FULLSCREEN", L"BB_VK_VALIDATION", L"BB_FRAME_STATS", L"BB_MENU_TRACE", L"BB_GAMEPAD", L"BB_NEO",
    L"BB_READBACKS", L"BB_READBACK_LINEAR", L"BB_GPU_WRITE_TWINS", L"BB_WRITE_WINDOW", L"BB_FLIP_RATE", L"BB_VBLANK_HZ",
    L"BB_Z16S8_AS_D16", L"BB_PREUPLOAD", L"BB_WRITE_STEP", L"BB_COPY_GPU_BUFFERS", L"BB_FPS_LIMIT", L"BB_PRESENT_MODE",
    L"BB_INTERNAL_WIDTH", L"BB_INTERNAL_HEIGHT", L"BB_WINDOW_SIZE", L"BB_USER_NAME", L"BB_SKIP_MOVIES", L"BB_SKIP_MOVIE_FILE", L"BB_FSR1", L"BB_RCAS", L"BB_RCAS_ATTENUATION",
    L"BB_LANGUAGE", L"BB_ONLINE_SERVER", L"BB_ONLINE_PROFILE", L"BB_FRAME_LOG", L"BB_READBACK_LOG", L"BB_PATCHES_DIR", L"BB_PATCHES_CONFIG",
    L"BB_SHADNET_ID", L"BB_SHADNET_PASSWORD", L"BB_DISPLAY", L"BB_COPY_BESIDE_GPU", L"BB_READ_STEP", L"BB_HONEST_LABELS", L"BB_VRAM_RELEASE", L"BB_WRITE_STEP_SITES",
    L"BB_RENDER", L"BB_DMEM_MB", L"BB_PRIVATE_SESSION", L"BB_WELCOME_TEXT", L"BB_WELCOME_BOX",
};
static wchar_t managed_value[sizeof(managed_env) / sizeof(managed_env[0])][1024];
static int managed_given[sizeof(managed_env) / sizeof(managed_env[0])];
static void managed_env_capture(void) {
    for (int i = 0; i < (int)(sizeof(managed_env) / sizeof(managed_env[0])); ++i) {
        const DWORD n = GetEnvironmentVariableW(managed_env[i], managed_value[i], 1024);
        managed_given[i] = n && n < 1024;
    }
}
/* The user's value if the launcher was started with one, else `value` (NULL: unset). */
static void game_env(const wchar_t *name, const wchar_t *value) {
    for (int i = 0; i < (int)(sizeof(managed_env) / sizeof(managed_env[0])); ++i)
        if (!wcscmp(managed_env[i], name)) { if (managed_given[i]) value = managed_value[i]; break; }
    SetEnvironmentVariableW(name, value);
}
/* The value the launcher was started with (a .bat, the system), or NULL. */
static const wchar_t *given_env(const wchar_t *name) {
    for (int i = 0; i < (int)(sizeof(managed_env) / sizeof(managed_env[0])); ++i)
        if (!wcscmp(managed_env[i], name)) return managed_given[i] ? managed_value[i] : NULL;
    return NULL;
}
static int clampi(int v, int n) { return v < 0 || v >= n ? 0 : v; }
/* Online play (online_mode= in sacredfire.ini; before it, a non-empty online_server= meant Join).
 * Overtime online: Puck Peak Overtime's servers, where this port plays the game's own Online Versus
 * with Overtime's shadPS4 players (BB_ONLINE_PROFILE=overtime; BB_OVERTIME_HOST names a test server). */
enum { ONLINE_OFFLINE, ONLINE_JOIN, ONLINE_HOST, ONLINE_OVERTIME };
static const wchar_t *const online_mode_names[] = {L"Offline", L"Join server", L"Host server", L"Overtime online"};
static const wchar_t *const online_mode_ids[] = {L"offline", L"join", L"host", L"overtime"};
#define OVERTIME_HOST L"ot.puckpeak.com"
#define OVERTIME_DISCORD L"https://gg.puckpeak.com"

static int exists(const wchar_t *path) { return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES; }
static void join(wchar_t *out_path, size_t n, const wchar_t *a, const wchar_t *b) {
    wchar_t joined[PATHW];
    _snwprintf(joined, PATHW, L"%ls\\%ls", a, b); joined[PATHW - 1] = 0;
    wcsncpy(out_path, joined, n - 1); out_path[n - 1] = 0;
}
static void ensure_directory(const wchar_t *path) {
    wchar_t buffer[PATHW];
    wcsncpy(buffer, path, PATHW - 1); buffer[PATHW - 1] = 0;
    for (wchar_t *p = buffer + 3; *p; ++p) if (*p == L'\\') { *p = 0; CreateDirectoryW(buffer, NULL); *p = L'\\'; }
    CreateDirectoryW(buffer, NULL);
}
static void trim(char *s) { size_t n = strlen(s); while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ')) s[--n] = 0; }
static void trimw(wchar_t *s) { size_t n = wcslen(s); while (n && (s[n - 1] == L'\n' || s[n - 1] == L'\r' || s[n - 1] == L' ')) s[--n] = 0; }
static const wchar_t *env_or(const wchar_t *name, const wchar_t *fallback) {
    static wchar_t values[8][1024]; static int next;
    wchar_t *value = values[next++ % 8];
    DWORD n = GetEnvironmentVariableW(name, value, 1024);
    return n && n < 1024 ? value : fallback;
}
/* The folder the logs go to: BB_LOG_DIR when set and not empty, else the window's "Log folder"
 * (settings.log_dir), else logs beside the launcher (NHL 19: easy to find and attach to a bug
 * report; open_log_file falls back to <data>\logs when that folder cannot be written, e.g. under
 * Program Files); made absolute. A mapped drive or a UNC share
 * (\\server\share) is fine as long as Windows can reach it. */
static void effective_log_dir(wchar_t *out_path) {
    wchar_t chosen[PATHW];
    const wchar_t *env = env_or(L"BB_LOG_DIR", NULL);
    if (env && env[0]) { wcsncpy(chosen, env, PATHW - 1); chosen[PATHW - 1] = 0; }
    else if (settings.log_dir[0]) { wcsncpy(chosen, settings.log_dir, PATHW - 1); chosen[PATHW - 1] = 0; }
    else join(chosen, PATHW, root, L"logs");
    if (!GetFullPathNameW(chosen, PATHW, out_path, NULL)) { wcsncpy(out_path, chosen, PATHW - 1); out_path[PATHW - 1] = 0; }
}
static void read_version(char *version, size_t n) {
    wchar_t path[PATHW]; join(path, PATHW, root, L"VERSION");
    snprintf(version, n, "unknown version");
    FILE *f = _wfopen(path, L"rb");
    if (f) { if (fgets(version, (int)n, f)) trim(version); fclose(f); }
}
static void read_game_version(char *version, size_t n) {
    snprintf(version, n, "unknown");
    FILE *f = _wfopen(game_exe, L"rb");
    if (!f) return;
    bb_read_game_version(f, version, n);
    fclose(f);
}
static void settings_path(wchar_t *out_path) { join(out_path, PATHW, data, L"sacredfire.ini"); }
/* The ShadNet password in sacredfire.ini: "dpapi:<hex>", encrypted for this Windows user; only this
 * user on this PC reads it back. Anything else reads as no password. */
static void password_encode(const wchar_t *password, wchar_t *out, size_t out_n) {
    static const wchar_t digits[] = L"0123456789abcdef";
    out[0] = 0;
    char utf8[512];
    const int n = password[0] ? WideCharToMultiByte(CP_UTF8, 0, password, -1, utf8, sizeof utf8, NULL, NULL) : 0;
    DATA_BLOB in = {(DWORD)(n > 1 ? n - 1 : 0), (BYTE *)utf8}, blob = {0};
    if (n > 1 && CryptProtectData(&in, L"ShadNet password", NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &blob)) {
        if (6 + (size_t)blob.cbData * 2 < out_n) {
            wcscpy(out, L"dpapi:");
            for (DWORD i = 0; i < blob.cbData; ++i) {
                out[6 + i * 2] = digits[blob.pbData[i] >> 4]; out[7 + i * 2] = digits[blob.pbData[i] & 15];
            }
            out[6 + blob.cbData * 2] = 0;
        }
        LocalFree(blob.pbData);
    }
    SecureZeroMemory(utf8, sizeof utf8);
}
static int hex_digit(wchar_t c) { return c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : -1; }
static void password_decode(const wchar_t *text, wchar_t *out, size_t out_n) {
    out[0] = 0;
    if (wcsncmp(text, L"dpapi:", 6)) return;
    text += 6;
    const size_t len = wcslen(text);
    BYTE bytes[2048];
    if (!len || len % 2 || len / 2 > sizeof bytes) return;
    for (size_t i = 0; i < len / 2; ++i) {
        const int hi = hex_digit(text[i * 2]), lo = hex_digit(text[i * 2 + 1]);
        if (hi < 0 || lo < 0) return;
        bytes[i] = (BYTE)(hi << 4 | lo);
    }
    DATA_BLOB in = {(DWORD)(len / 2), bytes}, plain = {0};
    if (!CryptUnprotectData(&in, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &plain)) return;
    const int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)plain.pbData, (int)plain.cbData, out, (int)out_n - 1);
    out[n > 0 ? n : 0] = 0;
    SecureZeroMemory(plain.pbData, plain.cbData);
    LocalFree(plain.pbData);
}
static void settings_load(void) {
    wchar_t path[PATHW]; settings_path(path);
    FILE *f = _wfopen(path, L"r, ccs=UTF-8");
    if (!f) return;
    wchar_t line[PATHW];
    int mode_saved = 0, render_saved = 0;
    while (fgetws(line, PATHW, f)) {
        trimw(line);
        wchar_t *eq = wcschr(line, L'=');
        if (!eq) continue;
        *eq = 0; const wchar_t *value = eq + 1;
        if (!wcscmp(line, L"game")) wcsncpy(settings.game, value, PATHW - 1);
        else if (!wcscmp(line, L"update")) wcsncpy(settings.update, value, PATHW - 1);
        else if (!wcscmp(line, L"gamepad")) wcsncpy(settings.gamepad, value, 127);
        else if (!wcscmp(line, L"monitor")) settings.monitor = _wtoi(value) > 0 ? _wtoi(value) : 0;
        else if (!wcscmp(line, L"monitor_name")) wcsncpy(settings.monitor_name, value, 127);
        else if (!wcscmp(line, L"player")) wcsncpy(settings.player, value, 16);
        else if (!wcscmp(line, L"online_server")) wcsncpy(settings.join_address, value, 255); /* Join's address */
        else if (!wcscmp(line, L"host_address")) wcsncpy(settings.host_address, value, 63);
        else if (!wcscmp(line, L"welcome_text")) wcsncpy(settings.welcome_text, value, COUNT(settings.welcome_text) - 1);
        else if (!wcscmp(line, L"welcome_box")) wcsncpy(settings.welcome_box, value, COUNT(settings.welcome_box) - 1);
        else if (!wcscmp(line, L"shadnet_id")) wcsncpy(settings.shadnet_id, value, 16);
        else if (!wcscmp(line, L"shadnet_password")) password_decode(value, settings.shadnet_password, COUNT(settings.shadnet_password));
        else if (!wcscmp(line, L"online_mode")) {
            for (int i = 0; i < COUNT(online_mode_ids); ++i) if (!wcscmp(online_mode_ids[i], value)) { settings.online_mode = i; mode_saved = 1; }
        }
        else if (!wcscmp(line, L"neo")) { if (!render_saved) settings.resolution = _wtoi(value) ? 1 : 0; } /* before render= */
        else if (!wcscmp(line, L"render")) { const int i = resolution_index_of(value); if (i >= 0) { settings.resolution = i; render_saved = 1; } }
        else if (!wcscmp(line, L"fullscreen")) settings.fullscreen = _wtoi(value);
        else if (!wcscmp(line, L"clear_cache")) settings.clear_cache = _wtoi(value);
        else if (!wcscmp(line, L"validation")) settings.validation = _wtoi(value);
        else if (!wcscmp(line, L"frame_stats")) settings.frame_stats = _wtoi(value);
        else if (!wcscmp(line, L"menu_trace")) settings.menu_trace = _wtoi(value);
        else if (!wcscmp(line, L"fps_mode")) settings.fps_mode = legacy_fps_index[clampi(_wtoi(value), 5)];
        else if (!wcscmp(line, L"fps_limit")) { const int i = fps_index_of(value); if (i >= 0) settings.fps_mode = i; }
        else if (!wcscmp(line, L"present_mode")) settings.present_mode = clampi(_wtoi(value), COUNT(present_names));
        else if (!wcscmp(line, L"upscaler")) settings.upscaler = _wtoi(value) == 2 ? 1 : clampi(_wtoi(value), COUNT(upscaler_names));
        else if (!wcscmp(line, L"sharpness")) settings.sharpness = clampi(_wtoi(value), COUNT(sharpness_names));
        else if (!wcscmp(line, L"skip_movies")) settings.skip_movies = _wtoi(value);
        else if (!wcscmp(line, L"log_dir")) wcsncpy(settings.log_dir, value, PATHW - 1);
        else if (!wcscmp(line, L"update_check")) settings.update_never = !_wtoi(value);
        else if (!wcscmp(line, L"dark")) settings.dark = _wtoi(value) != 0;
        else if (!wcscmp(line, L"display")) settings.display = clampi(_wtoi(value), COUNT(display_names));
        else if (!wcscmp(line, L"language")) { const int i = language_index_of(value); if (i >= 0) settings.language = i; }
    }
    fclose(f);
    /* A sacredfire.ini of the launcher with one "Online server" field: an address there was Join. */
    if (!mode_saved) settings.online_mode = settings.join_address[0] ? ONLINE_JOIN : ONLINE_OFFLINE;
}
static void settings_save(void) {
    wchar_t path[PATHW]; settings_path(path);
    FILE *f = _wfopen(path, L"w, ccs=UTF-8");
    if (!f) return;
    fwprintf(f, L"player=%ls\nonline_mode=%ls\nonline_server=%ls\nhost_address=%ls\n", settings.player,
             online_mode_ids[settings.online_mode], settings.join_address, settings.host_address);
    fwprintf(f, L"welcome_text=%ls\nwelcome_box=%ls\n", settings.welcome_text, settings.welcome_box);
    wchar_t password[1024]; password_encode(settings.shadnet_password, password, COUNT(password));
    fwprintf(f, L"shadnet_id=%ls\nshadnet_password=%ls\n", settings.shadnet_id, password);
    fwprintf(f, L"update=%ls\nupdate_check=%d\ndark=%d\n", settings.update, !settings.update_never, settings.dark);
    fwprintf(f, L"monitor=%d\nmonitor_name=%ls\n", settings.monitor, settings.monitor_name);
    fwprintf(f, L"game=%ls\ngamepad=%ls\nfullscreen=%d\nclear_cache=%d\nvalidation=%d\nframe_stats=%d\nmenu_trace=%d\n"
                L"render=%ls\nfps_limit=%ls\npresent_mode=%d\nupscaler=%d\nsharpness=%d\ndisplay=%d\nskip_movies=%d\nlanguage=%ls\nlog_dir=%ls\n",
             settings.game, settings.gamepad, settings.fullscreen, settings.clear_cache, settings.validation,
             settings.frame_stats, settings.menu_trace, resolution_ids[settings.resolution], fps_limits[settings.fps_mode], settings.present_mode,
             settings.upscaler, settings.sharpness, settings.display, settings.skip_movies, language_ids[settings.language], settings.log_dir);
    fclose(f);
}
/* bbport.ini: "key=value" lines (UTF-8), shared with the in-game menu. */
static void config_path(wchar_t *out_path) {
    const wchar_t *c = env_or(L"BB_CONFIG", NULL);
    if (c) { wcsncpy(out_path, c, PATHW - 1); out_path[PATHW - 1] = 0; } else join(out_path, PATHW, data, L"bbport.ini");
}
static const char *ini_value(const char *key) {
    static char value[512]; wchar_t path[PATHW]; config_path(path);
    FILE *f = _wfopen(path, L"rb");
    if (!f) return NULL;
    char line[1024]; size_t k = strlen(key); const char *result = NULL;
    while (fgets(line, sizeof(line), f)) {
        trim(line);
        if (!strncmp(line, key, k) && line[k] == '=') { snprintf(value, sizeof(value), "%s", line + k + 1); result = value; break; }
    }
    fclose(f);
    return result;
}
/* Replaces the key's line, or appends it; the file is rewritten whole and swapped in as the
 * in-game menu does. */
static void ini_set(const char *key, const char *value) {
    wchar_t path[PATHW], temp[PATHW]; config_path(path);
    _snwprintf(temp, PATHW, L"%ls.tmp", path); temp[PATHW - 1] = 0;
    FILE *in = _wfopen(path, L"rb"), *out = _wfopen(temp, L"wb");
    if (!out) { if (in) fclose(in); return; }
    int written = 0; char line[1024]; size_t k = strlen(key);
    if (in) {
        while (fgets(line, sizeof(line), in)) {
            char copy[1024]; snprintf(copy, sizeof(copy), "%s", line); trim(copy);
            if (!strncmp(copy, key, k) && copy[k] == '=') { if (!written) fprintf(out, "%s=%s\n", key, value); written = 1; }
            else fputs(line, out);
        }
        fclose(in);
    } else fputs("# bbport settings (in-game menu: Insert / hold L3+R3)\n", out);
    if (!written) fprintf(out, "%s=%s\n", key, value);
    fclose(out);
    MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
static void patches_load(void) {
    const char *fps = ini_value("show_fps");
    settings.show_fps = !fps || !strcmp(fps, "1"); /* on until the menu or the launcher turns it off */
}

/* ---- the log: window, file, console ---- */
static HWND main_window, log_edit;
static FILE *log_file;
static HANDLE console_out;
#define WM_APP_LOG (WM_APP + 1)   /* lParam: a heap wchar_t* line for the log control */
#define WM_APP_DONE (WM_APP + 2)  /* wParam: the game's exit code */
static void log_write(const char *text, size_t n) {
    if (console_out && console_out != INVALID_HANDLE_VALUE) { DWORD written; WriteFile(console_out, text, (DWORD)n, &written, NULL); }
    if (log_file) { fwrite(text, 1, n, log_file); fflush(log_file); }
    if (main_window) {
        int wn = MultiByteToWideChar(CP_UTF8, 0, text, (int)n, NULL, 0);
        wchar_t *w = malloc(((size_t)wn + 1) * sizeof(wchar_t));
        if (w) {
            MultiByteToWideChar(CP_UTF8, 0, text, (int)n, w, wn); w[wn] = 0;
            if (!PostMessageW(main_window, WM_APP_LOG, 0, (LPARAM)w)) free(w);
        }
    }
}
static void logf(const char *format, ...) {
    char text[4096]; va_list args; va_start(args, format);
    int n = vsnprintf(text, sizeof(text), format, args); va_end(args);
    if (n > 0) log_write(text, (size_t)n < sizeof(text) ? (size_t)n : sizeof(text) - 1);
}
static void logw(const wchar_t *format, ...) {
    wchar_t text[4096]; va_list args; va_start(args, format);
    _vsnwprintf(text, 4096, format, args); va_end(args); text[4095] = 0;
    char utf8[16384]; int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof(utf8), NULL, NULL);
    if (n > 1) log_write(utf8, (size_t)n - 1);
}
/* Fatal before the game starts: the message in the log and a box (unless BB_NO_DIALOGS). */
static void fail(const wchar_t *message) {
    logw(L"%ls\n", message);
    if (!GetEnvironmentVariableW(L"BB_NO_DIALOGS", NULL, 0)) MessageBoxW(main_window, message, L"SacredFire", MB_OK | MB_ICONERROR);
}

/* ---- running programs ---- */
static void log_versions(const char *file_version) {
    char game_version[256]; read_game_version(game_version, sizeof(game_version));
    logf("Version: launcher %s, VERSION file %s, game %s (Windows)\n",
         BB_BUILD_VERSION, file_version, game_version);
    if (!bb_versions_match(BB_BUILD_VERSION, file_version) || !bb_versions_match(BB_BUILD_VERSION, game_version))
        logf("%s\n", BB_VERSION_WARNING);
}
static HANDLE game_process; /* the running game (Stop) */
static volatile LONG stop_requested;
static int server_failed(void);
/* Quotes one argument the way CommandLineToArgvW undoes it. */
static void append_argument(wchar_t *line, size_t n, const wchar_t *argument) {
    size_t at = wcslen(line);
    if (at && at < n - 1) line[at++] = L' ';
    if (at < n - 1) line[at++] = L'"';
    size_t backslashes = 0;
    for (const wchar_t *p = argument; *p && at < n - 8; ++p) {
        if (*p == L'\\') { ++backslashes; line[at++] = *p; continue; }
        if (*p == L'"') { for (size_t i = 0; i <= backslashes && at < n - 8; ++i) line[at++] = L'\\'; }
        backslashes = 0;
        line[at++] = *p;
    }
    for (size_t i = 0; i < backslashes && at < n - 3; ++i) line[at++] = L'\\';
    line[at++] = L'"'; line[at] = 0;
}
/* Runs a command line and waits; its output goes to the log, or into `captured` (then at most
 * `wait_ms`). Returns the exit code, 127 when it cannot start. */
/* is_game: 1 the game (Stop ends it, game_process), 0 a step of Play (Stop ends it too), 2 a helper of
 * the window that Stop leaves alone (the update check). */
static DWORD run(wchar_t *line, char *captured, size_t capture_size, int is_game, DWORD wait_ms) {
    if (is_game != 2 && stop_requested) return 130;
    SECURITY_ATTRIBUTES inheritable = {.nLength = sizeof(inheritable), .bInheritHandle = TRUE};
    HANDLE read_end = NULL, write_end = NULL;
    if (!CreatePipe(&read_end, &write_end, &inheritable, 0)) { fail(L"CreatePipe failed"); return 127; }
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup = {.cb = sizeof(startup), .dwFlags = STARTF_USESTDHANDLES, .hStdOutput = write_end, .hStdError = write_end};
    PROCESS_INFORMATION process;
    if (!captured) logw(L"> %ls\n", line);
    if (!CreateProcessW(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, root, &startup, &process)) {
        logw(L"cannot start %ls (error %lu)\n", line, GetLastError());
        CloseHandle(read_end); CloseHandle(write_end);
        return 127;
    }
    CloseHandle(process.hThread);
    CloseHandle(write_end);
    if (is_game == 1) game_process = process.hProcess;
    size_t total = 0; DWORD got; char chunk[16384];
    for (;;) {
        if ((is_game != 2 && stop_requested) || (is_game == 1 && server_failed())) TerminateProcess(process.hProcess, 1);
        if (is_game == 1) {
            DWORD available = 0;
            if (!PeekNamedPipe(read_end, NULL, 0, NULL, &available, NULL)) break;
            if (!available) {
                if (WaitForSingleObject(process.hProcess, 100) == WAIT_OBJECT_0) break;
                continue;
            }
        }
        if (captured) {
            if (total + 1 >= capture_size || !ReadFile(read_end, captured + total, (DWORD)(capture_size - 1 - total), &got, NULL) || !got) break;
            total += got;
        } else {
            if (!ReadFile(read_end, chunk, sizeof(chunk), &got, NULL) || !got) break;
            log_write(chunk, got);
        }
    }
    if (captured) captured[total] = 0;
    CloseHandle(read_end);
    if (WaitForSingleObject(process.hProcess, wait_ms) == WAIT_TIMEOUT) TerminateProcess(process.hProcess, 1);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    if (is_game == 1) game_process = NULL;
    /* Windows could not load the program itself (its DLLs in bin\): say why in the log. */
    if (code == 0xC0000022u || code == 0xC0000135u || code == 0xC000007Bu || code == 0xC0000142u) {
        logw(L"%ls could not start: Windows error 0x%08lX (%ls).\n", line, code,
             code == 0xC0000022u ? L"access denied" : code == 0xC0000135u ? L"a DLL is missing" :
             code == 0xC000007Bu ? L"a DLL is not 64-bit" : L"a DLL failed to initialize");
        logw(L"  Usually: an antivirus blocked or quarantined a file in bin\\ (Windows Security > Protection\n"
             L"  history: allow it), the folder is synced by OneDrive (extract to e.g. C:\\Games\\UFC3Native),\n"
             L"  or the zip was extracted without being unblocked (zip > Properties > Unblock, extract again).\n");
    }
    CloseHandle(process.hProcess);
    return code;
}
/* python -E -s <script> args...: the bundled standard library and the script's folder only. */
static DWORD script(const wchar_t *folder, const wchar_t *name, const wchar_t *const *arguments, int count, char *captured, size_t capture_size) {
    static wchar_t line[32768];
    wchar_t path[PATHW];
    line[0] = 0;
    append_argument(line, 32768, python); append_argument(line, 32768, L"-E"); append_argument(line, 32768, L"-s");
    join(path, PATHW, root, folder); join(path, PATHW, path, name);
    append_argument(line, 32768, path);
    for (int i = 0; i < count; ++i) append_argument(line, 32768, arguments[i]);
    if (captured) logw(L"> %ls\n", line);
    return run(line, captured, capture_size, 0, INFINITE);
}

/* ---- Host server: tools\nhl19_server.py with the bundled Python, for one game session ----
 * Play in Host mode, after the preparation: the ports must be free (one in use is reported, never
 * taken over or closed: another launcher hosting, a running nhl19_server.py); the server starts with
 * --bind 0.0.0.0, its output in <data>\logs\server-<time>.log; every listener has to answer on the
 * chosen address before the game starts, with BB_ONLINE_SERVER = that address, not loopback (the
 * runtime announces to the peer the interface that routes to the server: runtime_net.c
 * local_address). The server ends with the game (its exit, Stop, the window closed, a failed
 * start); it is in a job object that Windows kills with the launcher if the launcher is killed. */
static unsigned short host_tcp_ports[] = {42230, 40443, 40080, 10041, 10744, 17502}; /* nhl19_server.py --ports default */
static unsigned short host_coordinator_port = 10745;                               /* nhl19_server.py QoS coordinator */
static unsigned short host_udp_port = 17502;                                       /* ufc3_server.py QOS_PORT */
static DWORD host_start_timeout_ms = 30000; /* a first start can be slow (an antivirus scanning python\) */
static HANDLE server_job, server_process;    /* the play thread owns them; Stop and closing only kill */
static CRITICAL_SECTION server_lock;
static wchar_t server_log[PATHW];


/* ws2_32 and iphlpapi, loaded once in wWinMain (net_load). */
static int net_available;
static int (WSAAPI *p_WSAStartup)(WORD, LPWSADATA);
static int (WSAAPI *p_WSAGetLastError)(void);
static SOCKET (WSAAPI *p_socket)(int, int, int);
static int (WSAAPI *p_bind)(SOCKET, const struct sockaddr *, int);
static int (WSAAPI *p_connect)(SOCKET, const struct sockaddr *, int);
static int (WSAAPI *p_closesocket)(SOCKET);
static int (WSAAPI *p_ioctlsocket)(SOCKET, long, u_long *);
static int (WSAAPI *p_select)(int, fd_set *, fd_set *, fd_set *, const struct timeval *);
static int (WSAAPI *p_setsockopt)(SOCKET, int, int, const char *, int);
static int (WSAAPI *p_sendto)(SOCKET, const char *, int, int, const struct sockaddr *, int);
static int (WSAAPI *p_recvfrom)(SOCKET, char *, int, int, struct sockaddr *, int *);
static ULONG (WINAPI *p_GetAdaptersAddresses)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG);
#define NET_LOAD(module, name) do { FARPROC f = GetProcAddress(module, #name); if (!f) return; memcpy(&p_##name, &f, sizeof f); } while (0)
static void net_load(void) {
    InitializeCriticalSection(&server_lock);
    HMODULE iphlp = LoadLibraryW(L"iphlpapi.dll");
    if (iphlp) { FARPROC f = GetProcAddress(iphlp, "GetAdaptersAddresses"); if (f) memcpy(&p_GetAdaptersAddresses, &f, sizeof f); }
    HMODULE ws2 = LoadLibraryW(L"ws2_32.dll");
    if (!ws2) return;
    NET_LOAD(ws2, WSAStartup); NET_LOAD(ws2, WSAGetLastError); NET_LOAD(ws2, socket); NET_LOAD(ws2, bind); NET_LOAD(ws2, connect);
    NET_LOAD(ws2, closesocket); NET_LOAD(ws2, ioctlsocket); NET_LOAD(ws2, select); NET_LOAD(ws2, setsockopt);
    NET_LOAD(ws2, sendto); NET_LOAD(ws2, recvfrom);
    WSADATA wsa;
    net_available = p_WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
}
/* IPv4 addresses are kept in host order (a.b.c.d = a << 24 | ...). */
static void make_sockaddr(struct sockaddr_in *a, uint32_t ip, unsigned short port) {
    memset(a, 0, sizeof(*a));
    a->sin_family = AF_INET;
    a->sin_port = (unsigned short)((port >> 8) | (port << 8));
    unsigned char *b = (unsigned char *)&a->sin_addr;
    b[0] = (unsigned char)(ip >> 24); b[1] = (unsigned char)(ip >> 16); b[2] = (unsigned char)(ip >> 8); b[3] = (unsigned char)ip;
}
static void ip_text(uint32_t ip, wchar_t *out, size_t n) {
    _snwprintf(out, n, L"%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255); out[n - 1] = 0;
}
/* Dotted IPv4 only (a, b, c, d in 0..255); 0 when it is not one. */
static int parse_ipv4(const wchar_t *text, uint32_t *ip) {
    uint32_t value = 0; int parts = 0;
    for (const wchar_t *p = text;; ++p) {
        if (!iswdigit(*p)) return 0;
        unsigned part = 0; int digits = 0;
        while (iswdigit(*p)) { part = part * 10 + (unsigned)(*p++ - L'0'); if (++digits > 3) return 0; }
        if (part > 255) return 0;
        value = value << 8 | part;
        if (++parts == 4) { if (*p) return 0; *ip = value; return 1; }
        if (*p != L'.') return 0;
    }
}
static int ip_private(uint32_t ip) { return (ip >> 24) == 10 || (ip >> 20) == 0xac1 || (ip >> 16) == 0xc0a8; }
static int ip_cgnat(uint32_t ip) { return (ip >> 22) == (100u << 2 | 1); } /* 100.64.0.0/10: Tailscale */
/* The first word of a field ("192.168.1.20  (LAN: Wi-Fi)" -> "192.168.1.20"). */
static void address_token(const wchar_t *text, wchar_t *out, size_t n) {
    while (*text == L' ' || *text == L'\t') ++text;
    size_t k = 0;
    while (text[k] && text[k] != L' ' && text[k] != L'\t' && text[k] != L'(' && k < n - 1) { out[k] = text[k]; ++k; }
    out[k] = 0;
}

/* This PC's IPv4 addresses (adapters that are up), best first: LAN, VPN, public, virtual. */
typedef struct { uint32_t ip; int rank; wchar_t text[16], label[192]; } LocalAddress;
static LocalAddress local_addresses[32];
static int local_address_count;
static const wchar_t *const rank_names[] = {L"LAN", L"VPN", L"public", L"virtual adapter"};
static int name_has(const wchar_t *name, const wchar_t *part) { return StrStrIW(name, part) != NULL; }
static void local_addresses_refresh(void) {
    local_address_count = 0;
    if (!p_GetAdaptersAddresses) return;
    ULONG size = 32768;
    IP_ADAPTER_ADDRESSES *list = NULL;
    for (int attempt = 0; attempt < 3; ++attempt) {
        free(list); list = malloc(size);
        if (!list) return;
        const ULONG r = p_GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL, list, &size);
        if (r == ERROR_SUCCESS) break;
        if (r != ERROR_BUFFER_OVERFLOW || attempt == 2) { free(list); return; }
    }
    for (IP_ADAPTER_ADDRESSES *a = list; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        const wchar_t *name = a->FriendlyName ? a->FriendlyName : L"?";
        for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u && local_address_count < COUNT(local_addresses); u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const unsigned char *b = (const unsigned char *)&((struct sockaddr_in *)u->Address.lpSockaddr)->sin_addr;
            const uint32_t ip = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
            if ((ip >> 24) == 127 || (ip >> 16) == 0xa9fe || !ip) continue; /* loopback, link-local (no DHCP) */
            int rank = ip_private(ip) ? 0 : ip_cgnat(ip) ? 1 : 2;
            if (name_has(name, L"Tailscale") || name_has(name, L"ZeroTier") || name_has(name, L"Hamachi") || name_has(name, L"Radmin") ||
                name_has(name, L"WireGuard") || name_has(name, L"NetBird")) rank = 1;
            else if (name_has(name, L"vEthernet") || name_has(name, L"VirtualBox") || name_has(name, L"VMware") || name_has(name, L"Hyper-V") ||
                     name_has(name, L"WSL") || name_has(name, L"Bluetooth")) rank = 3;
            int at = local_address_count++;
            while (at > 0 && local_addresses[at - 1].rank > rank) { local_addresses[at] = local_addresses[at - 1]; --at; }
            LocalAddress *l = &local_addresses[at];
            l->ip = ip; l->rank = rank;
            ip_text(ip, l->text, 16);
            _snwprintf(l->label, 192, L"%ls  (%ls: %ls)", l->text, rank_names[rank], name); l->label[191] = 0;
        }
    }
    free(list);
}
/* The Host address: an IPv4 address of this PC that the friend can reach. 0 and a message to
 * show when it is not usable; a public address is allowed (a note goes to the log). */
static int host_address_check(const wchar_t *text, uint32_t *ip, wchar_t *message, size_t n) {
    static const wchar_t pick[] = L"Pick this PC's LAN address (often 192.168.x.x) or, to play outside your home network, "
                                  L"its VPN address (Tailscale 100.x.x.x, ZeroTier) from the list; Rescan updates it.";
    if (!text[0]) { _snwprintf(message, n, L"Host server: no address for your friend. %ls", pick); message[n - 1] = 0; return 0; }
    if (!parse_ipv4(text, ip)) { _snwprintf(message, n, L"Host server: \"%ls\" is not an IPv4 address (like 192.168.1.20). %ls", text, pick); message[n - 1] = 0; return 0; }
    if ((*ip >> 24) == 127) {
        _snwprintf(message, n, L"Host server: %ls is this PC only (loopback): your friend cannot reach it. %ls", text, pick); message[n - 1] = 0; return 0;
    }
    if (!*ip || (*ip >> 28) >= 14 || (*ip >> 16) == 0xa9fe) {
        _snwprintf(message, n, L"Host server: %ls cannot be used by your friend (%ls). %ls", text,
                   (*ip >> 16) == 0xa9fe ? L"a link-local address: the network gave this PC no address" : L"not a PC's address", pick);
        message[n - 1] = 0; return 0;
    }
    local_addresses_refresh();
    int found = !p_GetAdaptersAddresses; /* no list on this system: the start checks it */
    for (int i = 0; i < local_address_count; ++i) found |= local_addresses[i].ip == *ip;
    if (!found) {
        _snwprintf(message, n, L"Host server: %ls is not an address of this PC now (is the network or the VPN connected?). %ls", text, pick);
        message[n - 1] = 0; return 0;
    }
    if (!ip_private(*ip) && !ip_cgnat(*ip))
        logw(L"Host server: %ls is not a LAN or Tailscale address; your friend reaches it only if this network routes it to this PC "
             L"(the launcher opens no router ports).\n", text);
    return 1;
}
/* A port someone else holds (bind fails: in use, or reserved by Windows / Hyper-V). */
static int port_taken(int type, unsigned short port) {
    SOCKET s = p_socket(AF_INET, type, type == SOCK_STREAM ? IPPROTO_TCP : IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    struct sockaddr_in a; make_sockaddr(&a, 0, port);
    int taken = 0;
    if (p_bind(s, (struct sockaddr *)&a, sizeof(a)) != 0) { const int e = p_WSAGetLastError(); taken = e == WSAEADDRINUSE || e == WSAEACCES; }
    p_closesocket(s);
    return taken;
}
/* A TCP connection to ip:port within 300 ms. */
static int tcp_answers(uint32_t ip, unsigned short port) {
    SOCKET s = p_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return 0;
    u_long nonblocking = 1; p_ioctlsocket(s, FIONBIO, &nonblocking);
    struct sockaddr_in a; make_sockaddr(&a, ip, port);
    int ok = p_connect(s, (struct sockaddr *)&a, sizeof(a)) == 0;
    if (!ok && p_WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set writable = {.fd_count = 1, .fd_array = {s}}, failed = {.fd_count = 1, .fd_array = {s}};
        const struct timeval wait = {0, 300000};
        ok = p_select(0, NULL, &writable, &failed, &wait) > 0 && writable.fd_count == 1 && failed.fd_count == 0;
    }
    p_closesocket(s);
    return ok;
}
/* The QoS ping site echoes a datagram back. */
static int udp_echoes(uint32_t ip, unsigned short port) {
    SOCKET s = p_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return 0;
    const DWORD timeout = 300; p_setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&timeout, sizeof(timeout));
    struct sockaddr_in a; make_sockaddr(&a, ip, port);
    static const char probe[] = "UFC3.exe host check";
    char reply[64];
    const int ok = p_sendto(s, probe, sizeof(probe) - 1, 0, (struct sockaddr *)&a, sizeof(a)) > 0 && p_recvfrom(s, reply, sizeof(reply), 0, NULL, NULL) > 0;
    p_closesocket(s);
    return ok;
}
/* The end of the server's log, into the launcher's log. */
static void server_log_tail(void) {
    FILE *f = _wfopen(server_log, L"rb");
    if (!f) return;
    static char tail[4096]; fseek(f, 0, SEEK_END);
    const long size = ftell(f), from = size > (long)sizeof(tail) - 1 ? size - (long)sizeof(tail) + 1 : 0;
    fseek(f, from, SEEK_SET);
    const size_t n = fread(tail, 1, sizeof(tail) - 1, f); tail[n] = 0; fclose(f);
    logw(L"--- the host server's log (%ls) ---\n", server_log); logf("%s%s", tail, n && tail[n - 1] == '\n' ? "" : "\n"); logw(L"---\n");
}
/* Ends the server's process tree (any thread; the handles stay with the play thread). */
static void server_kill(void) {
    EnterCriticalSection(&server_lock);
    if (server_job) TerminateJobObject(server_job, 1); else if (server_process) TerminateProcess(server_process, 1);
    LeaveCriticalSection(&server_lock);
}
/* The play thread: ends it if it runs, says how it ended, closes the handles. */
static void server_stop(const wchar_t *why) {
    if (!server_process) return;
    DWORD code = 0;
    const int was_running = WaitForSingleObject(server_process, 0) == WAIT_TIMEOUT;
    server_kill();
    WaitForSingleObject(server_process, 5000);
    GetExitCodeProcess(server_process, &code);
    if (was_running) logw(L"Host server: stopped (%ls); its log: %ls\n", why, server_log);
    else { logw(L"Host server: it had already ended (exit code %lu) before %ls.\n", code, why); server_log_tail(); }
    EnterCriticalSection(&server_lock);
    CloseHandle(server_process); server_process = NULL;
    if (server_job) { CloseHandle(server_job); server_job = NULL; }
    LeaveCriticalSection(&server_lock);
}
static int server_failed(void) {
    if (!server_process || WaitForSingleObject(server_process, 0) != WAIT_OBJECT_0) return 0;
    server_log_tail();
    server_stop(L"an unexpected server exit");
    fail(L"The hosted server stopped unexpectedly. This online session will close; see the server log.");
    return 1;
}
/* Starts the server and waits until it answers on `ip`. 0: ready; 1: failed (said); 2: Stop. */
static int server_start(uint32_t ip) {
    wchar_t address[16], script_path[PATHW], message[1024];
    ip_text(ip, address, 16);
    join(script_path, PATHW, root, L"tools\\nhl19_server.py");
    if (!exists(script_path)) { fail(L"tools\\nhl19_server.py is missing next to the launcher: the package is incomplete."); return 1; }
    if (!net_available) { fail(L"Host server: Windows networking (ws2_32.dll) is not available."); return 1; }
    /* Ports already held: not ours to take over or close. */
    wchar_t taken[256] = L""; size_t at = 0;
    for (int i = 0; i < COUNT(host_tcp_ports); ++i)
        if (port_taken(SOCK_STREAM, host_tcp_ports[i])) at += (size_t)_snwprintf(taken + at, 256 - at, L"%ls%u/TCP", at ? L", " : L"", host_tcp_ports[i]);
    if (port_taken(SOCK_STREAM, host_coordinator_port)) at += (size_t)_snwprintf(taken + at, 256 - at, L"%ls%u/TCP", at ? L", " : L"", host_coordinator_port);
    if (port_taken(SOCK_DGRAM, host_udp_port)) at += (size_t)_snwprintf(taken + at, 256 - at, L"%ls%u/UDP", at ? L", " : L"", host_udp_port);
    if (at) {
        _snwprintf(message, 1024, L"Host server: port %ls already in use on this PC, so the server cannot start. Another NHL 19 server "
                                  L"is probably running (another launcher hosting, or nhl19_server.py in a terminal): close it, or pick Join server "
                                  L"and type its address. (A port reserved by Windows shows in: netsh int ipv4 show excludedportrange tcp)", taken);
        message[1023] = 0; fail(message); return 1;
    }
    /* <data>\logs\server-<time>.log: the server's output (also kept after a failure). */
    wchar_t logs[PATHW]; effective_log_dir(logs); ensure_directory(logs);
    SYSTEMTIME now; GetLocalTime(&now);
    _snwprintf(server_log, PATHW, L"%ls\\server-%04u%02u%02u_%02u%02u%02u.log", logs, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    server_log[PATHW - 1] = 0;
    SECURITY_ATTRIBUTES inheritable = {.nLength = sizeof(inheritable), .bInheritHandle = TRUE};
    HANDLE log = CreateFileW(server_log, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (log == INVALID_HANDLE_VALUE) { _snwprintf(message, 1024, L"Host server: cannot write %ls", server_log); message[1023] = 0; fail(message); return 1; }
    /* python -E -s -u -X utf8 tools\nhl19_server.py --bind 0.0.0.0 --ports ...: one argument each, no shell. */
    static wchar_t line[32768]; wchar_t ports[128] = L"";
    for (int i = 0, k = 0; i < COUNT(host_tcp_ports); ++i) k += _snwprintf(ports + k, 128 - k, L"%ls%u", i ? L"," : L"", host_tcp_ports[i]);
    line[0] = 0;
    append_argument(line, 32768, python);
    const wchar_t *const options[] = {L"-E", L"-s", L"-u", L"-X", L"utf8"};
    for (int i = 0; i < COUNT(options); ++i) append_argument(line, 32768, options[i]);
    append_argument(line, 32768, script_path);
    append_argument(line, 32768, L"--bind"); append_argument(line, 32768, L"0.0.0.0");
    append_argument(line, 32768, L"--ports"); append_argument(line, 32768, ports);
    {
        char header[PATHW * 3 + 64]; char utf8[PATHW * 3];
        WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), NULL, NULL);
        DWORD written; const int n = snprintf(header, sizeof(header), "NHL 19 launcher host server for %ls: %s\r\n", address, utf8);
        if (n > 0) WriteFile(log, header, (DWORD)strlen(header), &written, NULL);
    }
    logw(L"Host server: starting (log: %ls)\n> %ls\n", server_log, line);
    /* The job: the server dies with the launcher, even when the launcher is killed. */
    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) { CloseHandle(job); job = NULL; }
    }
    /* The host's welcome words, in the environment: nhl19_server.py reads them there. */
    game_env(L"BB_WELCOME_TEXT", settings.welcome_text[0] ? settings.welcome_text : NULL);
    game_env(L"BB_WELCOME_BOX", settings.welcome_box[0] ? settings.welcome_box : NULL);
    /* The child inherits the log handle only (not the console, not other pipes). */
    STARTUPINFOEXW startup = {.StartupInfo = {.cb = sizeof(startup), .dwFlags = STARTF_USESTDHANDLES, .hStdOutput = log, .hStdError = log}};
    SIZE_T list_size = 0; InitializeProcThreadAttributeList(NULL, 1, 0, &list_size);
    LPPROC_THREAD_ATTRIBUTE_LIST list = list_size ? malloc(list_size) : NULL;
    if (list && (!InitializeProcThreadAttributeList(list, 1, 0, &list_size) ||
                 !UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &log, sizeof(log), NULL, NULL))) { free(list); list = NULL; }
    startup.lpAttributeList = list;
    if (!list) startup.StartupInfo.cb = sizeof(STARTUPINFOW);
    PROCESS_INFORMATION process;
    const BOOL started = CreateProcessW(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | (list ? EXTENDED_STARTUPINFO_PRESENT : 0),
                                        NULL, data, &startup.StartupInfo, &process);
    const DWORD start_error = GetLastError();
    if (list) { DeleteProcThreadAttributeList(list); free(list); }
    CloseHandle(log); /* the child has its own: no later child (the game) inherits it */
    if (!started) {
        if (job) CloseHandle(job);
        _snwprintf(message, 1024, L"Host server: python\\python.exe could not start (Windows error %lu).", start_error); message[1023] = 0;
        fail(message); return 1;
    }
    if (job && !AssignProcessToJobObject(job, process.hProcess)) {
        logw(L"Host server: no job object (error %lu); it is ended with the game, but not if the launcher is killed.\n", GetLastError());
        CloseHandle(job); job = NULL;
    }
    EnterCriticalSection(&server_lock);
    server_job = job; server_process = process.hProcess;
    LeaveCriticalSection(&server_lock);
    ResumeThread(process.hThread); CloseHandle(process.hThread);
    /* Ready when every listener answers on the address the game and the friend use. */
    logw(L"Host server: waiting for its ports on %ls (TCP %ls, UDP %u; the checks show in its log)\n", address, ports, host_udp_port);
    int tcp_ready[COUNT(host_tcp_ports)] = {0}, udp_ready = 0;
    const ULONGLONG begin = GetTickCount64();
    for (;;) {
        if (stop_requested) { server_stop(L"Stop"); return 2; }
        if (WaitForSingleObject(server_process, 0) == WAIT_OBJECT_0) {
            DWORD code = 0; GetExitCodeProcess(server_process, &code);
            server_log_tail();
            server_stop(L"the game started");
            _snwprintf(message, 1024, L"Host server: it stopped while starting (exit code %lu). Its log is above and in %ls.", code, server_log);
            message[1023] = 0; fail(message); return 1;
        }
        int ready = 1;
        for (int i = 0; i < COUNT(host_tcp_ports); ++i) { if (!tcp_ready[i]) tcp_ready[i] = tcp_answers(ip, host_tcp_ports[i]); ready &= tcp_ready[i]; }
        if (!udp_ready) udp_ready = udp_echoes(ip, host_udp_port);
        if (ready && udp_ready) break;
        if (GetTickCount64() - begin > host_start_timeout_ms) {
            wchar_t missing[256] = L""; size_t m = 0;
            for (int i = 0; i < COUNT(host_tcp_ports); ++i)
                if (!tcp_ready[i]) m += (size_t)_snwprintf(missing + m, 256 - m, L"%ls%u/TCP", m ? L", " : L"", host_tcp_ports[i]);
            if (!udp_ready) m += (size_t)_snwprintf(missing + m, 256 - m, L"%ls%u/UDP", m ? L", " : L"", host_udp_port);
            server_log_tail();
            server_stop(L"it did not answer in time");
            _snwprintf(message, 1024, L"Host server: no answer on %ls port %ls after %lu s, so it was stopped. A firewall or security "
                                      L"program may block python.exe, or %ls is not this PC's address. Log: %ls",
                       address, missing, host_start_timeout_ms / 1000, address, server_log);
            message[1023] = 0; fail(message); return 1;
        }
        Sleep(200);
    }
    logw(L"Host server: ready on %ls (%.1f s).\n", address, (GetTickCount64() - begin) / 1000.0);
    logw(L"  Your friend: Online play = Join server, address %ls (outside your home network, both PCs on the same VPN).\n"
         L"  If Windows asks whether python.exe may accept connections, allow it (Private networks; a VPN can count as Public).\n", address);
    return 0;
}

/* ---- the controllers (bb-gpu-capabilities --gamepads: "GUID<tab>name" per line) ---- */
typedef struct { wchar_t guid[64], name[128]; } Gamepad;
static Gamepad gamepads[16]; static int gamepad_count;
static void gamepads_refresh(void) {
    gamepad_count = 0;
    if (!exists(caps_exe)) return;
    static wchar_t line[32768]; line[0] = 0;
    append_argument(line, 32768, caps_exe); append_argument(line, 32768, L"--gamepads");
    static char out[16384];
    DWORD code = run(line, out, sizeof(out), 0, 10000);
    /* Access denied right after extracting: often an antivirus still scanning the new files. */
    if (code == 0xC0000022u) { Sleep(2000); code = run(line, out, sizeof(out), 0, 10000); }
    if (code != 0) return;
    for (char *p = out; *p && gamepad_count < 16;) {
        char *end = strchr(p, '\n'); if (end) *end = 0;
        char *tab = strchr(p, '\t');
        if (tab) {
            *tab = 0;
            MultiByteToWideChar(CP_UTF8, 0, p, -1, gamepads[gamepad_count].guid, 64);
            MultiByteToWideChar(CP_UTF8, 0, tab + 1, -1, gamepads[gamepad_count].name, 128);
            gamepads[gamepad_count].guid[63] = gamepads[gamepad_count].name[127] = 0;
            trimw(gamepads[gamepad_count].name);
            ++gamepad_count;
        }
        if (!end) break;
        p = end + 1;
    }
}

/* ---- the monitors (bb-gpu-capabilities --displays: "name<tab>WxH<tab>primary" per line, in SDL's
 * order: the numbers BB_DISPLAY takes) ---- */
typedef struct { wchar_t name[128], size[32]; int primary; } Monitor;
static Monitor monitors[8]; static int monitor_count;
static void monitors_refresh(void) {
    monitor_count = 0;
    if (!exists(caps_exe)) return;
    static wchar_t line[32768]; line[0] = 0;
    append_argument(line, 32768, caps_exe); append_argument(line, 32768, L"--displays");
    static char out[8192];
    DWORD code = run(line, out, sizeof(out), 0, 10000);
    if (code == 0xC0000022u) { Sleep(2000); code = run(line, out, sizeof(out), 0, 10000); }
    if (code != 0) return;
    for (char *p = out; *p && monitor_count < 8;) {
        char *end = strchr(p, '\n'); if (end) *end = 0;
        char *tab = strchr(p, '\t');
        if (tab) {
            *tab = 0;
            char *tab2 = strchr(tab + 1, '\t'); if (tab2) *tab2 = 0;
            Monitor *m = &monitors[monitor_count];
            MultiByteToWideChar(CP_UTF8, 0, p, -1, m->name, 128); m->name[127] = 0; trimw(m->name);
            MultiByteToWideChar(CP_UTF8, 0, tab + 1, -1, m->size, 32); m->size[31] = 0; trimw(m->size);
            m->primary = tab2 && tab2[1] == '1';
            ++monitor_count;
        }
        if (!end) break;
        p = end + 1;
    }
}
/* The saved monitor's number now: found by name first (monitors renumber when one is unplugged),
 * then by number; 0 (the primary) when it is gone. */
static int monitor_index(void) {
    if (settings.monitor <= 0) return 0;
    if (settings.monitor_name[0])
        for (int i = 0; i < monitor_count; ++i) if (!wcscmp(monitors[i].name, settings.monitor_name)) return i + 1;
    return settings.monitor <= monitor_count && !settings.monitor_name[0] ? settings.monitor : 0;
}

/* ---- the run: what run.sh does, then the game. Returns the game's exit code. ---- */
static DWORD play_impl(const wchar_t *const *extra, int extra_count) {
    char version[256]; read_version(version, sizeof(version));
    logf("SacredFire %s (Windows)\n", version);
    log_versions(version);
    wchar_t out[PATHW], user_dir[PATHW], config[PATHW];
    join(out, PATHW, data, L"out"); ensure_directory(out);
    join(user_dir, PATHW, data, L"user"); ensure_directory(user_dir);
    config_path(config);
    if (!exists(python)) { fail(L"python\\python.exe is missing next to the launcher: the package is incomplete."); return 2; }
    if (!exists(game_exe)) { fail(L"bin\\sacredfire-game.exe is missing next to the launcher: the package is incomplete."); return 2; }
    SetEnvironmentVariableW(L"BB_CONFIG", config);
    SetEnvironmentVariableW(L"BB_USER_DIR", env_or(L"BB_USER_DIR", user_dir));
    SetEnvironmentVariableW(L"BB_GPU_USER_DIR", env_or(L"BB_GPU_USER_DIR", user_dir));
    SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");
    const wchar_t *game = settings.game;
    wchar_t eboot[PATHW]; join(eboot, PATHW, game, L"eboot.bin");
    if (!game[0] || !exists(eboot)) {
        wchar_t m[PATHW + 128];
        _snwprintf(m, PATHW + 128, L"No eboot.bin in \"%ls\": choose the game folder (CUSA11126 or CUSA11116, with its 1.60 update beside it or merged in).", game);
        m[PATHW + 127] = 0; fail(m); return 2;
    }
    /* Base and update side by side (CUSA11126 + CUSA11126-patch, as PKG extractors leave them, or
     * two release folders such as ...CUSA11116...-V0100 and -V0160): merge_update.py links them into
     * <base>-merged once, and that folder is played. */
    static wchar_t merged_game[PATHW];
    {
        static char merged[PATHW * 3];
        /* The player's update folder, when it was dumped somewhere else than beside the game. */
        const wchar_t *args[] = {game, settings.update};
        if (script(L"scripts", L"merge_update.py", args, settings.update[0] ? 2 : 1, merged, sizeof(merged))) {
            logf("%s", merged);
            fail(L"Merging the 1.60 update into the game folder failed (see the log).");
            return 2;
        }
        /* The folder is the last line (progress lines come before it). */
        trim(merged);
        char *last = strrchr(merged, '\n');
        if (last) { *last = 0; logf("%s\n", merged); last += 1; } else last = merged;
        MultiByteToWideChar(CP_UTF8, 0, last, -1, merged_game, PATHW); merged_game[PATHW - 1] = 0;
        trimw(merged_game);
        if (merged_game[0]) game = merged_game;
        logw(L"Game folder: %ls\n", game);
    }
    char profile[256] = "";
    if (wcscmp(env_or(L"BB_SKIP_GAME_CHECK", L"0"), L"1")) {
        const wchar_t *args[] = {game};
        if (script(L"scripts", L"game_check.py", args, 1, profile, sizeof(profile))) {
            logf("%s", profile);
            fail(strstr(profile, "missing or damaged")
                 ? L"The game check failed (see the log): some game files are missing or damaged. Extract the game and the 1.60 update again."
                 : L"The game check failed (see the log): the folder is not NHL 19 (CUSA11126 or CUSA11116) with the 1.60 update beside it or merged in.");
            return 2;
        }
        trim(profile);
    }
    if (!profile[0]) snprintf(profile, sizeof(profile), "nhl19");
    /* The update's build (5.05, 6.72+ or ?): the address-keyed diagnostics know the 5.05 build only. */
    {
        char variant[64] = "?";
        const wchar_t *args[] = {game, L"--variant"};
        if (script(L"scripts", L"game_check.py", args, 2, variant, sizeof(variant)) == 0) trim(variant);
        if (!variant[0]) snprintf(variant, sizeof(variant), "?");
        wchar_t variant_w[64]; MultiByteToWideChar(CP_UTF8, 0, variant, -1, variant_w, 64); variant_w[63] = 0;
        SetEnvironmentVariableW(L"BB_GAME_VARIANT", variant_w);
    }
    wchar_t profile_w[64]; MultiByteToWideChar(CP_UTF8, 0, profile, -1, profile_w, 64); profile_w[63] = 0;
    SetEnvironmentVariableW(L"BB_GAME_PROFILE", profile_w);
    logw(L"Game profile: %ls\n", profile_w);
    /* Preparation (scripts/ as run.sh runs them; mod overlays need symlinks and are not applied here). */
    const wchar_t *prepare[] = {game, L"--out", out};
    if (script(L"scripts", L"prepare.py", prepare, 3, NULL, 0)) { fail(L"prepare.py failed (see the log)"); return 2; }
    if (script(L"scripts", L"link_libc.py", prepare, 3, NULL, 0)) { fail(L"link_libc.py failed (see the log)"); return 2; }
    /* NHL 19: EAWebKit too (the online login loads it at run time; the runtime answers that load
     * with the linked copy). Same list as scripts/game_check.py. */
    const wchar_t *link_args[] = {game, L"--out", out, L"--modules", L"libc.prx", L"libSceFios2.prx",
                                  L"nhl/data/kettle/eawebkit.prx"};
    if (script(L"scripts", L"link_modules.py", link_args, 7, NULL, 0)) { fail(L"link_modules.py failed (see the log)"); return 2; }
    wchar_t aerolib[PATHW]; join(aerolib, PATHW, root, L"share\\aerolib.inl");
    const wchar_t *names_args[] = {L"--out", out, L"--aerolib", aerolib};
    if (script(L"tools", L"gen_import_names.py", names_args, 4, NULL, 0)) { fail(L"gen_import_names.py failed (see the log)"); return 2; }
    const wchar_t *content_args[] = {game, L"--out", out, L"--sku", env_or(L"BB_CONTENT_SKU", L"full")};
    if (script(L"scripts", L"content_profile.py", content_args, 5, NULL, 0)) { fail(L"content_profile.py failed (see the log)"); return 2; }
    /* 1440p / 4K: patches.py adds the size's patch to the others (Overtime online too: the picture's
     * size is not part of its netplay fingerprint). */
    const int patched_size = settings.resolution >= 2;
    game_env(L"BB_RENDER", patched_size ? resolution_ids[settings.resolution] : NULL);
    game_env(L"BB_DMEM_MB", patched_size ? L"9216" : NULL);
    /* Overtime online (the window's choice, or BB_ONLINE_PROFILE=overtime from a .bat): patches.py
     * applies Overtime's patch set from patches\ and checks its netplay fingerprint. */
    game_env(L"BB_ONLINE_PROFILE", settings.online_mode == ONLINE_OVERTIME ? L"overtime" : NULL);
    const int overtime = !wcscmp(env_or(L"BB_ONLINE_PROFILE", L""), L"overtime");
    if (overtime && (settings.online_mode == ONLINE_JOIN || settings.online_mode == ONLINE_HOST)) {
        fail(L"BB_ONLINE_PROFILE=overtime does not go with Join or Host server: choose Overtime online."); return 2;
    }
    /* Overtime online signs in with the player's ShadNet account (a BB_SHADNET_ID / _PASSWORD the
     * launcher was started with wins); the account never goes to a game that is not Overtime online. */
    game_env(L"BB_SHADNET_ID", overtime && settings.shadnet_id[0] ? settings.shadnet_id : NULL);
    game_env(L"BB_SHADNET_PASSWORD", overtime && settings.shadnet_password[0] ? settings.shadnet_password : NULL);
    if (overtime && (!env_or(L"BB_SHADNET_ID", NULL) || !env_or(L"BB_SHADNET_PASSWORD", NULL))) {
        fail(L"Overtime online signs in with your ShadNet account, the one shadPS4 uses: enter your ShadNet ID and password.");
        return 2;
    }
    /* Host and Join server: patches.py adds the patches a private session needs (PRIVATE_PATCHES). */
    const int private_session = settings.online_mode == ONLINE_JOIN || settings.online_mode == ONLINE_HOST;
    game_env(L"BB_PRIVATE_SESSION", private_session ? L"1" : NULL);
    wchar_t patches_dir[PATHW], patches_config[PATHW];
    join(patches_dir, PATHW, root, L"patches"); join(patches_config, PATHW, data, L"patches.json");
    const wchar_t *patches_dir_used = given_env(L"BB_PATCHES_DIR") ? given_env(L"BB_PATCHES_DIR") : patches_dir;
    const wchar_t *patches_config_used = given_env(L"BB_PATCHES_CONFIG") ? given_env(L"BB_PATCHES_CONFIG") : patches_config;
    const wchar_t *patch_args[] = {L"--patches-dir", patches_dir_used, L"--patches-config", patches_config_used,
                                   L"--app-version", L"01.60", L"--title-id", L"CUSA11126", L"--out", out, L"--settings", config};
    if (script(L"scripts", L"patches.py", patch_args, 12, NULL, 0)) {
        fail(overtime ? L"patches.py failed (see the log): Overtime online needs Overtime's patch set as its players have it "
                        L"(patches\\NHL19-Overtime.xml and NHL19-Overtime-Online.xml)."
                      : L"patches.py failed (see the log)");
        return 2;
    }
    /* The count of guest TCB loads the linker rewrote (link.json fs_loads_patched): the game
     * executable cross-checks its own scan against it. */
    wchar_t tls_loads[32] = L"-1";
    {
        wchar_t link_json[PATHW]; join(link_json, PATHW, out, L"link.json");
        FILE *f = _wfopen(link_json, L"rb");
        if (f) {
            static char text[1 << 20]; size_t n = fread(text, 1, sizeof(text) - 1, f); text[n] = 0; fclose(f);
            const char *key = strstr(text, "\"fs_loads_patched\"");
            if (key && (key = strchr(key, ':'))) _snwprintf(tls_loads, 32, L"%ld", strtol(key + 1, NULL, 10));
        }
    }
    /* The switches (the window's, or the saved ones with --play) and run.sh's defaults for the
     * ufc3 profile. An environment variable set before the launcher wins over each of them. */
    game_env(L"BB_FULLSCREEN", settings.fullscreen ? L"1" : NULL);
    game_env(L"BB_VK_VALIDATION", settings.validation ? L"1" : NULL);
    game_env(L"BB_FRAME_STATS", settings.frame_stats ? L"1" : NULL);
    if (settings.frame_stats) {
        /* As run.sh: with the frame statistics on, the per-frame and readback CSVs of the
         * session go beside the run's log (the effective log folder). */
        wchar_t logs[PATHW], csv[PATHW]; effective_log_dir(logs); ensure_directory(logs);
        SYSTEMTIME now; GetLocalTime(&now);
        _snwprintf(csv, PATHW, L"%ls\\%04u%02u%02u_%02u%02u%02u.frames.csv", logs, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
        csv[PATHW - 1] = 0; game_env(L"BB_FRAME_LOG", csv);
        _snwprintf(csv, PATHW, L"%ls\\%04u%02u%02u_%02u%02u%02u.readbacks.csv", logs, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
        csv[PATHW - 1] = 0; game_env(L"BB_READBACK_LOG", csv);
    }
    game_env(L"BB_MENU_TRACE", settings.menu_trace ? L"1" : NULL);
    game_env(L"BB_GAMEPAD", settings.gamepad[0] ? settings.gamepad : NULL);
    {   /* The monitor the game opens on (gpu/shim/window.cpp ChooseDisplay): its number in SDL's order. */
        wchar_t number[16]; _snwprintf(number, 16, L"%d", settings.monitor); number[15] = 0;
        game_env(L"BB_DISPLAY", settings.monitor > 0 ? number : NULL);
    }
    /* The PS4 user name the game shows. The PSN account number is made from it, so the two players of a
     * private session need different ones: without a name of your own you are Host or Guest there. */
    const int own_name = settings.player[0] && wcscmp(settings.player, L"Player 1");
    game_env(L"BB_USER_NAME", private_session && !own_name ? (settings.online_mode == ONLINE_HOST ? L"Host" : L"Guest")
                              : settings.player[0] ? settings.player : NULL);
    game_env(L"BB_LANGUAGE", language_ids[settings.language]); /* a BB_LANGUAGE set before the launcher (a .bat) wins */
    /* NHL 19: Offline still runs the network mode, with no server (BB_ONLINE_SERVER=127.0.0.1): that
     * gets the game past its offline start-up crash (a null online-service global read by the sim
     * thread). Join: the host's server; Host: tools\nhl19_server.py on this PC, at its address;
     * Overtime online: Overtime's server (the runtime and patches.py read BB_OVERTIME_HOST too). */
    const wchar_t *online = overtime ? env_or(L"BB_OVERTIME_HOST", OVERTIME_HOST) :
                            settings.online_mode == ONLINE_HOST ? settings.host_address :
                            settings.online_mode == ONLINE_JOIN ? settings.join_address : NULL;
    if (settings.online_mode == ONLINE_JOIN && !settings.join_address[0] && !given_env(L"BB_ONLINE_SERVER")) {
        fail(L"Join server: enter the host's IP address."); return 2;
    }
    if (settings.online_mode == ONLINE_HOST && given_env(L"BB_ONLINE_SERVER") && wcscmp(given_env(L"BB_ONLINE_SERVER"), settings.host_address)) {
        fail(L"BB_ONLINE_SERVER differs from the selected Host address. Remove the environment override or select that same local IP."); return 2;
    }
    game_env(L"BB_ONLINE_SERVER", online && online[0] ? online : L"127.0.0.1"); /* a BB_ONLINE_SERVER set before the launcher wins */
    /* The fight scene renders black without precise readbacks of linear images (shadPS4 issue
     * #4375, UFC 4, same engine); precise readbacks deadlock against the GPU write twins, so
     * those stay off. The game asks for flip rate 1 (30 Hz); its simulation follows the real
     * frame time, so flip rate 0 with a 480 Hz virtual vblank and the present thread's cap set
     * the rate. Z16+S8 shadow data uploaded from memory is kept as D16 (stencil dropped). */
    /* 1080p is the PS4 Pro's scene size (CMask reads are answered as uncompressed by the runtime). The
     * 1440p / 4K patch replaces both of the game's sizes, so it needs no Pro mode. */
    game_env(L"BB_NEO", settings.resolution == 1 ? L"1" : L"0");
    /* NHL 19 (tested with scripts/run-msys2.sh): precise readbacks (2) with the linear readbacks
     * draw the players (black without the linear ones); bearded faces need 2 (a streak to the skates
     * with 1), and with the red-zone fix the jerseys are calmer with 2 than with 1. */
    game_env(L"BB_READBACKS", L"2"); game_env(L"BB_READBACK_LINEAR", L"1"); game_env(L"BB_GPU_WRITE_TWINS", L"0");
    /* Write windows and single-stepped writes on, as on Linux (run.sh): UFC-48 made the windows
     * coherent (the heap corruption of 0.1.4 is gone). Validated on Windows 2026-10-16 (RTX 3060):
     * Career fight ~47 FPS, blood and sweat, created fighter's skin, second fight and contract
     * without a crash. Their audit (BB_WRITE_WINDOW_DIAG) stays in the test launcher only. */
    /* NHL 19: write windows send the players' cloth vertices to the GPU while the game still
     * writes them (the jerseys shake): off. Stepped writes alone only touch pages with a few GPU
     * bytes (labels), not the cloth: on (tested 2026-12-08, no shake), with the libc copies
     * beside GPU data done without a fault (BB_COPY_BESIDE_GPU): matches went from ~3,700
     * readbacks per 5 s to a few, 50 FPS to 60 on the test PC. 60 FPS throughout (the game asks
     * for 30 in matches) at the real 60 Hz: UFC 3's 480 Hz virtual vblank is not NHL 19's timing. */
    game_env(L"BB_WRITE_WINDOW", L"0"); game_env(L"BB_WRITE_STEP", L"1");
    /* 2026-12-09: the copies beside GPU data made the team select's jerseys jitter (fences
     * written before the GPU ran the work made it worse): off, with honest fences; the game's
     * per-frame record loop (0x29962f0) is stepped beside its pages' GPU bytes instead
     * (BB_WRITE_STEP_SITES): readback waits 80/s -> ~18/s, team select calm. */
    game_env(L"BB_COPY_BESIDE_GPU", L"0"); game_env(L"BB_HONEST_LABELS", L"1");
    /* As NHL 21 v0.1.5: guest memory blocks unused for a minute leave graphics memory once it is
     * over 70 % full (a GTX 970 went over its 4 GB in long sessions). */
    game_env(L"BB_VRAM_RELEASE", L"1");
    game_env(L"BB_WRITE_STEP_SITES", L"2996436,299643b,2996440,2996445,2996469,299646e");
    /* NHL 19: the game's fence checks read labels on pages the GPU also writes; each waited for
     * the GPU and a readback (4-8 ms, ~50 a second). Single-stepped when they read none of the
     * GPU's bytes (BB_READ_STEP; 2026-12-08: 0.01 ms each, 30 readback waits/s left of 80). */
    game_env(L"BB_READ_STEP", L"1");
    game_env(L"BB_FLIP_RATE", L"0"); game_env(L"BB_VBLANK_HZ", L"60");
    game_env(L"BB_Z16S8_AS_D16", L"1");
    /* Pre-upload restores blood and sweat on hits (UFC-49); validated on Windows together with
     * the write windows above. The user's environment wins over all three. */
    game_env(L"BB_PREUPLOAD", L"1"); /* NHL 19: the main menu needs it too */
#ifdef UFC3_WRITE_WINDOWS_TEST
    /* UFC-48 test launcher (UFC3-WRITE-WINDOWS-TEST.exe; UFC3.exe is the release one, unchanged):
     * write windows and single steps on, with their audit, to measure the coherent windows. */
    SetEnvironmentVariableW(L"BB_WRITE_STEP", L"1");
    SetEnvironmentVariableW(L"BB_WRITE_WINDOW", L"1");
    SetEnvironmentVariableW(L"BB_WRITE_WINDOW_DIAG", L"1");
    SetEnvironmentVariableW(L"BB_WRITE_WINDOW_DIAG_MAX", L"1000");
#endif
    game_env(L"BB_COPY_GPU_BUFFERS", NULL); /* NHL 19: the runtime default, as tested */
#ifdef UFC3_DIAGNOSTIC_PACKAGE
    /* The diagnostic variant (UFC-42) runs the write windows with their audit, forced, as the
     * .cmd of the diagnostic package did. */
    SetEnvironmentVariableW(L"BB_WRITE_STEP", L"1");
    SetEnvironmentVariableW(L"BB_WRITE_WINDOW", L"1");
    SetEnvironmentVariableW(L"BB_WRITE_WINDOW_DIAG", L"1");
    SetEnvironmentVariableW(L"BB_WRITE_LOG", L"0");
#endif
    game_env(L"BB_FPS_LIMIT", fps_limits[settings.fps_mode]);
    game_env(L"BB_PRESENT_MODE", present_modes[settings.present_mode]);
    game_env(L"BB_INTERNAL_WIDTH", L"1920"); /* the TV the game sees, at every size (as tested) */
    game_env(L"BB_INTERNAL_HEIGHT", L"1080");
    /* "Same as the game": 1080p (its output at 900p and 1080p), or the patched size. */
    game_env(L"BB_WINDOW_SIZE", settings.display ? display_sizes[settings.display] : patched_size ? resolution_names[settings.resolution] : NULL);
    {
        wchar_t clip[PATHW]; join(clip, PATHW, root, L"share\\skip_movie.mkv");
        game_env(L"BB_SKIP_MOVIES", L"0"); /* NHL 19: its own videos (the clip is UFC 3's) */
        game_env(L"BB_SKIP_MOVIE_FILE", clip);
    }
    game_env(L"BB_FSR1", settings.upscaler == 1 ? L"1" : L"0");
    game_env(L"BB_RCAS", settings.sharpness ? L"1" : L"0");
    game_env(L"BB_RCAS_ATTENUATION", sharpness_attenuation[settings.sharpness]);
    SetEnvironmentVariableW(L"BB_UFFD", L"0");            /* Linux only */
    SetEnvironmentVariableW(L"BB_GUEST_IN_PLACE", L"0");  /* dma-buf memory model: Linux only */
    /* env_or keeps 8 values at a time: two lines. */
    logw(L"NHL 19: game resolution %ls, frame limit %ls (0: none), present mode %ls, fullscreen %ls\n",
         resolution_names[settings.resolution], env_or(L"BB_FPS_LIMIT", L"?"),
         env_or(L"BB_PRESENT_MODE", L"?"), env_or(L"BB_FULLSCREEN", L"0"));
    logw(L"NHL 19: player name \"%ls\", language %ls (BB_LANGUAGE)\n", env_or(L"BB_USER_NAME", L"Player 1"), env_or(L"BB_LANGUAGE", L"1"));
    {
        const wchar_t *server = env_or(L"BB_ONLINE_SERVER", L"");
        if (overtime) {
            /* patches.py wrote the netplay fingerprint of the applied patches; it must equal the
             * Overtime players' (the log shows it for help with a match that ends early). */
            char fingerprint[64] = "";
            wchar_t path[PATHW], fingerprint_w[64]; join(path, PATHW, out, L"netplay_fingerprint.txt");
            FILE *f = _wfopen(path, L"rb");
            if (f) { if (!fgets(fingerprint, sizeof(fingerprint), f)) fingerprint[0] = 0; fclose(f); trim(fingerprint); }
            MultiByteToWideChar(CP_UTF8, 0, fingerprint[0] ? fingerprint : "none", -1, fingerprint_w, 64); fingerprint_w[63] = 0;
            logw(L"NHL 19: Overtime online, server %ls, ShadNet ID %ls, netplay fingerprint %ls; in the game: Online Versus\n",
                 env_or(L"BB_OVERTIME_HOST", OVERTIME_HOST), env_or(L"BB_SHADNET_ID", L"?"), fingerprint_w);
        } else if (server[0]) logw(L"NHL 19: online server %ls (BB_ONLINE_SERVER)\n", server); else logw(L"NHL 19: offline (no BB_ONLINE_SERVER)\n");
    }
    logw(L"NHL 19: window %ls, FSR 1.0 %ls, RCAS %ls (attenuation %ls), readbacks %ls (2 = precise)\n",
         env_or(L"BB_WINDOW_SIZE", L"= output"), env_or(L"BB_FSR1", L"0"), env_or(L"BB_RCAS", L"?"), env_or(L"BB_RCAS_ATTENUATION", L"?"), env_or(L"BB_READBACKS", L"?"));
    if (settings.clear_cache || !wcscmp(env_or(L"BB_CLEAR_SHADER_CACHE", L"0"), L"1")) {
        /* The cache folder is named after the dump's serial (param.sfo TITLE_ID): US and EU. */
        static const wchar_t *const serials[] = {L"cache\\CUSA11126", L"cache\\CUSA11116"};
        for (int i = 0; i < 2; ++i) {
            wchar_t cache[PATHW]; join(cache, PATHW, env_or(L"BB_USER_DIR", user_dir), serials[i]);
            if (!exists(cache)) continue;
            wchar_t command[PATHW + 64]; _snwprintf(command, PATHW + 64, L"cmd.exe /c rd /s /q \"%ls\"", cache); command[PATHW + 63] = 0;
            run(command, NULL, 0, 0, INFINITE);
        }
        logw(L"Shader cache: cleared for this launch\n");
    }
    /* The restart command: this program again (--play), after this game process is gone. */
    {
        static wchar_t restart[32768]; wchar_t self[PATHW], pid[32];
        GetModuleFileNameW(NULL, self, PATHW);
        restart[0] = 0;
        append_argument(restart, 32768, self); append_argument(restart, 32768, L"--after");
        _snwprintf(pid, 32, L"%lu", GetCurrentProcessId()); append_argument(restart, 32768, pid);
        append_argument(restart, 32768, L"--play");
        for (int i = 0; i < extra_count; ++i) append_argument(restart, 32768, extra[i]);
        SetEnvironmentVariableW(L"BB_RESTART_COMMAND", restart);
    }
    static wchar_t line[32768]; wchar_t path[PATHW];
    line[0] = 0;
    append_argument(line, 32768, game_exe);
    join(path, PATHW, out, L"boot-linked.bin"); append_argument(line, 32768, path);
    append_argument(line, 32768, L"--import-names"); join(path, PATHW, out, L"import_names.txt"); append_argument(line, 32768, path);
    append_argument(line, 32768, L"--content-profile"); join(path, PATHW, out, L"content.bin"); append_argument(line, 32768, path);
    append_argument(line, 32768, L"--patches"); join(path, PATHW, out, L"patches.bin"); append_argument(line, 32768, path);
    append_argument(line, 32768, L"--app0"); append_argument(line, 32768, game);
    append_argument(line, 32768, L"--user"); append_argument(line, 32768, env_or(L"BB_USER_DIR", user_dir));
    append_argument(line, 32768, L"--timeout"); append_argument(line, 32768, env_or(L"BB_TIMEOUT", L"0"));
    append_argument(line, 32768, L"--tls-loads"); append_argument(line, 32768, tls_loads);
    for (int i = 0; i < extra_count; ++i) append_argument(line, 32768, extra[i]);
#ifdef UFC3_WRITE_WINDOWS_TEST
    logw(L"UFC-48 write windows test: BB_WRITE_STEP=1 BB_WRITE_WINDOW=1 BB_WRITE_WINDOW_DIAG=1 BB_WRITE_WINDOW_DIAG_MAX=1000 (UFC3-WRITE-WINDOWS-TEST.exe).\n");
#endif
#ifdef UFC3_DIAGNOSTIC_PACKAGE
    logw(L"Windows diagnostic test: write windows and their audit are on (BB_WRITE_STEP=1, BB_WRITE_WINDOW=1, BB_WRITE_WINDOW_DIAG=1, BB_WRITE_LOG=0).\n");
#endif
    if (stop_requested) return 130;
    if (settings.online_mode == ONLINE_HOST) {
        uint32_t ip; wchar_t message[1024];
        if (!host_address_check(settings.host_address, &ip, message, COUNT(message))) { fail(message); return 2; }
        if (server_start(ip)) return 2;
    }
    const DWORD code = run(line, NULL, 0, 1, INFINITE);
    logf("sacredfire-game.exe exited with code %lu%s\n", code,
         code == 0 ? "" : code == 3 ? " (a fault; the report is above)" : code == 142 ? " (watchdog)" : code == 23 ? " (GPU library assertion)" :
         code == 24 ? " (this CPU lacks BMI1/MOVBE/LZCNT: the game needs Intel Haswell (4th gen) or newer, or AMD Ryzen)" : "");
    return code;
}

static DWORD play(const wchar_t *const *extra, int extra_count) {
    const DWORD code = play_impl(extra, extra_count);
    server_stop(L"the game session ended");
    return code;
}

/* ---- Steam: a non-Steam shortcut (userdata\<user>\config\shortcuts.vdf) ----
 * The same entry the Linux launcher writes (launcher/steam_shortcuts.py): Steam keeps its
 * non-Steam games in a binary VDF (a map of numbered entries; strings 0x01, 32-bit integers
 * 0x02, nested maps 0x00 ended by 0x08) that it rewrites when it exits, so Steam has to be
 * closed while the entry is added. The app id is the CRC32 of the quoted executable and the
 * name with the top bit set, as Steam computes it. The shortcut starts SacredFire.exe --play. */
static uint32_t crc32_of(const char *text) {
    uint32_t crc = 0xffffffffu;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        crc ^= *p;
        for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
static int steam_running(void) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry = {.dwSize = sizeof(entry)};
    int found = 0;
    for (BOOL ok = Process32FirstW(snapshot, &entry); ok && !found; ok = Process32NextW(snapshot, &entry))
        if (!_wcsicmp(entry.szExeFile, L"steam.exe")) found = 1;
    CloseHandle(snapshot);
    return found;
}
static int steam_root(wchar_t *out_path) {
    DWORD size = PATHW * sizeof(wchar_t);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, NULL, out_path, &size) != ERROR_SUCCESS) return 0;
    for (wchar_t *p = out_path; *p; ++p) if (*p == L'/') *p = L'\\';
    return exists(out_path);
}
/* A map's contents from `at` (just after its key) to its closing 0x08; -1 on a malformed file. */
static long vdf_skip_map(const unsigned char *d, long n, long at) {
    while (at < n) {
        unsigned char kind = d[at++];
        if (kind == 0x08) return at;
        while (at < n && d[at]) ++at; /* the key */
        if (at++ >= n) return -1;
        if (kind == 0x00) { at = vdf_skip_map(d, n, at); if (at < 0) return -1; }
        else if (kind == 0x01) { while (at < n && d[at]) ++at; if (at++ >= n) return -1; }
        else if (kind == 0x02) at += 4;
        else return -1;
    }
    return -1;
}
static void vdf_put(unsigned char **out, const void *bytes, size_t n) { memcpy(*out, bytes, n); *out += n; }
static void vdf_string(unsigned char **out, const char *key, const char *value) { unsigned char k = 1; vdf_put(out, &k, 1); vdf_put(out, key, strlen(key) + 1); vdf_put(out, value, strlen(value) + 1); }
static void vdf_int(unsigned char **out, const char *key, int32_t value) { unsigned char k = 2; vdf_put(out, &k, 1); vdf_put(out, key, strlen(key) + 1); vdf_put(out, &value, 4); }
/* Adds the entry to one shortcuts.vdf (created if missing; an entry with the same executable
 * and name is replaced). Returns 1 added, 2 replaced, 0 on failure (message in the log). */
static int steam_add_shortcut(const wchar_t *path, const char *exe_quoted, const char *start_dir_quoted) {
    static unsigned char data[1 << 20], fresh[4096];
    long n = 0;
    FILE *f = _wfopen(path, L"rb");
    if (f) { n = (long)fread(data, 1, sizeof(data), f); fclose(f); if (n >= (long)sizeof(data)) { logw(L"%ls: too large\n", path); return 0; } }
    /* The new entry. */
    char appid_text[1200]; snprintf(appid_text, sizeof(appid_text), "%sSacredFire", exe_quoted);
    const int32_t appid = (int32_t)(crc32_of(appid_text) | 0x80000000u);
    unsigned char entry[4096], *e = entry;
    unsigned char kind_map = 0, end = 8;
    char index_key[16] = "0";
    /* Walk the existing file: the "shortcuts" map's entries. */
    long body_start = -1, body_end = -1, replace_start = -1, replace_end = -1; int next_index = 0;
    if (n > 0) {
        long at = 0;
        if (data[at] != 0x00 || strcmp((const char *)data + 1, "shortcuts") != 0) { logw(L"%ls: not a shortcuts file\n", path); return 0; }
        at = 1 + (long)strlen("shortcuts") + 1;
        body_start = at;
        while (at < n && data[at] != 0x08) {
            if (data[at] != 0x00) { logw(L"%ls: unexpected field in the shortcuts map\n", path); return 0; }
            const long entry_start = at;
            const char *key = (const char *)data + at + 1;
            long inner = at + 1 + (long)strlen(key) + 1;
            const long entry_end = vdf_skip_map(data, n, inner);
            if (entry_end < 0) { logw(L"%ls: malformed\n", path); return 0; }
            const int index = atoi(key); if (index + 1 > next_index) next_index = index + 1;
            /* Its Exe and AppName. */
            const char *exe = NULL, *name = NULL;
            for (long k = inner; k < entry_end - 1;) {
                unsigned char kind = data[k++]; const char *field = (const char *)data + k; k += (long)strlen(field) + 1;
                if (kind == 0x01) { const char *value = (const char *)data + k; k += (long)strlen(value) + 1; if (!strcmp(field, "Exe")) exe = value; else if (!strcmp(field, "AppName")) name = value; }
                else if (kind == 0x02) k += 4;
                else if (kind == 0x00) { k = vdf_skip_map(data, n, k); if (k < 0) break; }
                else break;
            }
            if (exe && name && !strcmp(exe, exe_quoted) && !strcmp(name, "SacredFire") && replace_start < 0) { replace_start = entry_start; replace_end = entry_end; snprintf(index_key, sizeof(index_key), "%s", key); }
            at = entry_end;
        }
        if (at >= n) { logw(L"%ls: malformed (no end)\n", path); return 0; }
        body_end = at;
    }
    if (replace_start < 0) snprintf(index_key, sizeof(index_key), "%d", next_index);
    vdf_put(&e, &kind_map, 1); vdf_put(&e, index_key, strlen(index_key) + 1);
    vdf_int(&e, "appid", appid);
    vdf_string(&e, "AppName", "SacredFire");
    vdf_string(&e, "Exe", exe_quoted);
    vdf_string(&e, "StartDir", start_dir_quoted);
    vdf_string(&e, "icon", "");
    vdf_string(&e, "ShortcutPath", "");
    vdf_string(&e, "LaunchOptions", "--play");
    vdf_int(&e, "IsHidden", 0); vdf_int(&e, "AllowDesktopConfig", 1); vdf_int(&e, "AllowOverlay", 1);
    vdf_int(&e, "OpenVR", 0); vdf_int(&e, "Devkit", 0);
    vdf_string(&e, "DevkitGameID", "");
    vdf_int(&e, "DevkitOverrideAppID", 0); vdf_int(&e, "LastPlayTime", 0);
    vdf_string(&e, "FlatpakAppID", "");
    vdf_put(&e, &kind_map, 1); vdf_put(&e, "tags", 5); vdf_put(&e, &end, 1);
    vdf_put(&e, &end, 1);
    const size_t entry_bytes = (size_t)(e - entry);
    /* The new file. */
    wchar_t temp[PATHW]; _snwprintf(temp, PATHW, L"%ls.tmp", path); temp[PATHW - 1] = 0;
    wchar_t folder[PATHW]; wcsncpy(folder, path, PATHW - 1); folder[PATHW - 1] = 0; { wchar_t *slash = wcsrchr(folder, L'\\'); if (slash) *slash = 0; } ensure_directory(folder);
    FILE *out = _wfopen(temp, L"wb");
    if (!out) { logw(L"%ls: cannot write\n", temp); return 0; }
    int result;
    if (n == 0) {
        unsigned char *h = fresh;
        vdf_put(&h, &kind_map, 1); vdf_put(&h, "shortcuts", 10);
        fwrite(fresh, 1, (size_t)(h - fresh), out); fwrite(entry, 1, entry_bytes, out); fputc(8, out); fputc(8, out);
        result = 1;
    } else if (replace_start >= 0) {
        fwrite(data, 1, (size_t)replace_start, out); fwrite(entry, 1, entry_bytes, out); fwrite(data + replace_end, 1, (size_t)(n - replace_end), out);
        result = 2;
    } else {
        fwrite(data, 1, (size_t)body_end, out); fwrite(entry, 1, entry_bytes, out); fwrite(data + body_end, 1, (size_t)(n - body_end), out);
        result = 1;
    }
    (void)body_start;
    fclose(out);
    if (!MoveFileExW(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { logw(L"%ls: cannot replace\n", path); return 0; }
    return result;
}
/* The button: every Steam user of this Steam installation gets the shortcut. */
static void add_to_steam(void) {
    if (steam_running()) { fail(L"Close Steam first: it overwrites its shortcuts when it exits. Then press Add to Steam again."); return; }
    wchar_t steam[PATHW], userdata[PATHW], pattern[PATHW];
    if (!steam_root(steam)) { fail(L"Steam was not found (no SteamPath in the registry)."); return; }
    join(userdata, PATHW, steam, L"userdata"); join(pattern, PATHW, userdata, L"*");
    wchar_t self[PATHW]; GetModuleFileNameW(NULL, self, PATHW);
    char exe_utf8[PATHW * 3], root_utf8[PATHW * 3], exe_quoted[PATHW * 3 + 4], root_quoted[PATHW * 3 + 4];
    WideCharToMultiByte(CP_UTF8, 0, self, -1, exe_utf8, sizeof(exe_utf8), NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, root, -1, root_utf8, sizeof(root_utf8), NULL, NULL);
    snprintf(exe_quoted, sizeof(exe_quoted), "\"%s\"", exe_utf8); snprintf(root_quoted, sizeof(root_quoted), "\"%s\"", root_utf8);
    int added = 0, replaced = 0, failed = 0;
    WIN32_FIND_DATAW found; HANDLE search = FindFirstFileW(pattern, &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !iswdigit(found.cFileName[0]) || !wcscmp(found.cFileName, L"0")) continue;
            wchar_t config[PATHW], vdf[PATHW];
            join(config, PATHW, userdata, found.cFileName); join(config, PATHW, config, L"config");
            if (!exists(config)) continue;
            join(vdf, PATHW, config, L"shortcuts.vdf");
            const int r = steam_add_shortcut(vdf, exe_quoted, root_quoted);
            if (r == 1) ++added; else if (r == 2) ++replaced; else ++failed;
            logw(L"Steam: %ls: %ls\n", vdf, r == 1 ? L"shortcut added" : r == 2 ? L"shortcut updated" : L"failed");
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    if (added + replaced == 0) { fail(failed ? L"The Steam shortcut could not be written (see the log)." : L"No Steam user folder was found (Steam\\userdata)."); return; }
    wchar_t message[256];
    _snwprintf(message, 256, L"Added to Steam as \"SacredFire\" (%d added, %d updated). Start Steam to see it; it starts the game with the saved settings (--play).", added, replaced);
    logw(L"%ls\n", message);
    if (!GetEnvironmentVariableW(L"BB_NO_DIALOGS", NULL, 0)) MessageBoxW(main_window, message, L"SacredFire", MB_OK | MB_ICONINFORMATION);
}

/* ---- the window ---- */
enum { ID_GAME = 100, ID_BROWSE, ID_UPDATE, ID_UPDATE_BROWSE, ID_PLAYER, ID_LANGUAGE, ID_ONLINE, ID_MODE, ID_HOST, ID_HOSTSCAN, ID_COPYHOST, ID_GAMEPAD, ID_RESCAN, ID_CONTROLS, ID_RESOLUTION, ID_DISPLAY, ID_FPS, ID_PRESENT, ID_UPSCALER, ID_SHARPNESS, ID_MONITOR, ID_SHOWFPS, ID_FULLSCREEN, ID_SKIPMOVIES, ID_CLEAR, ID_VALIDATION, ID_STATS, ID_TRACE, ID_LOGDIR, ID_LOGDIR_BROWSE,
       ID_PLAY, ID_STOP, ID_STEAM, ID_LOGS, ID_DATA, ID_LOG, ID_SHADNET_ID, ID_SHADNET_PASSWORD, ID_DISCORD,
       ID_UPD_CHECK, ID_UPD_AUTO, ID_UPD_NOTES, ID_UPD_APPLY, ID_DARK, ID_SUN, ID_MOON, ID_LAST };
static HWND controls[ID_LAST - 100];
static int running;
static float scale = 1.0f;
static HFONT ui_font; /* Segoe UI at the system DPI (the Controls window uses it too) */
static int sx(int v) { return (int)(v * scale + 0.5f); }
/* The layout at 96 DPI (sx scales it), top to bottom: the player's game art; the header (the
 * title on the left, the launcher version and the game line on the right); the update strip, only
 * when a newer release is out (everything below it moves down by UPDATE_SHIFT); a row of tabs over
 * their page; the footer with Play. A page has two columns of sections: an orange heading, then
 * rows of a right-aligned name and its control. Choices are horizontal option selectors (Hos:
 * < value >); on/off settings are switches. The page is as tall as Display's right column plus
 * the same padding above and below it. */
enum { CLIENT_W = 900, CLIENT_H = 693, ART_H = 217, HEADER_TOP = 217, STRIP_TOP = 273, STRIP_H = 42, UPDATE_SHIFT = 50,
       TABS_TOP = 273, TAB_H = 34, PAGE_TOP = 307, PAGE_BOTTOM = 617, FOOTER_TOP = 617, PAGE_X = 28, PAGE_R = 872,
       CONTENT_TOP = PAGE_TOP + 1 + 18, COL_L = PAGE_X + 1 + 22, COL_R = COL_L + 385 + 28, COL_W = 385,
       LABEL_W = 140, FIELD_DX = 152, FIELD_W = 233, ROW_H = 38, CAP_W = 34 };
static int body_shift; /* UPDATE_SHIFT while the update strip shows, else 0 */
static int scroll_y, scroll_page, wheel_rest; /* see scroll_to */
static int layout_h(void) { return CLIENT_H + body_shift; }
enum { TAB_GAME, TAB_DISPLAY, TAB_ONLINE, TAB_CONTROLS, TAB_ADVANCED, TAB_LOG, TAB_COUNT };
static const wchar_t *const tab_names[TAB_COUNT] = {L"Game", L"Display", L"Online", L"Controls", L"Advanced", L"Log"};
enum { ID_HOS = 3000, ID_TAB = 3300 }; /* a Hos's parts: ID_HOS + selector * 4 + (0 previous, 1 value, 2 next) */
static int building_tab = -1, current_tab = TAB_GAME;
static HWND tab_buttons[TAB_COUNT];
/* Window properties: the tab a control belongs to (+1), and "off" for one its page hides. */
static const wchar_t prop_tab[] = L"NHL19.tab", prop_off[] = L"NHL19.off";
static int tab_of(HWND h) { return (int)(INT_PTR)GetPropW(h, prop_tab) - 1; }
/* Controls made while a page is built (building_tab) belong to that page and show with it. */
static HWND make_px(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id) {
    const int visible = building_tab < 0 || building_tab == current_tab;
    HWND h_wnd = CreateWindowExW(0, cls, text, WS_CHILD | (visible ? WS_VISIBLE : 0) | style, x, y, w, h, main_window,
                                 (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(h_wnd, WM_SETFONT, (WPARAM)ui_font, TRUE);
    if (building_tab >= 0) SetPropW(h_wnd, prop_tab, (HANDLE)(INT_PTR)(building_tab + 1));
    if (id >= 100 && id < ID_LAST) controls[id - 100] = h_wnd;
    return h_wnd;
}
static HWND make(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id) {
    return make_px(cls, text, style, sx(x), sx(y), sx(w), sx(h), id);
}
static HWND control(int id) { return controls[id - 100]; }
/* Shown or hidden by the page's own logic (online_controls); a hidden page keeps it hidden. */
static void show_item(HWND h, int on) {
    if (!h) return;
    if (on) RemovePropW(h, prop_off); else SetPropW(h, prop_off, (HANDLE)1);
    const int t = tab_of(h);
    ShowWindow(h, on && (t < 0 || t == current_tab) ? SW_SHOWNA : SW_HIDE);
}
/* A control the window keeps for its value only (a Hos's combo box or check box). */
static HWND hidden(HWND h) { RemovePropW(h, prop_tab); SetPropW(h, prop_off, (HANDLE)1); ShowWindow(h, SW_HIDE); return h; }
static void set_text(HWND h, const wchar_t *text) {
    wchar_t now[512];
    if (!h) return;
    GetWindowTextW(h, now, COUNT(now));
    if (wcscmp(now, text)) SetWindowTextW(h, text);
}

/* ---- the look: the player's game art across the top, a gold stripe, navy pages, orange choices ----
 * The window paints the background, the art, the header, the update strip and the page; statics,
 * edits and lists take their colours from WM_CTLCOLOR*; buttons, tabs and toggle segments are
 * owner-drawn (the themed ones ignore text colours). */
#define HEX(v) RGB(((v) >> 16) & 255, ((v) >> 8) & 255, (v) & 255)
/* Two themes, switched in the footer (apply_theme): light (the default: pale ice, navy, orange) and
 * dark (navy, orange). The C_ names read the one in use. */
typedef struct {
    COLORREF background, panel, border, input, log, button, button_hot, strip, gold, gold_light, tab_on, arrow, caret,
             text, text_soft, text_dim, text_off, green, navy_ink, title, button_text, strip_text;
} Palette;
static const Palette palette_dark = {
    .background = HEX(0x0C1830), .panel = HEX(0x132548), .border = HEX(0x33496F), .input = HEX(0x0A1530), .log = HEX(0x08112A),
    .button = HEX(0x182C55), .button_hot = HEX(0x22386A), .strip = HEX(0x1A3060), .gold = HEX(0xFF7A00), .gold_light = HEX(0xFFB21E),
    .tab_on = HEX(0xFF8A1F), .arrow = HEX(0xFF8A1F), .caret = HEX(0xFF8A1F), .text = HEX(0xEEF2FA), .text_soft = HEX(0xC9D3E6),
    .text_dim = HEX(0x9FB0CC), .text_off = HEX(0x5D6B8A), .green = HEX(0x8FE08A), .navy_ink = HEX(0x10203F), .title = HEX(0xFFFFFF),
    .button_text = HEX(0xEEF2FA), .strip_text = HEX(0xEEF2FA)};
static const Palette palette_light = {
    .background = HEX(0xE7ECF4), .panel = HEX(0xF8FAFD), .border = HEX(0xC3CDDC), .input = HEX(0xFFFFFF), .log = HEX(0x0E1A33),
    .button = HEX(0x10203F), .button_hot = HEX(0x1D3466), .strip = HEX(0x10203F), .gold = HEX(0xE86A00), .gold_light = HEX(0xFFB21E),
    .tab_on = HEX(0xD95F00), .arrow = HEX(0xFFB21E), .caret = HEX(0xE86A00), .text = HEX(0x0E1A33), .text_soft = HEX(0x33405C),
    .text_dim = HEX(0x5F6E8A), .text_off = HEX(0xA4AFC2), .green = HEX(0x1E7F3B), .navy_ink = HEX(0xFFFFFF), .title = HEX(0x10203F),
    .button_text = HEX(0xFFFFFF), .strip_text = HEX(0xEEF2FA)};
static const Palette *pal = &palette_light;
#define C_BACKGROUND (pal->background)
#define C_PANEL (pal->panel)
#define C_BORDER (pal->border)
#define C_INPUT (pal->input)
#define C_LOG (pal->log)
#define C_BUTTON (pal->button)
#define C_BUTTON_HOT (pal->button_hot)
#define C_STRIP (pal->strip)
#define C_GOLD (pal->gold)
#define C_GOLD_LIGHT (pal->gold_light)
#define C_TAB_ON (pal->tab_on)
#define C_ARROW (pal->arrow)
#define C_CARET (pal->caret)
#define C_TEXT (pal->text)
#define C_TEXT_SOFT (pal->text_soft)
#define C_TEXT_DIM (pal->text_dim)
#define C_TEXT_OFF (pal->text_off)
#define C_GREEN (pal->green)
#define C_NAVY_INK (pal->navy_ink)   /* text on orange */
#define C_TITLE (pal->title)
#define C_BUTTON_TEXT (pal->button_text)
#define C_STRIP_TEXT (pal->strip_text)
#define C_ON_GOLD HEX(0x10203F)      /* text on the gold Update and restart, either theme */
static HBRUSH brush_background, brush_panel, brush_input, brush_log;
static HFONT font_title, font_small, font_log, font_action, font_name, font_seg, font_strip, font_section, font_label;
static HWND headings[24]; static int heading_count; /* section headings (orange) */
static HWND menu_hint;                     /* Controls: the in-game menu keys */
static HWND hot_window;                  /* the owner-drawn button under the mouse */
static unsigned char check_state[ID_LAST - 100], is_check[ID_LAST - 100];
static HWND notes[64]; static int note_count; /* secondary text */
static HWND game_status_note; static int game_status_kind; /* 0 plain, 1 found, 2 a problem */
static HBITMAP banner_art; static int banner_art_w, banner_art_h;
static void hos_refresh(void);
static int checked(int id) { return check_state[id - 100]; }
static void set_checked(int id, int on) {
    if (check_state[id - 100] == !!on) return;
    check_state[id - 100] = (unsigned char)!!on;
    if (control(id)) InvalidateRect(control(id), NULL, FALSE);
    hos_refresh();
}
static HFONT make_font_style(int height, int weight, BYTE italic, const wchar_t *face) {
    LOGFONTW f = {.lfHeight = -sx(height), .lfWeight = weight, .lfItalic = italic, .lfCharSet = DEFAULT_CHARSET,
                  .lfQuality = CLEARTYPE_QUALITY};
    wcsncpy(f.lfFaceName, face, LF_FACESIZE - 1);
    return CreateFontIndirectW(&f);
}
static HFONT make_font(int height, int weight, const wchar_t *face) { return make_font_style(height, weight, FALSE, face); }
/* uxtheme / dwmapi, loaded when present: dark scroll bars and lists, a dark title bar. */
static HRESULT (WINAPI *p_SetWindowTheme)(HWND, LPCWSTR, LPCWSTR);
static void dark_theme(HWND h, const wchar_t *name) { if (p_SetWindowTheme) p_SetWindowTheme(h, name, NULL); }
/* An edit or combo box: dark lists and scroll bars in the dark theme, the system's in the light one. */
static void field_theme(HWND h) { if (p_SetWindowTheme) p_SetWindowTheme(h, pal == &palette_dark ? L"DarkMode_CFD" : L"Explorer", NULL); }
static void theme_load(HWND window) {
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (ux) { FARPROC f = GetProcAddress(ux, "SetWindowTheme"); if (f) memcpy(&p_SetWindowTheme, &f, sizeof f); }
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    FARPROC f = dwm ? GetProcAddress(dwm, "DwmSetWindowAttribute") : NULL;
    if (!f) return;
    HRESULT (WINAPI *set)(HWND, DWORD, LPCVOID, DWORD); memcpy(&set, &f, sizeof f);
    const BOOL dark = pal == &palette_dark; const COLORREF caption = C_BACKGROUND, border = C_BORDER;
    if (FAILED(set(window, 20, &dark, sizeof dark))) set(window, 19, &dark, sizeof dark); /* DWMWA_USE_IMMERSIVE_DARK_MODE */
    set(window, 35, &caption, sizeof caption); set(window, 34, &border, sizeof border); /* Windows 11: caption / border colour */
}
static void fill(HDC dc, RECT r, COLORREF c) { SetDCBrushColor(dc, c); FillRect(dc, &r, GetStockObject(DC_BRUSH)); }
static void rounded(HDC dc, RECT r, COLORREF face, COLORREF border, int width, int radius) {
    HPEN pen = CreatePen(PS_INSIDEFRAME, width, border); HBRUSH brush = CreateSolidBrush(face);
    HGDIOBJ old_pen = SelectObject(dc, pen), old_brush = SelectObject(dc, brush);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, old_pen); SelectObject(dc, old_brush); DeleteObject(pen); DeleteObject(brush);
}
/* The art: the player's game art across the whole width (ART_H high), from its top edge:
 * banner.png beside this program if there is one, else <game>\sce_sys\pic1.png of the user's
 * dump, else flat orange. The bottom darkens a little towards the header. Built once per game
 * folder (and DPI) with WIC. No art ships with the port. */
static void banner_load(const wchar_t *game) {
    if (banner_art) { DeleteObject(banner_art); banner_art = NULL; }
    const int W = sx(CLIENT_W), H = sx(ART_H);
    unsigned char *out = malloc((size_t)W * H * 4), *pixels = NULL;
    if (!out) return;
    for (size_t i = 0; i < (size_t)W * H; ++i) { out[4 * i] = GetBValue(C_GOLD); out[4 * i + 1] = GetGValue(C_GOLD); out[4 * i + 2] = GetRValue(C_GOLD); out[4 * i + 3] = 255; }
    wchar_t path[PATHW]; int found = 0;
    join(path, PATHW, root, L"banner.png"); found = exists(path);
    if (!found && game[0]) { join(path, PATHW, game, L"sce_sys\\pic1.png"); found = exists(path); }
    IWICImagingFactory *factory = NULL; IWICBitmapDecoder *decoder = NULL; IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapScaler *scaler = NULL; IWICFormatConverter *converter = NULL;
    UINT w = 0, h = 0;
    if (found && SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&factory)) &&
        SUCCEEDED(factory->lpVtbl->CreateDecoderFromFilename(factory, path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->lpVtbl->GetFrame(decoder, 0, &frame)) && SUCCEEDED(frame->lpVtbl->GetSize(frame, &w, &h)) && w && h) {
        /* Cover: scale so both sides reach the art's box, then take the middle across and the top
         * down (heads and titles sit high in key art). */
        const double scale = (double)W / w > (double)H / h ? (double)W / w : (double)H / h;
        UINT sw = (UINT)(w * scale + 0.999), sh = (UINT)(h * scale + 0.999);
        if (sw < (UINT)W) sw = (UINT)W;
        if (sh < (UINT)H) sh = (UINT)H;
        const WICRect crop = {(INT)(sw - (UINT)W) / 2, 0, W, H};
        if (SUCCEEDED(factory->lpVtbl->CreateBitmapScaler(factory, &scaler)) &&
            SUCCEEDED(scaler->lpVtbl->Initialize(scaler, (IWICBitmapSource *)frame, sw, sh, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(factory->lpVtbl->CreateFormatConverter(factory, &converter)) &&
            SUCCEEDED(converter->lpVtbl->Initialize(converter, (IWICBitmapSource *)scaler, &GUID_WICPixelFormat32bppPBGRA,
                                                    WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom)) &&
            (pixels = malloc((size_t)W * H * 4)) &&
            SUCCEEDED(converter->lpVtbl->CopyPixels(converter, &crop, (UINT)W * 4, (UINT)W * H * 4, pixels))) {
            for (size_t i = 0; i < (size_t)W * H; ++i) { /* premultiplied over the orange */
                const unsigned char *p = pixels + 4 * i; unsigned char *o = out + 4 * i; const int a = 255 - p[3];
                o[0] = (unsigned char)(p[0] + o[0] * a / 255); o[1] = (unsigned char)(p[1] + o[1] * a / 255);
                o[2] = (unsigned char)(p[2] + o[2] * a / 255);
            }
        }
    }
    /* The lowest 60 pixels (at 96 DPI) darken towards the background, 60% at the stripe. */
    const int fade = sx(60) < H ? sx(60) : H;
    for (int y = H - fade; y < H; ++y) {
        const int a = 153 * (y - (H - fade)) / fade; /* 0..153 of 255 */
        for (int x = 0; x < W; ++x) {
            unsigned char *o = out + ((size_t)y * W + x) * 4;
            o[0] = (unsigned char)(o[0] + ((int)GetBValue(C_BACKGROUND) - o[0]) * a / 255);
            o[1] = (unsigned char)(o[1] + ((int)GetGValue(C_BACKGROUND) - o[1]) * a / 255);
            o[2] = (unsigned char)(o[2] + ((int)GetRValue(C_BACKGROUND) - o[2]) * a / 255);
        }
    }
    BITMAPINFO info = {.bmiHeader = {.biSize = sizeof(BITMAPINFOHEADER), .biWidth = W, .biHeight = -H, .biPlanes = 1,
                                     .biBitCount = 32, .biCompression = BI_RGB}};
    void *bits = NULL;
    banner_art = CreateDIBSection(NULL, &info, DIB_RGB_COLORS, &bits, NULL, 0);
    if (banner_art && bits) { memcpy(bits, out, (size_t)W * H * 4); banner_art_w = W; banner_art_h = H; }
    else if (banner_art) { DeleteObject(banner_art); banner_art = NULL; }
    free(out); free(pixels);
    if (converter) converter->lpVtbl->Release(converter);
    if (scaler) scaler->lpVtbl->Release(scaler);
    if (frame) frame->lpVtbl->Release(frame);
    if (decoder) decoder->lpVtbl->Release(decoder);
    if (factory) factory->lpVtbl->Release(factory);
}
/* Launcher updates (the strip and the Updates row): see update_ui. */
enum { UPDATE_IDLE, UPDATE_CHECKING, UPDATE_NEWEST, UPDATE_AVAILABLE, UPDATE_CHECK_FAILED, UPDATE_DOWNLOADING, UPDATE_FAILED };
static int update_state;
static wchar_t update_tag[64], update_page[512];
static void paint_window(HDC dc, RECT client) {
    fill(dc, client, C_BACKGROUND);
    SetBkMode(dc, TRANSPARENT);
    /* The art (banner_load). */
    const int art_h = sx(ART_H);
    if (banner_art) {
        HDC art = CreateCompatibleDC(dc); HGDIOBJ old = SelectObject(art, banner_art);
        BitBlt(dc, 0, 0, banner_art_w, banner_art_h, art, 0, 0, SRCCOPY);
        SelectObject(art, old); DeleteDC(art);
    } else fill(dc, (RECT){0, 0, client.right, art_h}, C_GOLD);
#ifdef UFC3_DIAGNOSTIC_PACKAGE
    { RECT t = {sx(28), sx(12), client.right - sx(28), sx(32)}; SelectObject(dc, ui_font); SetTextColor(dc, HEX(0xFFFFFF));
      DrawTextW(dc, L"Windows diagnostic test: write windows + audit forced, data in diagnostic-data", -1, &t, DT_SINGLELINE | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS); }
#endif
    /* The header: NHL 19 and PC PORT on the left; the launcher version with the game line under
     * it on the right. */
    RECT t = {sx(28), sx(HEADER_TOP + 12), sx(460), sx(HEADER_TOP + 42)};
    SelectObject(dc, font_title); SetTextColor(dc, C_TITLE);
    DrawTextW(dc, L"NHL 19", -1, &t, DT_SINGLELINE | DT_LEFT | DT_BOTTOM | DT_NOPREFIX);
    RECT measure = t; DrawTextW(dc, L"NHL 19", -1, &measure, DT_SINGLELINE | DT_LEFT | DT_NOPREFIX | DT_CALCRECT);
    t.left += measure.right - measure.left + sx(12); t.bottom -= sx(4);
    SelectObject(dc, font_small); SetTextColor(dc, C_TEXT_DIM);
    DrawTextW(dc, L"PC PORT", -1, &t, DT_SINGLELINE | DT_LEFT | DT_BOTTOM | DT_NOPREFIX);
    char version[256]; read_version(version, sizeof(version));
    wchar_t line[128]; _snwprintf(line, 128, L"Launcher %hs", version); line[127] = 0;
    t = (RECT){sx(380), sx(HEADER_TOP + 12), sx(PAGE_R), sx(HEADER_TOP + 29)};
    DrawTextW(dc, line, -1, &t, DT_SINGLELINE | DT_RIGHT | DT_NOPREFIX | DT_END_ELLIPSIS);
    t = (RECT){sx(380), sx(HEADER_TOP + 29), sx(PAGE_R), sx(HEADER_TOP + 46)};
    DrawTextW(dc, L"NHL 19 \x00B7 CUSA11126 / CUSA11116 \x00B7 update 1.60 \x00B7 your own dump required", -1, &t,
              DT_SINGLELINE | DT_RIGHT | DT_NOPREFIX | DT_END_ELLIPSIS);
    /* The update strip: an arrow, the news, then What's new and Update and restart (buttons). */
    if (body_shift) {
        RECT s = {sx(28), sx(STRIP_TOP), sx(PAGE_R), sx(STRIP_TOP + STRIP_H)};
        rounded(dc, s, C_STRIP, C_GOLD_LIGHT, 1, sx(12));
        HPEN pen = CreatePen(PS_SOLID, sx(2), C_GOLD_LIGHT); HGDIOBJ old = SelectObject(dc, pen);
        const int ax = sx(46), top = sx(STRIP_TOP + 12);
        MoveToEx(dc, ax, top, NULL); LineTo(dc, ax, top + sx(11));
        const POINT head[] = {{ax - sx(5), top + sx(6)}, {ax, top + sx(11)}, {ax + sx(5), top + sx(6)}};
        Polyline(dc, head, 3);
        MoveToEx(dc, ax - sx(6), top + sx(16), NULL); LineTo(dc, ax + sx(7), top + sx(16));
        SelectObject(dc, old); DeleteObject(pen);
        wchar_t headline[96], detail[192];
        _snwprintf(headline, 96, L"%ls is out.", update_tag); headline[95] = 0;
        wcscpy(detail, update_state == UPDATE_DOWNLOADING ? L"Downloading. The launcher restarts when it's ready."
                       : update_state == UPDATE_FAILED ? L"The update failed and nothing was changed. The Log tab says why."
                                                       : L"Updating keeps your settings, saves and shader cache.");
        RECT h = {sx(64), s.top, sx(620), s.bottom};
        SelectObject(dc, font_strip); SetTextColor(dc, C_GOLD_LIGHT);
        DrawTextW(dc, headline, -1, &h, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX);
        RECT m = h; DrawTextW(dc, headline, -1, &m, DT_SINGLELINE | DT_LEFT | DT_NOPREFIX | DT_CALCRECT);
        h.left += m.right - m.left + sx(6);
        SelectObject(dc, ui_font); SetTextColor(dc, C_STRIP_TEXT);
        DrawTextW(dc, detail, -1, &h, DT_SINGLELINE | DT_LEFT | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    /* The page under the tabs: navy with a border, square at the top (the tabs sit on it), and a
     * small orange arrow under the selected tab. */
    const RECT page = {sx(PAGE_X), sx(PAGE_TOP + body_shift), sx(PAGE_R), sx(PAGE_BOTTOM + body_shift)};
    const int corner = sx(8);
    rounded(dc, page, C_PANEL, C_BORDER, 1, sx(12));
    fill(dc, (RECT){page.left + 1, page.top + 1, page.right - 1, page.top + corner}, C_PANEL);
    fill(dc, (RECT){page.left, page.top, page.right, page.top + 1}, C_BORDER);
    fill(dc, (RECT){page.left, page.top, page.left + 1, page.top + corner}, C_BORDER);
    fill(dc, (RECT){page.right - 1, page.top, page.right, page.top + corner}, C_BORDER);
    if (tab_buttons[current_tab]) {
        RECT tr; GetWindowRect(tab_buttons[current_tab], &tr); MapWindowPoints(NULL, main_window, (POINT *)&tr, 2);
        const int cx = (tr.left + tr.right) / 2, a = sx(7);
        const POINT caret[3] = {{cx - a, page.top}, {cx + a, page.top}, {cx, page.top + a}};
        HBRUSH brush = CreateSolidBrush(C_CARET);
        HGDIOBJ old_brush = SelectObject(dc, brush), old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
        Polygon(dc, caret, 3);
        SelectObject(dc, old_brush); SelectObject(dc, old_pen); DeleteObject(brush);
    }
}
/* Owner-drawn buttons: Play (orange, navy ink), Stop (orange outline), Update and restart (gold),
 * What's new (a link) and the others (navy, an orange edge, gold on hover). */
static void draw_button(const DRAWITEMSTRUCT *d) {
    const int id = (int)d->CtlID;
    HDC dc = d->hDC; RECT r = d->rcItem;
    const int enabled = !(d->itemState & ODS_DISABLED), pressed = (d->itemState & ODS_SELECTED) != 0, hot = enabled && hot_window == d->hwndItem;
    const int on_strip = id == ID_UPD_APPLY || id == ID_UPD_NOTES, in_footer = id == ID_PLAY || id == ID_STOP || id == ID_STEAM || id == ID_DARK || id == ID_SUN || id == ID_MOON;
    fill(dc, r, on_strip ? C_STRIP : in_footer ? C_BACKGROUND : C_PANEL);
    wchar_t text[128]; GetWindowTextW(d->hwndItem, text, COUNT(text));
    SetBkMode(dc, TRANSPARENT);
    const int focus = (d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT);
    if (id == ID_SUN || id == ID_MOON) {
        /* The theme's icons: orange for the theme in use, dim for the other (gold on hover). */
        const int moon = id == ID_MOON, active = checked(ID_DARK) == moon;
        const COLORREF ink = hot ? C_GOLD_LIGHT : active ? C_GOLD : C_TEXT_DIM;
        const int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        if (!moon) {
            HPEN pen = CreatePen(PS_SOLID, sx(2), ink); HGDIOBJ old_pen = SelectObject(dc, pen), old_brush = SelectObject(dc, GetStockObject(NULL_BRUSH));
            const int c = sx(4); Ellipse(dc, cx - c, cy - c, cx + c + 1, cy + c + 1);
            static const signed char ray[8][2] = {{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}};
            for (int i = 0; i < 8; ++i) { /* 6.5..9 from the centre (diagonals scaled by 1/sqrt 2) */
                const int a = i % 2 ? sx(5) : sx(7), b = i % 2 ? sx(7) : sx(9);
                MoveToEx(dc, cx + ray[i][0] * a, cy + ray[i][1] * a, NULL); LineTo(dc, cx + ray[i][0] * b, cy + ray[i][1] * b);
            }
            SelectObject(dc, old_pen); SelectObject(dc, old_brush); DeleteObject(pen);
        } else {
            /* A crescent: a disc, then a disc of the background over its upper right. */
            const int rr = sx(8), o = sx(5);
            HBRUSH full = CreateSolidBrush(ink), cut = CreateSolidBrush(C_BACKGROUND);
            HGDIOBJ old_pen = SelectObject(dc, GetStockObject(NULL_PEN)), old_brush = SelectObject(dc, full);
            Ellipse(dc, cx - rr, cy - rr, cx + rr + 1, cy + rr + 1);
            SelectObject(dc, cut); Ellipse(dc, cx - rr + o, cy - rr - o / 2, cx + rr + o + 1, cy + rr - o / 2 + 1);
            SelectObject(dc, old_pen); SelectObject(dc, old_brush); DeleteObject(full); DeleteObject(cut);
        }
        return;
    }
    if (id >= 100 && id < ID_LAST && is_check[id - 100]) {
        /* A switch: a track with its knob, at the left of the control column (orange when on). */
        const int on = check_state[id - 100], tw = sx(46), th = sx(26), top = r.top + (r.bottom - r.top - th) / 2;
        const RECT track = {r.left, top, r.left + tw, top + th};
        rounded(dc, track, on ? (enabled ? C_GOLD : C_BORDER) : C_INPUT, on ? (enabled ? C_GOLD : C_BORDER) : hot ? C_GOLD_LIGHT : C_BORDER, 1, th);
        const int knob = sx(18), kx = on ? track.right - sx(4) - knob : track.left + sx(4), ky = top + (th - knob) / 2;
        HBRUSH brush = CreateSolidBrush(on ? (enabled ? C_NAVY_INK : C_TEXT_DIM) : enabled ? C_TEXT_OFF : C_BORDER);
        HGDIOBJ old_brush = SelectObject(dc, brush), old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
        Ellipse(dc, kx, ky, kx + knob + 1, ky + knob + 1);
        SelectObject(dc, old_brush); SelectObject(dc, old_pen); DeleteObject(brush);
        if (focus) { RECT f = track; InflateRect(&f, sx(3), sx(3)); DrawFocusRect(dc, &f); }
        return;
    }
    if (id == ID_UPD_NOTES) {
        SelectObject(dc, ui_font); SetTextColor(dc, hot ? C_GOLD_LIGHT : C_TEXT_SOFT);
        DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
        RECT u = r; DrawTextW(dc, text, -1, &u, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
        const int x = r.left + (r.right - r.left - (u.right - u.left)) / 2, y = r.top + (r.bottom - r.top + (u.bottom - u.top)) / 2;
        fill(dc, (RECT){x, y - sx(1), x + u.right - u.left, y}, hot ? C_GOLD_LIGHT : C_TEXT_SOFT);
        if (focus) { RECT f = r; InflateRect(&f, -sx(2), -sx(2)); DrawFocusRect(dc, &f); }
        return;
    }
    COLORREF face, border, ink; int width = 1; HFONT font = ui_font;
    if (id == ID_PLAY) {
        face = !enabled ? C_BORDER : pressed || hot ? C_TAB_ON : C_GOLD;
        border = !enabled ? C_BORDER : face; ink = enabled ? C_NAVY_INK : C_TEXT_DIM; font = font_action;
    } else if (id == ID_STOP) {
        face = !enabled ? C_BACKGROUND : pressed ? C_BORDER : hot ? C_PANEL : C_BACKGROUND;
        border = enabled ? C_GOLD : C_BORDER; ink = enabled ? C_TAB_ON : C_TEXT_OFF; width = sx(2); font = font_action;
    } else if (id == ID_UPD_APPLY) {
        face = !enabled ? C_BORDER : pressed ? HEX(0xE09A10) : hot ? HEX(0xFFC24A) : C_GOLD_LIGHT;
        border = face; ink = enabled ? C_ON_GOLD : C_TEXT_DIM; font = font_seg;
    } else {
        face = !enabled ? C_PANEL : pressed ? C_INPUT : hot ? C_BUTTON_HOT : C_BUTTON;
        border = !enabled ? C_BORDER : hot ? C_GOLD_LIGHT : C_GOLD; ink = !enabled ? C_TEXT_OFF : hot ? C_GOLD_LIGHT : C_BUTTON_TEXT;
        font = font_seg;
    }
    rounded(dc, r, face, border, width, sx(8));
    SelectObject(dc, font); SetTextColor(dc, ink);
    DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    if (focus) { RECT f = r; InflateRect(&f, -sx(4), -sx(4)); DrawFocusRect(dc, &f); }
}
/* A tab: a box with rounded top corners standing on the page; the selected one orange with navy
 * text (the page paints a small arrow under it). */
static void draw_tab(const DRAWITEMSTRUCT *d, int tab) {
    HDC dc = d->hDC; RECT r = d->rcItem;
    const int on = tab == current_tab, hot = hot_window == d->hwndItem;
    fill(dc, r, C_BACKGROUND);
    rounded(dc, (RECT){r.left, r.top, r.right, r.bottom + sx(8)}, on ? C_TAB_ON : C_PANEL, on ? C_TAB_ON : hot ? C_GOLD_LIGHT : C_BORDER, 1, sx(8));
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, font_name); SetTextColor(dc, on ? C_NAVY_INK : hot ? C_TEXT : C_TEXT_SOFT);
    DrawTextW(dc, tab_names[tab], -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT)) { RECT f = r; InflateRect(&f, -sx(4), -sx(4)); DrawFocusRect(dc, &f); }
}
/* ---- horizontal option selectors: < value >, three owner-drawn buttons in one rounded box ----
 * A selector mirrors a combo box (the choice is its selection; a step sends CBN_SELCHANGE as the
 * list would) or a check box (two choices: unchecked / checked). The combo box or check box stays,
 * hidden: settings, set_running and the rest read and enable it as before; hos_refresh follows.
 * The arrows step through the choices and wrap; a click on the value steps forward. */
typedef struct { int bound, is_check, count, a_px, b_px; const wchar_t *const *labels; HWND part[3]; } Hos;
static Hos hoses[16]; static int hos_count;
static int hos_value(const Hos *h) {
    const int v = h->is_check ? checked(h->bound) : (int)SendMessageW(control(h->bound), CB_GETCURSEL, 0, 0);
    return v < 0 ? 0 : v >= h->count ? h->count - 1 : v;
}
static void hos_refresh(void) {
    for (int g = 0; g < hos_count; ++g) {
        const Hos *h = &hoses[g];
        const int enabled = IsWindowEnabled(control(h->bound)) != 0;
        set_text(h->part[1], h->labels[hos_value(h)]); /* what a screen reader says */
        for (int p = 0; p < 3; ++p) {
            if ((IsWindowEnabled(h->part[p]) != 0) != enabled) EnableWindow(h->part[p], enabled);
            InvalidateRect(h->part[p], NULL, FALSE);
        }
    }
}
static void draw_hos(const DRAWITEMSTRUCT *d, int g, int part) {
    const Hos *h = &hoses[g];
    HDC dc = d->hDC; RECT r = d->rcItem;
    const int enabled = IsWindowEnabled(control(h->bound)) != 0, hot = enabled && part != 1 && hot_window == d->hwndItem;
    /* The whole selector's box in this button's coordinates; the button shows its own part of it. */
    const int cap = sx(CAP_W), w = h->b_px - h->a_px, offset = part == 0 ? 0 : part == 1 ? cap : w - cap;
    const RECT box = {r.left - offset, r.top, r.left - offset + w, r.bottom};
    fill(dc, r, C_PANEL);
    SetBkMode(dc, TRANSPARENT);
    if (part == 1) {
        rounded(dc, box, C_INPUT, C_BORDER, 1, sx(8));
        SelectObject(dc, font_seg); SetTextColor(dc, enabled ? C_TEXT : C_TEXT_OFF);
        DrawTextW(dc, h->labels[hos_value(h)], -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
        return;
    }
    rounded(dc, box, hot ? C_BUTTON_HOT : C_BUTTON, C_BORDER, 1, sx(8));
    const int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, aw = sx(4), ah = sx(5);
    const POINT left[3] = {{cx + aw, cy - ah}, {cx + aw, cy + ah}, {cx - aw, cy}};
    const POINT right[3] = {{cx - aw, cy - ah}, {cx - aw, cy + ah}, {cx + aw, cy}};
    HBRUSH brush = CreateSolidBrush(!enabled ? C_TEXT_OFF : hot ? C_GOLD_LIGHT : C_ARROW);
    HGDIOBJ old_brush = SelectObject(dc, brush), old_pen = SelectObject(dc, GetStockObject(NULL_PEN));
    Polygon(dc, part == 0 ? left : right, 3);
    SelectObject(dc, old_brush); SelectObject(dc, old_pen); DeleteObject(brush);
    if ((d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT)) { RECT f = r; InflateRect(&f, -sx(3), -sx(3)); DrawFocusRect(dc, &f); }
}
/* Hover for the owner-drawn buttons. */
static LRESULT CALLBACK hover_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR data_unused) {
    (void)data_unused;
    if (message == WM_MOUSEMOVE && hot_window != window) {
        HWND previous = hot_window; hot_window = window;
        TRACKMOUSEEVENT track = {.cbSize = sizeof(track), .dwFlags = TME_LEAVE, .hwndTrack = window};
        TrackMouseEvent(&track);
        if (previous) InvalidateRect(previous, NULL, FALSE);
        InvalidateRect(window, NULL, FALSE);
    } else if (message == WM_MOUSELEAVE && hot_window == window) { hot_window = NULL; InvalidateRect(window, NULL, FALSE); }
    else if (message == WM_NCDESTROY) RemoveWindowSubclass(window, hover_proc, id);
    return DefSubclassProc(window, message, wparam, lparam);
}
/* The window's controls, at 96 DPI. */
static HWND note(const wchar_t *text, int x, int y, int w, int h) {
    HWND n = make(L"STATIC", text, SS_NOPREFIX, x, y, w, h, 0);
    SendMessageW(n, WM_SETFONT, (WPARAM)font_small, TRUE);
    if (note_count < COUNT(notes)) notes[note_count++] = n;
    return n;
}
static HWND button(const wchar_t *text, int x, int y, int w, int h, int id) {
    HWND b = make(L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, x, y, w, h, id);
    SetWindowSubclass(b, hover_proc, (UINT_PTR)id, 0);
    return b;
}
static HWND checkbox(const wchar_t *text, int x, int y, int w, int id) { is_check[id - 100] = 1; return button(text, x, y, w, 22, id); }
static HWND combo(int x, int y, int w, int id, int editable) {
    HWND c = make(L"COMBOBOX", L"", (editable ? CBS_DROPDOWN | CBS_AUTOHSCROLL : CBS_DROPDOWNLIST) | WS_VSCROLL | WS_TABSTOP, x, y, w, 300, id);
    field_theme(c);
    return c;
}
static HWND edit(const wchar_t *text, int x, int y, int w, int id) {
    HWND e = make(L"EDIT", text, WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, x, y, w, 24, id);
    field_theme(e);
    return e;
}
/* A selector at x, y, w wide (96 DPI) for bound (see Hos). */
static void hos_at(int bound, int is_check, int x, int y, int w, int count, const wchar_t *const *labels) {
    if (hos_count >= COUNT(hoses)) return;
    if (!control(bound)) hidden(is_check ? checkbox(L"", 0, 0, 10, bound) : combo(0, 0, 10, bound, 0));
    Hos *h = &hoses[hos_count];
    h->bound = bound; h->is_check = is_check; h->count = count; h->labels = labels;
    h->a_px = sx(x); h->b_px = sx(x + w);
    const int cap = sx(CAP_W), top = sx(y), height = sx(30);
    const int lefts[3] = {h->a_px, h->a_px + cap, h->b_px - cap}, rights[3] = {h->a_px + cap, h->b_px - cap, h->b_px};
    static const wchar_t *const names[3] = {L"Previous", L"", L"Next"};
    for (int p = 0; p < 3; ++p) {
        const int id = ID_HOS + hos_count * 4 + p;
        h->part[p] = make_px(L"BUTTON", names[p], BS_OWNERDRAW | (p != 1 ? WS_TABSTOP : 0), lefts[p], top, rights[p] - lefts[p], height, id);
        SetWindowSubclass(h->part[p], hover_proc, (UINT_PTR)id, 0);
    }
    ++hos_count;
}
static void hos_step(int g, int delta) {
    if (g < 0 || g >= hos_count) return;
    const Hos *h = &hoses[g];
    const int v = (hos_value(h) + delta + h->count) % h->count;
    if (h->is_check) {
        set_checked(h->bound, v);
    } else {
        SendMessageW(control(h->bound), CB_SETCURSEL, (WPARAM)v, 0);
        SendMessageW(main_window, WM_COMMAND, MAKEWPARAM(h->bound, CBN_SELCHANGE), (LPARAM)control(h->bound));
    }
    hos_refresh();
}
/* Building a page: column() starts the left or right column, section() adds an orange heading
 * (18 below the section before it), field() a row with its right-aligned name and returns the top
 * of its 30 high control, at FIELD_X(), FIELD_W wide. */
static int col_x, col_y, col_used;
static HWND field_label;
static void page_begin(int tab) { building_tab = tab; }
static void column(int right) { col_x = right ? COL_R : COL_L; col_y = CONTENT_TOP; col_used = 0; }
static int FIELD_X(void) { return col_x + FIELD_DX; }
static HWND section(const wchar_t *title) {
    if (col_used) col_y += 18;
    HWND h = make(L"STATIC", title, SS_NOPREFIX, col_x + 4, col_y, COL_W - 4, 24, 0);
    SendMessageW(h, WM_SETFONT, (WPARAM)font_section, TRUE);
    if (heading_count < COUNT(headings)) headings[heading_count++] = h;
    col_y += 24 + 8; col_used = 1;
    return h;
}
static int field(const wchar_t *name) {
    field_label = make(L"STATIC", name, SS_RIGHT | SS_CENTERIMAGE | SS_NOPREFIX, col_x, col_y, LABEL_W, ROW_H, 0);
    SendMessageW(field_label, WM_SETFONT, (WPARAM)font_label, TRUE);
    const int y = col_y + (ROW_H - 30) / 2;
    col_y += ROW_H;
    return y;
}
/* Dim text under the last row's control (lines high), or beside a button in it. */
static HWND hint(int lines) { HWND h = note(L"", FIELD_X(), col_y - 2, FIELD_W, 16 * lines); col_y += 16 * lines + 2; return h; }
static HWND side_note(int x, int y, int w) {
    HWND n = make(L"STATIC", L"", SS_NOPREFIX | SS_CENTERIMAGE | SS_ENDELLIPSIS, x, y, w, 30, 0);
    SendMessageW(n, WM_SETFONT, (WPARAM)font_small, TRUE);
    if (note_count < COUNT(notes)) notes[note_count++] = n;
    return n;
}
/* An on/off switch at the start of the control column (a check box drawn as a switch). */
static void switch_at(int y, int id) { checkbox(L"", FIELD_X(), y, 46, id); SetWindowPos(control(id), NULL, 0, 0, sx(46), sx(30), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); }
static void tab_select(int tab) {
    if (tab < 0 || tab >= TAB_COUNT) return;
    current_tab = tab;
    for (HWND c = GetWindow(main_window, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        const int t = tab_of(c);
        if (t >= 0) ShowWindow(c, t == tab && !GetPropW(c, prop_off) ? SW_SHOWNA : SW_HIDE);
    }
    for (int i = 0; i < TAB_COUNT; ++i) InvalidateRect(tab_buttons[i], NULL, FALSE);
    RECT band = {0, sx(PAGE_TOP + body_shift) - scroll_y - 1, sx(CLIENT_W), sx(PAGE_TOP + body_shift + 10) - scroll_y}; /* the arrow */
    InvalidateRect(main_window, &band, FALSE);
}
static void fill_gamepads(void) {
    HWND combo = control(ID_GAMEPAD);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"Any gamepad (or the keyboard)");
    int selected = 0;
    for (int i = 0; i < gamepad_count; ++i) {
        wchar_t label[256]; _snwprintf(label, 256, L"%ls  [%.8ls]", gamepads[i].name, gamepads[i].guid); label[255] = 0;
        SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)label);
        if (!wcscmp(gamepads[i].guid, settings.gamepad)) selected = i + 1;
    }
    SendMessageW(combo, CB_SETCURSEL, selected, 0);
}

/* ---- Controls: key.<input>= / pad.<input>= lines of bbport.ini (runtime_pad.c reads them) ---- */
enum { CTL_INPUTS = 25 };
static const char *const ctl_inputs[CTL_INPUTS] = {
    "cross", "circle", "square", "triangle", "l1", "r1", "l2", "r2", "l3", "r3", "options", "touchpad",
    "touchpad_right", "up", "down", "left", "right", "move_up", "move_down", "move_left", "move_right",
    "look_up", "look_down", "look_left", "look_right"};
static const wchar_t *const ctl_labels[CTL_INPUTS] = {
    L"Cross (X)", L"Circle", L"Square", L"Triangle", L"L1", L"R1", L"L2", L"R2", L"L3 (left stick click)",
    L"R3 (right stick click)", L"Options", L"Touchpad (left half)", L"Touchpad (right half)", L"D-pad up",
    L"D-pad down", L"D-pad left", L"D-pad right", L"Left stick up", L"Left stick down", L"Left stick left",
    L"Left stick right", L"Right stick up", L"Right stick down", L"Right stick left", L"Right stick right"};
/* The runtime's defaults (runtime_pad.c bind_defaults), as SDL names. */
static const char *const ctl_default_keys[CTL_INPUTS] = {
    "Space", "Left Shift", "E", "Q", "1", "3", "R", "F", "Z", "C", "Return", "Tab", "Backspace",
    "I", "K", "J", "L", "W", "S", "A", "D", "Up", "Down", "Left", "Right"};
static const char *const ctl_default_pads[CTL_INPUTS] = {
    "a", "b", "x", "y", "leftshoulder", "rightshoulder", "lefttrigger", "righttrigger", "leftstick",
    "rightstick", "start", "back,touchpad", "", "dpup", "dpdown", "dpleft", "dpright"};
/* Gamepad buttons (SDL names) and what they are on Xbox / PlayStation pads. */
static const char *const ctl_pad_names[] = {
    "", "a", "b", "x", "y", "leftshoulder", "rightshoulder", "lefttrigger", "righttrigger", "leftstick",
    "rightstick", "start", "back", "guide", "touchpad", "dpup", "dpdown", "dpleft", "dpright", "misc1",
    "paddle1", "paddle2", "paddle3", "paddle4"};
static const wchar_t *const ctl_pad_labels[] = {
    L"(none)", L"A / Cross", L"B / Circle", L"X / Square", L"Y / Triangle", L"LB / L1", L"RB / R1",
    L"LT / L2", L"RT / R2", L"Left stick click", L"Right stick click", L"Start / Options", L"Back / Share",
    L"Guide / PS", L"Touchpad click", L"D-pad up", L"D-pad down", L"D-pad left", L"D-pad right",
    L"Misc (Share / Capture)", L"Paddle 1", L"Paddle 2", L"Paddle 3", L"Paddle 4"};
static char ctl_keys[CTL_INPUTS][64], ctl_pads[CTL_INPUTS][64];
static HWND ctl_window, ctl_key_buttons[CTL_INPUTS], ctl_pad_combos[CTL_INPUTS];
static int ctl_capture = -1; /* the row waiting for a key */
enum { ID_CTL_KEY = 2000, ID_CTL_PAD = 2100, ID_CTL_SAVE = 2200, ID_CTL_DEFAULTS, ID_CTL_CANCEL };

static void ctl_show_key(int row) {
    wchar_t text[96];
    if (ctl_capture == row) wcscpy(text, L"Press a key... (Esc: cancel, Delete: none)");
    else if (!ctl_keys[row][0]) wcscpy(text, L"(none)");
    else { MultiByteToWideChar(CP_UTF8, 0, ctl_keys[row], -1, text, 96); }
    SetWindowTextW(ctl_key_buttons[row], text);
}
static void ctl_show_pad(int row) {
    if (row >= 17) return;
    int selected = 0;
    char first[64]; snprintf(first, sizeof(first), "%s", ctl_pads[row]);
    char *comma = strchr(first, ','); if (comma) *comma = 0;
    for (int i = 0; i < COUNT(ctl_pad_names); ++i) if (!_stricmp(first, ctl_pad_names[i])) selected = i;
    SendMessageW(ctl_pad_combos[row], CB_SETCURSEL, selected, 0);
}
static void ctl_load(int defaults) {
    for (int i = 0; i < CTL_INPUTS; ++i) {
        char key[64];
        snprintf(key, sizeof(key), "key.%s", ctl_inputs[i]);
        const char *k = defaults ? NULL : ini_value(key);
        snprintf(ctl_keys[i], sizeof(ctl_keys[i]), "%s", k ? k : ctl_default_keys[i]);
        snprintf(key, sizeof(key), "pad.%s", ctl_inputs[i]);
        const char *p = (defaults || i >= 17) ? NULL : ini_value(key);
        snprintf(ctl_pads[i], sizeof(ctl_pads[i]), "%s", p ? p : (i < 17 ? ctl_default_pads[i] : ""));
    }
}
static void ctl_save(void) {
    for (int i = 0; i < CTL_INPUTS; ++i) {
        char key[64];
        snprintf(key, sizeof(key), "key.%s", ctl_inputs[i]); ini_set(key, ctl_keys[i]);
        if (i < 17) { snprintf(key, sizeof(key), "pad.%s", ctl_inputs[i]); ini_set(key, ctl_pads[i]); }
    }
    logw(L"Controls saved to bbport.ini\n");
}
/* A Windows key press as SDL's scancode name (SDL_GetScancodeFromName in runtime_pad.c). */
static int vk_to_sdl_name(WPARAM vk, LPARAM lparam, char *out, size_t n) {
    const int extended = (lparam >> 24) & 1, scan = (lparam >> 16) & 0xff;
    if (vk >= 'A' && vk <= 'Z') { snprintf(out, n, "%c", (int)vk); return 1; }
    if (vk >= '0' && vk <= '9') { snprintf(out, n, "%c", (int)vk); return 1; }
    if (vk >= VK_F1 && vk <= VK_F12) { snprintf(out, n, "F%d", (int)(vk - VK_F1 + 1)); return 1; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { snprintf(out, n, "Keypad %d", (int)(vk - VK_NUMPAD0)); return 1; }
    const char *name = NULL;
    switch (vk) {
    case VK_SPACE: name = "Space"; break;
    case VK_RETURN: name = extended ? "Keypad Enter" : "Return"; break;
    case VK_TAB: name = "Tab"; break;
    case VK_BACK: name = "Backspace"; break;
    case VK_SHIFT: name = scan == 0x36 ? "Right Shift" : "Left Shift"; break;
    case VK_CONTROL: name = extended ? "Right Ctrl" : "Left Ctrl"; break;
    case VK_MENU: name = extended ? "Right Alt" : "Left Alt"; break;
    case VK_UP: name = "Up"; break;
    case VK_DOWN: name = "Down"; break;
    case VK_LEFT: name = "Left"; break;
    case VK_RIGHT: name = "Right"; break;
    case VK_HOME: name = "Home"; break;
    case VK_END: name = "End"; break;
    case VK_PRIOR: name = "PageUp"; break;
    case VK_NEXT: name = "PageDown"; break;
    case VK_INSERT: name = "Insert"; break;
    case VK_CAPITAL: name = "CapsLock"; break;
    case VK_OEM_COMMA: name = ","; break;
    case VK_OEM_PERIOD: name = "."; break;
    case VK_OEM_MINUS: name = "-"; break;
    case VK_OEM_PLUS: name = "="; break;
    case VK_OEM_1: name = ";"; break;
    case VK_OEM_2: name = "/"; break;
    case VK_OEM_3: name = "`"; break;
    case VK_OEM_4: name = "["; break;
    case VK_OEM_5: name = "\\"; break;
    case VK_OEM_6: name = "]"; break;
    case VK_OEM_7: name = "'"; break;
    case VK_MULTIPLY: name = "Keypad *"; break;
    case VK_ADD: name = "Keypad +"; break;
    case VK_SUBTRACT: name = "Keypad -"; break;
    case VK_DIVIDE: name = "Keypad /"; break;
    case VK_DECIMAL: name = "Keypad ."; break;
    }
    if (!name) return 0;
    snprintf(out, n, "%s", name);
    return 1;
}
/* Called from the message loop: the key for the row waiting for one. */
static int ctl_capture_key(const MSG *msg) {
    if (ctl_capture < 0 || (msg->message != WM_KEYDOWN && msg->message != WM_SYSKEYDOWN)) return 0;
    const int row = ctl_capture;
    if (msg->wParam == VK_ESCAPE) { ctl_capture = -1; ctl_show_key(row); return 1; }
    if (msg->wParam == VK_DELETE) { ctl_keys[row][0] = 0; ctl_capture = -1; ctl_show_key(row); return 1; }
    char name[64];
    if (!vk_to_sdl_name(msg->wParam, msg->lParam, name, sizeof(name))) return 1; /* not bindable: keep waiting */
    for (int i = 0; i < CTL_INPUTS; ++i) /* one input per key: the old owner is cleared */
        if (i != row && !_stricmp(ctl_keys[i], name)) { ctl_keys[i][0] = 0; ctl_show_key(i); }
    snprintf(ctl_keys[row], sizeof(ctl_keys[row]), "%s", name);
    ctl_capture = -1;
    ctl_show_key(row);
    return 1;
}
static HWND ctl_make(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id) {
    HWND h_wnd = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, sx(x), sx(y), sx(w), sx(h), ctl_window,
                                 (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(h_wnd, WM_SETFONT, (WPARAM)ui_font, TRUE);
    return h_wnd;
}
static void ctl_refresh(void) { for (int i = 0; i < CTL_INPUTS; ++i) { ctl_show_key(i); ctl_show_pad(i); } }
static LRESULT CALLBACK ctl_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_COMMAND: {
        const int id = LOWORD(wparam);
        if (id >= ID_CTL_KEY && id < ID_CTL_KEY + CTL_INPUTS) {
            const int previous = ctl_capture;
            ctl_capture = id - ID_CTL_KEY;
            if (previous >= 0) ctl_show_key(previous);
            ctl_show_key(ctl_capture);
        } else if (id >= ID_CTL_PAD && id < ID_CTL_PAD + 17 && HIWORD(wparam) == CBN_SELCHANGE) {
            const int row = id - ID_CTL_PAD;
            const int sel = (int)SendMessageW(ctl_pad_combos[row], CB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < COUNT(ctl_pad_names)) snprintf(ctl_pads[row], sizeof(ctl_pads[row]), "%s", ctl_pad_names[sel]);
        } else if (id == ID_CTL_DEFAULTS) { ctl_capture = -1; ctl_load(1); ctl_refresh(); }
        else if (id == ID_CTL_SAVE) { ctl_capture = -1; ctl_save(); DestroyWindow(window); }
        else if (id == ID_CTL_CANCEL) { ctl_capture = -1; DestroyWindow(window); }
        return 0;
    }
    case WM_CLOSE: ctl_capture = -1; DestroyWindow(window); return 0;
    case WM_DESTROY: ctl_window = NULL; EnableWindow(main_window, TRUE); SetForegroundWindow(main_window); return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
static void controls_open(void) {
    if (ctl_window) { SetForegroundWindow(ctl_window); return; }
    static int registered;
    if (!registered) {
        WNDCLASSW wc = {.lpfnWndProc = ctl_proc, .hInstance = GetModuleHandleW(NULL), .hCursor = LoadCursorW(NULL, IDC_ARROW),
                        .hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1), .lpszClassName = L"NHL19NativeControls"};
        RegisterClassW(&wc);
        registered = 1;
    }
    ctl_load(0);
    const int rows_h = 26, top = 40, client_w = 640, client_h = top + CTL_INPUTS * rows_h + 56;
    RECT r = {0, 0, sx(client_w), sx(client_h)};
    AdjustWindowRect(&r, WS_CAPTION | WS_SYSMENU, FALSE);
    ctl_window = CreateWindowExW(WS_EX_DLGMODALFRAME, L"NHL19NativeControls", L"Controls", WS_CAPTION | WS_SYSMENU | WS_POPUP,
                                 CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, main_window, NULL,
                                 GetModuleHandleW(NULL), NULL);
    if (!ctl_window) return;
    ctl_make(L"STATIC", L"Keyboard: click a key box, then press the key. Gamepad: pick a button. The keyboard and a "
                        L"gamepad work together.", 0, 12, 8, 616, 30, 0);
    for (int i = 0; i < CTL_INPUTS; ++i) {
        const int y = top + i * rows_h;
        ctl_make(L"STATIC", ctl_labels[i], SS_CENTERIMAGE, 12, y, 180, 22, 0);
        ctl_key_buttons[i] = ctl_make(L"BUTTON", L"", BS_PUSHBUTTON, 196, y, 230, 22, ID_CTL_KEY + i);
        if (i < 17) {
            ctl_pad_combos[i] = ctl_make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 436, y, 192, 300, ID_CTL_PAD + i);
            for (int k = 0; k < COUNT(ctl_pad_labels); ++k) SendMessageW(ctl_pad_combos[i], CB_ADDSTRING, 0, (LPARAM)ctl_pad_labels[k]);
        } else ctl_make(L"STATIC", L"(gamepad: the stick itself)", SS_CENTERIMAGE, 436, y, 192, 22, 0);
    }
    const int by = top + CTL_INPUTS * rows_h + 14;
    ctl_make(L"BUTTON", L"Defaults", BS_PUSHBUTTON, 12, by, 110, 30, ID_CTL_DEFAULTS);
    ctl_make(L"BUTTON", L"Save", BS_DEFPUSHBUTTON, 400, by, 110, 30, ID_CTL_SAVE);
    ctl_make(L"BUTTON", L"Cancel", BS_PUSHBUTTON, 518, by, 110, 30, ID_CTL_CANCEL);
    ctl_refresh();
    EnableWindow(main_window, FALSE);
    ShowWindow(ctl_window, SW_SHOW);
}

/* The window into the settings; patch switches go to bbport.ini when they changed. */
static HWND join_label, host_label, tools_heading, tools_label, gamepads_note, update_note;
static void online_controls(void) {
    /* NHL 19 online (docs/nhl19-online.md): Offline, Join a host's server, Host one here, or Overtime
     * online. Overtime puts the ShadNet ID and password in the Join / Host address rows and Discord
     * in place of the host tools. */
    EnableWindow(control(ID_MODE), !running);
    const int mode = clampi((int)SendMessageW(control(ID_MODE), CB_GETCURSEL, 0, 0), COUNT(online_mode_names));
    const int overtime = mode == ONLINE_OVERTIME;
    EnableWindow(control(ID_ONLINE), !running && mode == ONLINE_JOIN);
    EnableWindow(control(ID_HOST), !running && mode == ONLINE_HOST);
    EnableWindow(control(ID_HOSTSCAN), !running && mode == ONLINE_HOST);
    EnableWindow(control(ID_COPYHOST), mode == ONLINE_HOST);
    EnableWindow(control(ID_SHADNET_ID), !running);
    EnableWindow(control(ID_SHADNET_PASSWORD), !running);
    show_item(control(ID_ONLINE), !overtime);
    show_item(control(ID_HOST), !overtime);
    show_item(control(ID_SHADNET_ID), overtime);
    show_item(control(ID_SHADNET_PASSWORD), overtime);
    show_item(control(ID_HOSTSCAN), !overtime);
    show_item(control(ID_COPYHOST), !overtime);
    show_item(control(ID_DISCORD), overtime);
    set_text(join_label, overtime ? L"ShadNet ID" : L"Join address");
    set_text(host_label, overtime ? L"Password" : L"Host address");
    set_text(tools_heading, overtime ? L"Find opponents" : L"Host tools");
    set_text(tools_label, overtime ? L"Overtime" : L"Addresses");
    hos_refresh();
}
static void video_controls(void) {
    set_checked(ID_SKIPMOVIES, 0); EnableWindow(control(ID_SKIPMOVIES), FALSE); /* NHL 19: UFC 3's clip */
    hos_refresh();
}
static void gamepads_note_update(void) {
    wchar_t text[96];
    if (!gamepad_count) wcscpy(text, L"None found");
    else _snwprintf(text, 96, L"%d found", gamepad_count);
    text[95] = 0;
    set_text(gamepads_note, text);
}
/* ---- the Game folder's check: the dump's sce_sys\param.sfo (TITLE_ID, APP_VER / VERSION) ---- */
static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
/* 1: the key's text in out; 0: no such key; -1: no param.sfo there. */
static int sfo_read(const wchar_t *folder, const char *key, char *out, size_t n) {
    static unsigned char buf[65536];
    wchar_t path[PATHW]; join(path, PATHW, folder, L"sce_sys\\param.sfo");
    out[0] = 0;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return -1;
    const size_t len = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (len < 20 || memcmp(buf, "\0PSF", 4)) return 0;
    const uint32_t keys = le32(buf + 8), values = le32(buf + 12), count = le32(buf + 16);
    const size_t key_len = strlen(key);
    for (uint32_t i = 0; i < count && 20 + 16 * (size_t)(i + 1) <= len; ++i) {
        const unsigned char *e = buf + 20 + 16 * i;
        const size_t k = keys + (size_t)(e[0] | e[1] << 8), d = values + le32(e + 12), size = le32(e + 4);
        if (k + key_len + 1 > len || memcmp(buf + k, key, key_len + 1)) continue;
        if ((e[2] | e[3] << 8) != 0x0204 || d + size > len) return 0;
        size_t c = 0;
        while (c < size && c + 1 < n && buf[d + c]) { out[c] = (char)buf[d + c]; ++c; }
        out[c] = 0;
        return 1;
    }
    return 0;
}
/* The higher of APP_VER and VERSION ("01.60"); the EU 1.60 backport keeps APP_VER 01.00. */
static int sfo_version(const wchar_t *folder, char *out, size_t n) {
    char app[16], version[16];
    const int found = sfo_read(folder, "APP_VER", app, sizeof(app));
    if (found < 0) { out[0] = 0; return 0; }
    sfo_read(folder, "VERSION", version, sizeof(version));
    snprintf(out, n, "%s", strcmp(version, app) > 0 ? version : app);
    return out[0] != 0;
}
static const char *short_version(const char *v) { return v[0] == '0' && v[1] ? v + 1 : v; }
static void game_status_update(void) {
    wchar_t folder[PATHW], update[PATHW], text[320];
    GetWindowTextW(control(ID_GAME), folder, PATHW); trimw(folder);
    GetWindowTextW(control(ID_UPDATE), update, PATHW); trimw(update);
    char title[32], version[16], update_version[16];
    int kind = 0;
    if (!folder[0]) wcscpy(text, L"Your NHL 19 dump: CUSA11126 or CUSA11116.");
    else if (sfo_read(folder, "TITLE_ID", title, sizeof(title)) < 0) {
        kind = 2; wcscpy(text, L"\x25B2 No sce_sys\\param.sfo in this folder. Choose the dump's top folder.");
    } else if (strcmp(title, "CUSA11126") && strcmp(title, "CUSA11116")) {
        kind = 2; _snwprintf(text, COUNT(text), L"\x25B2 %hs isn't NHL 19. This port runs CUSA11126 or CUSA11116.", title[0] ? title : "This dump");
    } else {
        const wchar_t *region = strcmp(title, "CUSA11126") ? L"Europe" : L"North America";
        sfo_version(folder, version, sizeof(version));
        kind = 1;
        if (strcmp(version, "01.60") >= 0)
            _snwprintf(text, COUNT(text), L"\x2713 %hs (%ls) \x00B7 %hs", title, region, short_version(version));
        else if (update[0] && sfo_version(update, update_version, sizeof(update_version)) && strcmp(update_version, "01.60") >= 0)
            _snwprintf(text, COUNT(text), L"\x2713 %hs (%ls) \x00B7 %hs + update %hs", title, region,
                       short_version(version[0] ? version : "?"), short_version(update_version));
        else
            _snwprintf(text, COUNT(text), L"\x2713 %hs (%ls) \x00B7 %hs. The 1.60 update is looked for at Play.",
                       title, region, short_version(version[0] ? version : "?"));
    }
    text[COUNT(text) - 1] = 0;
    game_status_kind = kind;
    set_text(game_status_note, text);
    InvalidateRect(game_status_note, NULL, TRUE);
}
static void fill_host_addresses(void) {
    wchar_t current[256]; GetWindowTextW(control(ID_HOST), current, COUNT(current));
    if (!current[0]) wcsncpy(current, settings.host_address, COUNT(current)-1);
    local_addresses_refresh();
    SendMessageW(control(ID_HOST), CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < local_address_count; ++i)
        SendMessageW(control(ID_HOST), CB_ADDSTRING, 0, (LPARAM)local_addresses[i].label);
    if (current[0]) SetWindowTextW(control(ID_HOST), current);
    else if (local_address_count) SendMessageW(control(ID_HOST), CB_SETCURSEL, 0, 0);
}
static int copy_text(const wchar_t *text) {
    int copied = 0;
    if (!text[0] || !OpenClipboard(main_window)) return 0;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, (wcslen(text)+1)*sizeof(wchar_t));
    if (memory) {
        void *dest = GlobalLock(memory);
        if (dest) {
            memcpy(dest, text, (wcslen(text)+1)*sizeof(wchar_t)); GlobalUnlock(memory);
            EmptyClipboard(); copied = SetClipboardData(CF_UNICODETEXT, memory) != NULL;
            if (!copied) GlobalFree(memory);
        } else GlobalFree(memory);
    }
    CloseClipboard();
    return copied;
}
static void copy_host_address(void) {
    wchar_t text[256], ip[64]; GetWindowTextW(control(ID_HOST), text, COUNT(text));
    address_token(text, ip, COUNT(ip));
    copy_text(ip);
}
static void read_controls(void) {
    GetWindowTextW(control(ID_GAME), settings.game, PATHW); trimw(settings.game);
    GetWindowTextW(control(ID_UPDATE), settings.update, PATHW); trimw(settings.update);
    {
        /* The PS4 allows 16 characters; the game reads them as bytes: printable ASCII only. */
        wchar_t name[64]; GetWindowTextW(control(ID_PLAYER), name, 64); trimw(name);
        int k = 0;
        for (int i = 0; name[i] && k < 16; ++i) if (name[i] >= 0x20 && name[i] < 0x7f) settings.player[k++] = name[i];
        settings.player[k] = 0;
        SetWindowTextW(control(ID_PLAYER), settings.player);
    }
    settings.online_mode = clampi((int)SendMessageW(control(ID_MODE), CB_GETCURSEL, 0, 0), COUNT(online_mode_names));
    GetWindowTextW(control(ID_ONLINE), settings.join_address, COUNT(settings.join_address));
    trimw(settings.join_address);
    wchar_t host[256]; GetWindowTextW(control(ID_HOST), host, COUNT(host));
    address_token(host, settings.host_address, COUNT(settings.host_address));
    {
        /* A ShadNet ID: up to 16 characters, printable ASCII; the password as typed. */
        wchar_t id[64]; GetWindowTextW(control(ID_SHADNET_ID), id, 64); trimw(id);
        int k = 0;
        for (int i = 0; id[i] && k < 16; ++i) if (id[i] > 0x20 && id[i] < 0x7f) settings.shadnet_id[k++] = id[i];
        settings.shadnet_id[k] = 0;
        SetWindowTextW(control(ID_SHADNET_ID), settings.shadnet_id);
        GetWindowTextW(control(ID_SHADNET_PASSWORD), settings.shadnet_password, COUNT(settings.shadnet_password));
    }
    int sel = (int)SendMessageW(control(ID_GAMEPAD), CB_GETCURSEL, 0, 0);
    if (sel > 0 && sel <= gamepad_count) wcsncpy(settings.gamepad, gamepads[sel - 1].guid, 127); else settings.gamepad[0] = 0;
    settings.fullscreen = checked(ID_FULLSCREEN); settings.skip_movies = checked(ID_SKIPMOVIES); settings.clear_cache = checked(ID_CLEAR);
    settings.validation = checked(ID_VALIDATION); settings.frame_stats = checked(ID_STATS); settings.menu_trace = checked(ID_TRACE);
    settings.update_never = checked(ID_UPD_AUTO);
    settings.dark = checked(ID_DARK);
    if (monitor_count) { /* no list (the helper failed): the saved monitor stays */
        const int m = (int)SendMessageW(control(ID_MONITOR), CB_GETCURSEL, 0, 0);
        settings.monitor = m > 0 && m <= monitor_count ? m : 0;
        if (settings.monitor) wcsncpy(settings.monitor_name, monitors[m - 1].name, 127); else settings.monitor_name[0] = 0;
        settings.monitor_name[127] = 0;
    }
    settings.resolution = clampi((int)SendMessageW(control(ID_RESOLUTION), CB_GETCURSEL, 0, 0), COUNT(resolution_names));
    settings.fps_mode = clampi((int)SendMessageW(control(ID_FPS), CB_GETCURSEL, 0, 0), COUNT(fps_names));
    settings.present_mode = clampi((int)SendMessageW(control(ID_PRESENT), CB_GETCURSEL, 0, 0), COUNT(present_names));
    settings.upscaler = clampi((int)SendMessageW(control(ID_UPSCALER), CB_GETCURSEL, 0, 0), COUNT(upscaler_names));
    settings.sharpness = clampi((int)SendMessageW(control(ID_SHARPNESS), CB_GETCURSEL, 0, 0), COUNT(sharpness_names));
    settings.display = clampi((int)SendMessageW(control(ID_DISPLAY), CB_GETCURSEL, 0, 0), COUNT(display_names));
    settings.language = clampi((int)SendMessageW(control(ID_LANGUAGE), CB_GETCURSEL, 0, 0), COUNT(language_names));
    GetWindowTextW(control(ID_LOGDIR), settings.log_dir, PATHW); trimw(settings.log_dir);
    const int show_fps = checked(ID_SHOWFPS);
    ini_set("show_fps", show_fps ? "1" : "0"); /* written always: the game's own default is off */
    settings.show_fps = show_fps;
    settings_save();
}
static int pick_folder(const wchar_t *title, wchar_t *out_path) {
    int ok = 0;
    IFileOpenDialog *dialog = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&dialog))) {
        DWORD options = 0;
        dialog->lpVtbl->GetOptions(dialog, &options);
        dialog->lpVtbl->SetOptions(dialog, options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dialog->lpVtbl->SetTitle(dialog, title);
        if (SUCCEEDED(dialog->lpVtbl->Show(dialog, main_window))) {
            IShellItem *item = NULL;
            if (SUCCEEDED(dialog->lpVtbl->GetResult(dialog, &item))) {
                PWSTR chosen = NULL;
                if (SUCCEEDED(item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &chosen))) {
                    wcsncpy(out_path, chosen, PATHW - 1); out_path[PATHW - 1] = 0; CoTaskMemFree(chosen); ok = 1;
                }
                item->lpVtbl->Release(item);
            }
        }
        dialog->lpVtbl->Release(dialog);
    }
    return ok;
}
/* <logs>\<time>.log for a run of the game; <logs>\launcher.log while the window is open, with
 * <logs> the effective log folder (effective_log_dir). A folder that cannot be written falls
 * back to <data>\logs with a visible note. */
static void open_log_file(const wchar_t *fixed_name) {
    wchar_t logs[PATHW], log_path[PATHW];
    effective_log_dir(logs); ensure_directory(logs);
    SYSTEMTIME now; GetLocalTime(&now);
    if (fixed_name) join(log_path, PATHW, logs, fixed_name);
    else _snwprintf(log_path, PATHW, L"%ls\\%04u%02u%02u_%02u%02u%02u.log", logs, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    log_path[PATHW - 1] = 0;
    if (log_file) fclose(log_file);
    log_file = _wfopen(log_path, fixed_name ? L"ab" : L"wb");
    if (!log_file) {
        wchar_t fallback[PATHW]; join(fallback, PATHW, data, L"logs");
        if (wcscmp(fallback, logs)) {
            logw(L"Log folder \"%ls\" is not writable; ", logs);
            ensure_directory(fallback);
            if (fixed_name) join(log_path, PATHW, fallback, fixed_name);
            else _snwprintf(log_path, PATHW, L"%ls\\%04u%02u%02u_%02u%02u%02u.log", fallback, now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
            log_path[PATHW - 1] = 0;
            log_file = _wfopen(log_path, fixed_name ? L"ab" : L"wb");
            if (log_file) logw(L"the log goes to %ls instead.\n", log_path);
            else logw(L"the fallback %ls is not writable either.\n", log_path);
        }
    }
    logw(L"Log: %ls\n", log_file ? log_path : L"(not writable)");
}
static const wchar_t *const *play_extra; static int play_extra_count;
static DWORD WINAPI play_thread(LPVOID p) {
    (void)p;
    const DWORD code = play(play_extra, play_extra_count);
    PostMessageW(main_window, WM_APP_DONE, code, 0);
    return 0;
}
static void update_ui(void);
static void set_running(int on) {
    running = on;
    EnableWindow(control(ID_PLAY), !on && update_state != UPDATE_DOWNLOADING); EnableWindow(control(ID_STOP), on);
    for (int id = ID_GAME; id <= ID_LOGDIR_BROWSE; ++id) EnableWindow(control(id), !on);
    EnableWindow(control(ID_STEAM), !on);
    online_controls();
    video_controls();
    update_ui();
    hos_refresh();
}

/* ---- launcher updates: scripts\self_update.py with the bundled Python (GitHub releases) ----
 * At start (unless Advanced > Updates says Never, BB_NO_UPDATE_CHECK is set, or this is not a
 * release build) and from Check for updates: `check` in a thread. A newer release shows the update
 * strip; Update and restart runs `apply`, which downloads and verifies the release zip and leaves a
 * batch file that copies it over this folder once the launcher has closed, then starts it again.
 * The settings, saves and shader cache (data, usually %LOCALAPPDATA%) are not part of it. */
#define WM_APP_UPDATE (WM_APP + 3) /* lParam: a heap UpdateResult */
#define RELEASES_URL L"https://github.com/thegh0sts/NHL-19-PS4-PORT-WINDOWS/releases/latest"
typedef struct { int apply; DWORD code; char text[4096]; } UpdateResult;
static int update_busy;
static DWORD WINAPI update_thread(LPVOID p) {
    UpdateResult *r = calloc(1, sizeof(*r));
    if (!r) return 0;
    r->apply = (int)(INT_PTR)p;
    wchar_t *line = malloc(32768 * sizeof(wchar_t)), path[PATHW], exe[PATHW], argument[256];
    if (!line) { free(r); return 0; }
    line[0] = 0;
    append_argument(line, 32768, python); append_argument(line, 32768, L"-E"); append_argument(line, 32768, L"-s");
    join(path, PATHW, root, L"scripts\\self_update.py"); append_argument(line, 32768, path);
    if (r->apply) {
        GetModuleFileNameW(NULL, exe, PATHW);
        _snwprintf(argument, COUNT(argument), L"%lu", GetCurrentProcessId()); argument[COUNT(argument) - 1] = 0;
        append_argument(line, 32768, L"apply"); append_argument(line, 32768, root);
        append_argument(line, 32768, argument); append_argument(line, 32768, exe);
        r->code = run(line, NULL, 0, 2, 600000); /* its progress goes to the log */
    } else {
        char version[256]; read_version(version, sizeof(version));
        _snwprintf(argument, COUNT(argument), L"%hs", version); argument[COUNT(argument) - 1] = 0;
        append_argument(line, 32768, L"check"); append_argument(line, 32768, argument);
        r->code = run(line, r->text, sizeof(r->text), 2, 60000);
    }
    free(line);
    if (!PostMessageW(main_window, WM_APP_UPDATE, 0, (LPARAM)r)) free(r);
    return 0;
}
static void update_start(int apply) {
    if (update_busy) return;
    update_busy = 1;
    update_state = apply ? UPDATE_DOWNLOADING : UPDATE_CHECKING;
    HANDLE t = CreateThread(NULL, 0, update_thread, (LPVOID)(INT_PTR)apply, 0, NULL);
    if (t) CloseHandle(t); else { update_busy = 0; update_state = apply ? UPDATE_FAILED : UPDATE_CHECK_FAILED; }
    update_ui();
}
static int release_build(const char *version) {
    return version[0] == 'v' && iswdigit((wint_t)version[1]) && !strstr(version, "dirty") && !strstr(version, "-g");
}
/* Shows or hides the update strip: everything below the header moves down or back up. */
static void fit_window(int log_it);
static void strip_show(int on) {
    const int shift = on ? UPDATE_SHIFT : 0;
    if (shift != body_shift) {
        const int dy = sx(shift) - sx(body_shift);
        for (HWND c = GetWindow(main_window, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
            const int id = GetDlgCtrlID(c);
            if (id == ID_UPD_APPLY || id == ID_UPD_NOTES) continue;
            RECT r; GetWindowRect(c, &r); MapWindowPoints(NULL, main_window, (POINT *)&r, 2);
            SetWindowPos(c, NULL, r.left, r.top + dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        body_shift = shift;
        fit_window(0);
    }
    show_item(control(ID_UPD_NOTES), on);
    show_item(control(ID_UPD_APPLY), on);
    InvalidateRect(main_window, NULL, FALSE);
}
static void update_ui(void) {
    char version[256]; read_version(version, sizeof(version));
    wchar_t text[256];
    switch (update_state) {
    /* Short: it sits beside Check now (the strip and the log say more). */
    case UPDATE_CHECKING: wcscpy(text, L"Checking..."); break;
    case UPDATE_NEWEST: _snwprintf(text, COUNT(text), L"%hs, up to date", version); break;
    case UPDATE_AVAILABLE: _snwprintf(text, COUNT(text), L"%ls is out", update_tag); break;
    case UPDATE_CHECK_FAILED: wcscpy(text, L"Check failed (see Log)"); break;
    case UPDATE_DOWNLOADING: wcscpy(text, L"Downloading..."); break;
    case UPDATE_FAILED: wcscpy(text, L"Update failed (see Log)"); break;
    default: _snwprintf(text, COUNT(text), L"%hs", version); break;
    }
    text[COUNT(text) - 1] = 0;
    set_text(update_note, text);
    EnableWindow(control(ID_UPD_CHECK), !update_busy);
    EnableWindow(control(ID_UPD_APPLY), !update_busy && !running && (update_state == UPDATE_AVAILABLE || update_state == UPDATE_FAILED));
    EnableWindow(control(ID_PLAY), !running && update_state != UPDATE_DOWNLOADING);
    if (body_shift) { RECT s = {0, sx(STRIP_TOP) - scroll_y, sx(CLIENT_W), sx(STRIP_TOP + STRIP_H) - scroll_y}; InvalidateRect(main_window, &s, FALSE); }
}
static void update_result(UpdateResult *r) {
    update_busy = 0;
    if (!r->apply) {
        char latest[64] = "", page[512] = "", error[512] = ""; int newer = 0;
        for (char *line = strtok(r->text, "\r\n"); line; line = strtok(NULL, "\r\n")) {
            if (!strncmp(line, "latest=", 7)) snprintf(latest, sizeof(latest), "%s", line + 7);
            else if (!strncmp(line, "newer=", 6)) newer = line[6] == '1';
            else if (!strncmp(line, "page=", 5)) snprintf(page, sizeof(page), "%s", line + 5);
            else if (!strncmp(line, "error=", 6)) snprintf(error, sizeof(error), "%s", line + 6);
        }
        if (r->code || error[0] || !latest[0]) {
            update_state = UPDATE_CHECK_FAILED;
            logf("Updates: GitHub couldn't be reached (%s)\n", error[0] ? error : "no answer");
        } else if (newer) {
            update_state = UPDATE_AVAILABLE;
            _snwprintf(update_tag, COUNT(update_tag), L"%hs", latest); update_tag[COUNT(update_tag) - 1] = 0;
            MultiByteToWideChar(CP_UTF8, 0, page, -1, update_page, COUNT(update_page));
            logf("Updates: %s is out (%s)\n", latest, page);
            strip_show(1);
        } else {
            update_state = UPDATE_NEWEST;
            logf("Updates: %s is the newest release\n", latest);
        }
    } else if (r->code == 0) {
        logw(L"Updates: closing so %ls can be put in place\n", update_tag);
        if (log_file) fflush(log_file);
        DestroyWindow(main_window); /* the batch file waits for this process, then starts the new launcher */
        return;
    } else {
        update_state = UPDATE_FAILED;
        logw(L"Updates: the update to %ls failed (exit %lu); nothing was changed\n", update_tag, r->code);
    }
    update_ui();
}

/* Small screens (a 768p laptop, 125 % and up on 1080p): when the window does not fit the work
 * area of its monitor, fit_window clamps it there and the layout scrolls vertically. scroll_page
 * is the visible client height then, 0 when the window fits (and nothing here runs). */
static void scroll_to(HWND window, int y) {
    if (!scroll_page) return;
    const int max = sx(layout_h()) - scroll_page;
    if (y > max) y = max;
    if (y < 0) y = 0;
    if (y == scroll_y) return;
    ScrollWindowEx(window, 0, scroll_y - y, NULL, NULL, NULL, NULL, SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
    scroll_y = y;
    SCROLLINFO info = {.cbSize = sizeof info, .fMask = SIF_POS, .nPos = y};
    SetScrollInfo(window, SB_VERT, &info, TRUE);
    /* The page and the art are painted at the scroll offset; everything is repainted so no partly
     * scrolled child or page edge is left behind. */
    RedrawWindow(window, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
}
/* Tab (or a click) into a control outside the visible part scrolls it into view. */
static void scroll_to_focus(void) {
    static HWND last;
    HWND focus = GetFocus();
    if (!scroll_page || focus == last) return;
    last = focus;
    while (focus && GetParent(focus) && GetParent(focus) != main_window) focus = GetParent(focus); /* the edit inside a combo box */
    if (!focus || GetParent(focus) != main_window) return;
    RECT r; GetWindowRect(focus, &r); MapWindowPoints(NULL, main_window, (POINT *)&r, 2);
    if (r.top < 0) scroll_to(main_window, scroll_y + r.top - sx(8));
    else if (r.bottom > scroll_page) scroll_to(main_window, scroll_y + r.bottom - scroll_page + sx(8));
}
/* The client area is CLIENT_W x layout_h() at 96 DPI: the window is measured and resized by the
 * difference (the frame metrics of the running system, whatever they are), then kept inside the
 * work area of its monitor. Taller than it (870 px at 96 DPI is more than a 768p screen): clamped to
 * its height, with a vertical scroll bar and the window widened by the bar, so the layout itself
 * stays the same. Again when the update strip makes the layout taller. */
static void fit_window(int log_it) {
    const int client_w = sx(CLIENT_W), client_h = sx(layout_h());
    if (scroll_page) { scroll_to(main_window, 0); scroll_page = 0; }
    if (GetWindowLongPtrW(main_window, GWL_STYLE) & WS_VSCROLL) {
        ShowScrollBar(main_window, SB_VERT, FALSE);
        SetWindowLongPtrW(main_window, GWL_STYLE, GetWindowLongPtrW(main_window, GWL_STYLE) & ~WS_VSCROLL);
        SetWindowPos(main_window, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    RECT window_rect, client_rect;
    GetWindowRect(main_window, &window_rect); GetClientRect(main_window, &client_rect);
    const int dw = (window_rect.right - window_rect.left) - client_rect.right, dh = (window_rect.bottom - window_rect.top) - client_rect.bottom;
    if (dw >= 0 && dw < 200 && dh >= 0 && dh < 200) SetWindowPos(main_window, NULL, 0, 0, client_w + dw, client_h + dh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    GetWindowRect(main_window, &window_rect); GetClientRect(main_window, &client_rect);
    if (log_it)
        logw(L"Window: %ld,%ld %ldx%ld, client %ldx%ld, frame +%d+%d, DPI %u, caption %d\n", window_rect.left, window_rect.top,
             window_rect.right - window_rect.left, window_rect.bottom - window_rect.top, client_rect.right, client_rect.bottom, dw, dh,
             GetDpiForWindow(main_window), GetSystemMetrics(SM_CYCAPTION));
    MONITORINFO monitor = {.cbSize = sizeof monitor};
    if (!GetMonitorInfoW(MonitorFromWindow(main_window, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    const RECT work = monitor.rcWork;
    const int work_w = work.right - work.left, work_h = work.bottom - work.top;
    int w = window_rect.right - window_rect.left, h = window_rect.bottom - window_rect.top, flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE;
    if (h > work_h) {
        const int frame_h = h - client_rect.bottom;
        SetWindowLongPtrW(main_window, GWL_STYLE, GetWindowLongPtrW(main_window, GWL_STYLE) | WS_VSCROLL);
        SCROLLINFO info = {.cbSize = sizeof info, .fMask = SIF_RANGE | SIF_PAGE | SIF_POS, .nMin = 0, .nMax = client_h - 1,
                           .nPage = (UINT)(work_h - frame_h), .nPos = 0};
        SetScrollInfo(main_window, SB_VERT, &info, FALSE);
        SetWindowPos(main_window, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        GetWindowRect(main_window, &window_rect); GetClientRect(main_window, &client_rect);
        const int frame_w = (window_rect.right - window_rect.left) - client_rect.right;
        w = client_w + (frame_w >= 0 && frame_w < 300 ? frame_w : dw + GetSystemMetrics(SM_CXVSCROLL));
        h = work_h; flags &= ~SWP_NOSIZE;
    }
    const int x = window_rect.left + w > work.right ? work.right - w : window_rect.left;
    const int y = window_rect.top + h > work.bottom ? work.bottom - h : window_rect.top;
    SetWindowPos(main_window, NULL, x < work.left || w > work_w ? work.left : x, y < work.top ? work.top : y, w, h, flags);
    if (!(flags & SWP_NOSIZE)) {
        GetClientRect(main_window, &client_rect);
        scroll_page = client_rect.bottom;
        SCROLLINFO info = {.cbSize = sizeof info, .fMask = SIF_PAGE, .nPage = (UINT)scroll_page};
        SetScrollInfo(main_window, SB_VERT, &info, TRUE);
        if (log_it)
            logw(L"Window: taller than the work area (%dx%d): %dx%d, client %ldx%d of %d, scrolls\n", work_w, work_h, w, h,
                 client_rect.right, scroll_page, client_h);
    }
}
static void game_folder_changed(void) {
    wchar_t folder[PATHW]; GetWindowTextW(control(ID_GAME), folder, PATHW); trimw(folder);
    banner_load(folder);
    game_status_update();
    InvalidateRect(main_window, NULL, FALSE);
}
/* The footer's Dark mode switch: the palette, the brushes, the edits' and lists' themes, the caption
 * and the art's fade follow at once; sacredfire.ini keeps it (dark=). */
static void apply_theme(int dark) {
    pal = dark ? &palette_dark : &palette_light;
    HBRUSH old[4] = {brush_background, brush_panel, brush_input, brush_log};
    brush_background = CreateSolidBrush(C_BACKGROUND); brush_panel = CreateSolidBrush(C_PANEL);
    brush_input = CreateSolidBrush(C_INPUT); brush_log = CreateSolidBrush(C_LOG);
    if (main_window) {
        SetClassLongPtrW(main_window, GCLP_HBRBACKGROUND, (LONG_PTR)brush_background);
        theme_load(main_window);
        for (HWND c = GetWindow(main_window, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
            wchar_t cls[16] = L""; GetClassNameW(c, cls, COUNT(cls));
            if (c != log_edit && (!_wcsicmp(cls, L"Edit") || !_wcsicmp(cls, L"ComboBox"))) field_theme(c);
        }
        wchar_t folder[PATHW]; GetWindowTextW(control(ID_GAME), folder, PATHW); trimw(folder);
        banner_load(folder);
        RedrawWindow(main_window, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    }
    for (int i = 0; i < 4; ++i) if (old[i]) DeleteObject(old[i]);
}
static void theme_changed(void) { apply_theme(checked(ID_DARK)); read_controls(); /* saves it */ }
static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_VSCROLL: {
        SCROLLINFO info = {.cbSize = sizeof info, .fMask = SIF_TRACKPOS};
        GetScrollInfo(window, SB_VERT, &info);
        switch (LOWORD(wparam)) {
        case SB_LINEUP: scroll_to(window, scroll_y - sx(30)); break;
        case SB_LINEDOWN: scroll_to(window, scroll_y + sx(30)); break;
        case SB_PAGEUP: scroll_to(window, scroll_y - scroll_page); break;
        case SB_PAGEDOWN: scroll_to(window, scroll_y + scroll_page); break;
        case SB_TOP: scroll_to(window, 0); break;
        case SB_BOTTOM: scroll_to(window, sx(layout_h())); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: scroll_to(window, info.nTrackPos); break;
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (!scroll_page) break;
        /* 90 px a notch; a touchpad's smaller deltas add up. */
        wheel_rest += GET_WHEEL_DELTA_WPARAM(wparam) * sx(90);
        const int pixels = wheel_rest / WHEEL_DELTA;
        wheel_rest -= pixels * WHEEL_DELTA;
        scroll_to(window, scroll_y - pixels);
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wparam), code = HIWORD(wparam);
        /* Owner-drawn check boxes toggle themselves (a quick second click arrives as a double click). */
        if (id == ID_SUN || id == ID_MOON) { /* the sun picks light, the moon dark */
            if ((code == BN_CLICKED || code == BN_DOUBLECLICKED) && checked(ID_DARK) != (id == ID_MOON)) { set_checked(ID_DARK, id == ID_MOON); theme_changed(); }
            return 0;
        }
        if (id >= 100 && id < ID_LAST && is_check[id - 100]) {
            if (code == BN_CLICKED || code == BN_DOUBLECLICKED) {
                set_checked(id, !checked(id));
                if (id == ID_DARK) theme_changed();
            }
            return 0;
        }
        if (id >= ID_TAB && id < ID_TAB + TAB_COUNT) { if (code == BN_CLICKED || code == BN_DOUBLECLICKED) tab_select(id - ID_TAB); return 0; }
        if (id >= ID_HOS && id < ID_HOS + 4 * COUNT(hoses)) {
            if (code == BN_CLICKED || code == BN_DOUBLECLICKED) hos_step((id - ID_HOS) / 4, (id - ID_HOS) % 4 == 0 ? -1 : 1);
            return 0;
        }
        if (code == BN_DOUBLECLICKED) return 0;
        if (id == ID_RESOLUTION && code == CBN_SELCHANGE) video_controls();
        else if ((id == ID_GAME || id == ID_UPDATE) && code == EN_KILLFOCUS) { if (id == ID_GAME) game_folder_changed(); else game_status_update(); }
        else if (id == ID_MODE && code == CBN_SELCHANGE) online_controls();
        else if (id == ID_HOSTSCAN && !running) fill_host_addresses();
        else if (id == ID_COPYHOST) copy_host_address();
        else if (id == ID_DISCORD) ShellExecuteW(window, L"open", OVERTIME_DISCORD, NULL, NULL, SW_SHOWNORMAL);
        else if (id == ID_UPDATE_BROWSE) { wchar_t folder[PATHW];
            if (pick_folder(L"The 1.60 update folder (only when it isn't beside the game folder)", folder)) { SetWindowTextW(control(ID_UPDATE), folder); game_status_update(); } }
        else if (id == ID_BROWSE) { wchar_t folder[PATHW]; if (pick_folder(L"The game folder (CUSA11126 or CUSA11116; the 1.60 update beside it is merged automatically)", folder)) {
            SetWindowTextW(control(ID_GAME), folder);
            game_folder_changed();
        } }
        else if (id == ID_LOGDIR_BROWSE && !running) {
            wchar_t folder[PATHW];
            if (pick_folder(L"The log folder (empty: logs beside the launcher)", folder)) {
                SetWindowTextW(control(ID_LOGDIR), folder);
                wcsncpy(settings.log_dir, folder, PATHW - 1); settings.log_dir[PATHW - 1] = 0;
                settings_save();
                open_log_file(L"launcher.log"); /* the log follows the new folder at once */
            }
        }
        else if (id == ID_RESCAN) { gamepads_refresh(); fill_gamepads(); gamepads_note_update(); logw(L"Controllers: %d found\n", gamepad_count); }
        else if (id == ID_CONTROLS && !running) controls_open();
        else if (id == ID_UPD_CHECK) update_start(0);
        else if (id == ID_UPD_NOTES) ShellExecuteW(window, L"open", update_page[0] ? update_page : RELEASES_URL, NULL, NULL, SW_SHOWNORMAL);
        else if (id == ID_UPD_APPLY && !update_busy) {
            if (running) MessageBoxW(window, L"Stop the game first: the update replaces the port's files.", L"NHL 19", MB_OK | MB_ICONINFORMATION);
            else { read_controls(); logw(L"Updates: downloading %ls\n", update_tag); update_start(1); InvalidateRect(window, NULL, FALSE); }
        }
        else if (id == ID_PLAY && !running && update_state != UPDATE_DOWNLOADING) {
            read_controls();
            open_log_file(NULL);
            InterlockedExchange(&stop_requested, 0);
            tab_select(TAB_LOG); /* the run's progress */
            set_running(1);
            HANDLE t = CreateThread(NULL, 0, play_thread, NULL, 0, NULL);
            if (t) CloseHandle(t); else { fail(L"CreateThread failed"); set_running(0); }
        } else if (id == ID_STOP && running) {
            InterlockedExchange(&stop_requested, 1); server_kill();
            if (game_process) { logw(L"Stop: the game process is ended\n"); TerminateProcess(game_process, 1); }
        } else if (id == ID_STEAM && !running) {
            read_controls(); /* the shortcut uses the saved settings */
            add_to_steam();
        } else if (id == ID_LOGS || id == ID_DATA) {
            wchar_t folder[PATHW];
            if (id == ID_LOGS) effective_log_dir(folder); else { wcsncpy(folder, data, PATHW - 1); folder[PATHW - 1] = 0; }
            ensure_directory(folder);
            ShellExecuteW(window, L"open", folder, NULL, NULL, SW_SHOWNORMAL);
        }
        return 0;
    }
    case WM_APP_LOG: {
        wchar_t *text = (wchar_t *)lparam;
        /* Edit controls want \r\n. */
        size_t n = wcslen(text), extra = 0;
        for (size_t i = 0; i < n; ++i) if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) ++extra;
        wchar_t *crlf = malloc((n + extra + 1) * sizeof(wchar_t));
        if (crlf) {
            size_t k = 0;
            for (size_t i = 0; i < n; ++i) { if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) crlf[k++] = L'\r'; crlf[k++] = text[i]; }
            crlf[k] = 0;
            if (GetWindowTextLengthW(log_edit) > 400000) SetWindowTextW(log_edit, L"(older lines are in the log file)\r\n");
            SendMessageW(log_edit, EM_SETSEL, (WPARAM)-1, -1);
            SendMessageW(log_edit, EM_REPLACESEL, FALSE, (LPARAM)crlf);
            free(crlf);
        }
        free(text);
        return 0;
    }
    case WM_APP_UPDATE: { UpdateResult *r = (UpdateResult *)lparam; update_result(r); free(r); return 0; }
    case WM_ERASEBKGND: return 1; /* WM_PAINT draws everything (double buffered) */
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC screen = BeginPaint(window, &ps);
        RECT client; GetClientRect(window, &client);
        HDC dc = CreateCompatibleDC(screen); HBITMAP buffer = CreateCompatibleBitmap(screen, client.right, client.bottom);
        HGDIOBJ old = SelectObject(dc, buffer);
        /* The layout is drawn scroll_y higher (0 when the window fits: the plain client area). */
        SetViewportOrgEx(dc, 0, -scroll_y, NULL);
        paint_window(dc, (RECT){0, 0, client.right, client.bottom + scroll_y});
        SetViewportOrgEx(dc, 0, 0, NULL);
        BitBlt(screen, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old); DeleteObject(buffer); DeleteDC(dc);
        EndPaint(window, &ps);
        return 0;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *d = (const DRAWITEMSTRUCT *)lparam;
        const int id = (int)d->CtlID;
        if (id >= ID_TAB && id < ID_TAB + TAB_COUNT) draw_tab(d, id - ID_TAB);
        else if (id >= ID_HOS && id < ID_HOS + 4 * COUNT(hoses)) draw_hos(d, (id - ID_HOS) / 4, (id - ID_HOS) % 4);
        else draw_button(d);
        return TRUE;
    }
    case WM_CTLCOLORBTN: return (LRESULT)brush_panel;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)wparam; HWND child = (HWND)lparam;
        if (child == log_edit) { SetTextColor(dc, HEX(0xC5CFE2)); SetBkColor(dc, C_LOG); return (LRESULT)brush_log; }
        wchar_t cls[16] = L""; GetClassNameW(child, cls, COUNT(cls));
        /* Edits, lists and combo boxes (a disabled or read-only edit asks with WM_CTLCOLORSTATIC). */
        if (message != WM_CTLCOLORSTATIC || !_wcsicmp(cls, L"Edit") || !_wcsicmp(cls, L"ComboBox")) {
            SetTextColor(dc, IsWindowEnabled(child) ? C_TEXT : C_TEXT_DIM); SetBkColor(dc, C_INPUT); return (LRESULT)brush_input;
        }
        int is_note = 0;
        for (int i = 0; i < note_count; ++i) is_note |= notes[i] == child;
        COLORREF ink = is_note ? C_TEXT_DIM : C_TEXT;
        if (child == game_status_note) ink = game_status_kind == 1 ? C_GREEN : game_status_kind == 2 ? C_GOLD_LIGHT : C_TEXT_DIM;
        else if (child == menu_hint) ink = C_TEXT_SOFT;
        else for (int i = 0; i < heading_count; ++i) if (headings[i] == child) ink = C_TAB_ON;
        SetTextColor(dc, ink); SetBkColor(dc, C_PANEL); return (LRESULT)brush_panel;
    }
    case WM_APP_DONE:
        set_running(0);
        open_log_file(L"launcher.log");
        return 0;
    case WM_CLOSE:
        if (running) {
            if (MessageBoxW(window, L"The game is running. Close it too?", L"SacredFire", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
            InterlockedExchange(&stop_requested, 1); server_kill();
            if (game_process) TerminateProcess(game_process, 1);
        }
        read_controls();
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}
static int gui(HINSTANCE instance, const wchar_t *const *extra, int extra_count) {
    play_extra = extra; play_extra_count = extra_count;
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);
    { const UINT dpi = GetDpiForSystem(); scale = (dpi >= 96 && dpi <= 480) ? dpi / 96.0f : 1.0f; }
    ui_font = make_font(13, FW_NORMAL, L"Segoe UI");
    if (!ui_font) ui_font = GetStockObject(DEFAULT_GUI_FONT);
    /* Bahnschrift (Windows 10 and later; Segoe UI where it is missing) for the title, names and choices. */
    font_title = make_font_style(30, FW_BOLD, TRUE, L"Bahnschrift");
    font_action = make_font(19, FW_BOLD, L"Bahnschrift");
    font_name = make_font(14, FW_SEMIBOLD, L"Bahnschrift");   /* tabs */
    font_label = make_font(13, FW_SEMIBOLD, L"Bahnschrift");  /* the names of the rows */
    font_section = make_font(16, FW_BOLD, L"Bahnschrift");    /* section headings */
    font_seg = make_font(13, FW_SEMIBOLD, L"Bahnschrift");
    font_strip = make_font(13, FW_BOLD, L"Segoe UI");
    font_small = make_font(12, FW_NORMAL, L"Segoe UI");
    font_log = make_font(12, FW_NORMAL, L"Consolas");
    apply_theme(settings.dark); /* the palette and brushes; no window yet */
    WNDCLASSW wc = {.lpfnWndProc = window_proc, .hInstance = instance, .hCursor = LoadCursorW(NULL, IDC_ARROW),
                    .hbrBackground = brush_background, .lpszClassName = L"NHL19NativeLauncher", .hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1))};
    RegisterClassW(&wc);
    const DWORD style = (WS_OVERLAPPEDWINDOW & ~WS_THICKFRAME & ~WS_MAXIMIZEBOX) | WS_CLIPCHILDREN;
#if defined(UFC3_WRITE_WINDOWS_TEST)
    const wchar_t *window_title = L"NHL 19 - native PC port (UFC-48 write windows test)";
#elif defined(UFC3_DIAGNOSTIC_PACKAGE)
    const wchar_t *window_title = L"NHL 19 - native PC port (Windows diagnostic test)";
#else
    const wchar_t *window_title = L"NHL 19 - native PC port";
#endif
    main_window = CreateWindowExW(0, wc.lpszClassName, window_title, style, CW_USEDEFAULT, CW_USEDEFAULT, sx(CLIENT_W) + 16, sx(CLIENT_H) + 64,
                                  NULL, NULL, instance, NULL);
    if (!main_window) return 1;
    theme_load(main_window);
    banner_load(settings.game);
    open_log_file(L"launcher.log");
    fit_window(1);
    int y;
    /* The tabs (a row of equal boxes on the page) and the footer, on every page. */
    building_tab = -1;
    {
        const int left = sx(PAGE_X), span = sx(PAGE_R - PAGE_X), gap = sx(4);
        for (int i = 0; i < TAB_COUNT; ++i) {
            const int a = left + (span + gap) * i / TAB_COUNT, b = left + (span + gap) * (i + 1) / TAB_COUNT - gap;
            tab_buttons[i] = make_px(L"BUTTON", tab_names[i], BS_OWNERDRAW | WS_TABSTOP, a, sx(TABS_TOP), b - a, sx(PAGE_TOP) - sx(TABS_TOP), ID_TAB + i);
            SetWindowSubclass(tab_buttons[i], hover_proc, (UINT_PTR)(ID_TAB + i), 0);
        }
    }
    button(L"Play", 28, FOOTER_TOP + 14, 170, 46, ID_PLAY);
    button(L"Stop", 208, FOOTER_TOP + 14, 110, 46, ID_STOP);
    button(L"Add to Steam", PAGE_R - 130, FOOTER_TOP + 14, 130, 46, ID_STEAM);
    /* Light / dark, left of Add to Steam: a sun, the switch, a crescent moon (a click on either picks
     * that theme). */
    SetWindowSubclass(make(L"BUTTON", L"Light mode", BS_OWNERDRAW, PAGE_R - 130 - 24 - 22 - 8 - 46 - 8 - 22, FOOTER_TOP + 14, 22, 46, ID_SUN),
                      hover_proc, (UINT_PTR)ID_SUN, 0);
    SetWindowSubclass(make(L"BUTTON", L"Dark mode", BS_OWNERDRAW, PAGE_R - 130 - 24 - 22, FOOTER_TOP + 14, 22, 46, ID_MOON),
                      hover_proc, (UINT_PTR)ID_MOON, 0);
    checkbox(L"", PAGE_R - 130 - 24 - 22 - 8 - 46, FOOTER_TOP + 14, 46, ID_DARK);
    SetWindowPos(control(ID_DARK), NULL, 0, 0, sx(46), sx(46), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    /* The update strip's buttons: shown with it (strip_show). */
    show_item(button(L"What's new", 630, STRIP_TOP + 7, 85, 28, ID_UPD_NOTES), 0);
    show_item(button(L"Update and restart", PAGE_R - 9 - 140, STRIP_TOP + 7, 140, 28, ID_UPD_APPLY), 0);
    /* Values the window keeps without showing them. */
    hidden(checkbox(L"", 0, 0, 10, ID_SKIPMOVIES)); /* NHL 19: UFC 3's intro clip (off) */
    static const wchar_t *const resolution_labels[] = {L"900p", L"1080p", L"1440p", L"4K"};
    static const wchar_t *const display_labels[] = {L"Same as the game", L"1080p", L"1440p", L"4K"};
    static const wchar_t *const upscaler_labels[] = {L"Bilinear", L"FSR 1.0"};
    static const wchar_t *const sharpness_labels[] = {L"Off", L"Low", L"Medium", L"High"};
    static const wchar_t *const present_labels[] = {L"Mailbox", L"V-sync", L"Immediate"};
    static const wchar_t *const fps_labels[] = {L"60 FPS", L"90 FPS", L"120 FPS", L"144 FPS", L"240 FPS", L"Unlimited"};
    static const wchar_t *const mode_labels[] = {L"Offline", L"Join", L"Host", L"Overtime"};
    static const wchar_t *const auto_labels[] = {L"At start", L"Never"};
    static const wchar_t *const cache_labels[] = {L"Keep", L"Clear at start"};
    /* GAME */
    page_begin(TAB_GAME);
    column(0); section(L"Game files");
    y = field(L"Game folder");
    edit(settings.game, FIELD_X(), y + 3, FIELD_W - 78, ID_GAME);
    button(L"Browse", FIELD_X() + FIELD_W - 72, y, 72, 30, ID_BROWSE);
    game_status_note = hint(2);
    y = field(L"Update folder");
    edit(settings.update, FIELD_X(), y + 3, FIELD_W - 78, ID_UPDATE);
    SendMessageW(control(ID_UPDATE), EM_SETCUEBANNER, TRUE, (LPARAM)L"Found beside it");
    button(L"Browse", FIELD_X() + FIELD_W - 72, y, 72, 30, ID_UPDATE_BROWSE);
    column(1); section(L"Player");
    y = field(L"Player name");
    edit(settings.player[0] ? settings.player : L"Player 1", FIELD_X(), y + 3, FIELD_W, ID_PLAYER);
    SendMessageW(control(ID_PLAYER), EM_SETLIMITTEXT, 16, 0);
    y = field(L"Language"); hos_at(ID_LANGUAGE, 0, FIELD_X(), y, FIELD_W, COUNT(language_names), language_names);
    /* DISPLAY */
    page_begin(TAB_DISPLAY);
    column(0); section(L"Picture");
    {   /* Monitor: the primary, or one by number (BB_DISPLAY); the list is read once at start. */
        static wchar_t monitor_text[9][96]; static const wchar_t *monitor_labels[9];
        monitors_refresh();
        wcscpy(monitor_text[0], L"Primary");
        for (int i = 0; i < monitor_count; ++i)
            if (monitors[i].primary) { _snwprintf(monitor_text[0], 96, L"Primary: %ls", monitors[i].name); monitor_text[0][95] = 0; }
        for (int i = 0; i < monitor_count; ++i) { _snwprintf(monitor_text[i + 1], 96, L"%d: %ls", i + 1, monitors[i].name); monitor_text[i + 1][95] = 0; }
        for (int i = 0; i <= monitor_count; ++i) monitor_labels[i] = monitor_text[i];
        y = field(L"Monitor"); hos_at(ID_MONITOR, 0, FIELD_X(), y, FIELD_W, monitor_count + 1, monitor_labels);
        for (int i = 0; i <= monitor_count; ++i) SendMessageW(control(ID_MONITOR), CB_ADDSTRING, 0, (LPARAM)monitor_labels[i]);
        SendMessageW(control(ID_MONITOR), CB_SETCURSEL, (WPARAM)monitor_index(), 0);
    }
    y = field(L"Game resolution"); hos_at(ID_RESOLUTION, 0, FIELD_X(), y, FIELD_W, COUNT(resolution_labels), resolution_labels);
    y = field(L"Display resolution"); hos_at(ID_DISPLAY, 0, FIELD_X(), y, FIELD_W, 4, display_labels);
    y = field(L"Upscaling"); hos_at(ID_UPSCALER, 0, FIELD_X(), y, FIELD_W, 2, upscaler_labels);
    y = field(L"Sharpening"); hos_at(ID_SHARPNESS, 0, FIELD_X(), y, FIELD_W, 4, sharpness_labels);
    column(1); section(L"Frame rate");
    y = field(L"Present mode"); hos_at(ID_PRESENT, 0, FIELD_X(), y, FIELD_W, 3, present_labels);
    y = field(L"FPS limit"); hos_at(ID_FPS, 0, FIELD_X(), y, FIELD_W, 6, fps_labels);
    section(L"Options");
    y = field(L"Fullscreen"); switch_at(y, ID_FULLSCREEN);
    y = field(L"FPS counter"); switch_at(y, ID_SHOWFPS);
    /* ONLINE: Overtime puts the ShadNet ID and password in the Join / Host address rows, and
     * Discord in place of the host tools (online_controls). */
    page_begin(TAB_ONLINE);
    column(0); section(L"Online play");
    y = field(L"Mode"); hos_at(ID_MODE, 0, FIELD_X(), y, FIELD_W, 4, mode_labels);
    y = field(L"Join address"); join_label = field_label;
    edit(settings.join_address, FIELD_X(), y + 3, FIELD_W, ID_ONLINE);
    edit(settings.shadnet_id, FIELD_X(), y + 3, FIELD_W, ID_SHADNET_ID);
    SendMessageW(control(ID_SHADNET_ID), EM_SETLIMITTEXT, 16, 0);
    y = field(L"Host address"); host_label = field_label;
    combo(FIELD_X(), y + 2, FIELD_W, ID_HOST, 1);
    SendMessageW(control(ID_HOST), CB_SETDROPPEDWIDTH, (WPARAM)sx(380), 0);
    field_theme(make(L"EDIT", settings.shadnet_password, WS_BORDER | ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP, FIELD_X(), y + 3, FIELD_W, 24,
                    ID_SHADNET_PASSWORD));
    SendMessageW(control(ID_SHADNET_PASSWORD), EM_SETLIMITTEXT, COUNT(settings.shadnet_password) - 1, 0);
    column(1); tools_heading = section(L"Host tools");
    y = field(L"Addresses"); tools_label = field_label;
    button(L"Look again", FIELD_X(), y, 110, 30, ID_HOSTSCAN);
    button(L"Copy IP", FIELD_X() + 116, y, 100, 30, ID_COPYHOST);
    button(L"Open Discord", FIELD_X(), y, 130, 30, ID_DISCORD);
    /* CONTROLS */
    page_begin(TAB_CONTROLS);
    column(0); section(L"Controller");
    y = field(L"Controller");
    combo(FIELD_X(), y + 2, FIELD_W, ID_GAMEPAD, 0);
    SendMessageW(control(ID_GAMEPAD), CB_SETDROPPEDWIDTH, (WPARAM)sx(400), 0);
    y = field(L"Gamepads");
    button(L"Look again", FIELD_X(), y, 110, 30, ID_RESCAN);
    gamepads_note = side_note(FIELD_X() + 120, y, FIELD_W - 120);
    column(1); section(L"Buttons");
    y = field(L"Keyboard and pad"); button(L"Change controls...", FIELD_X(), y, 150, 30, ID_CONTROLS);
    y = field(L"In-game menu");
    menu_hint = make(L"STATIC", L"Hold L3+R3 or Insert", SS_NOPREFIX | SS_CENTERIMAGE, FIELD_X(), y, FIELD_W, 30, 0);
    /* ADVANCED */
    page_begin(TAB_ADVANCED);
    column(0); section(L"Updates");
    y = field(L"Launcher");
    button(L"Check now", FIELD_X(), y, 110, 30, ID_UPD_CHECK);
    update_note = side_note(FIELD_X() + 120, y, FIELD_W - 120);
    y = field(L"Check"); hos_at(ID_UPD_AUTO, 1, FIELD_X(), y, FIELD_W, 2, auto_labels);
    section(L"Logs");
    y = field(L"Folders");
    button(L"Open logs", FIELD_X(), y, 110, 30, ID_LOGS);
    button(L"Open data", FIELD_X() + 116, y, 110, 30, ID_DATA);
    y = field(L"Log folder");
    edit(settings.log_dir, FIELD_X(), y + 3, FIELD_W - 78, ID_LOGDIR);
    SendMessageW(control(ID_LOGDIR), EM_SETCUEBANNER, TRUE, (LPARAM)L"Beside NHL19.exe");
    button(L"Browse", FIELD_X() + FIELD_W - 72, y, 72, 30, ID_LOGDIR_BROWSE);
    column(1); section(L"Troubleshooting");
    y = field(L"Shader cache"); hos_at(ID_CLEAR, 1, FIELD_X(), y, FIELD_W, 2, cache_labels);
    y = field(L"Frame statistics"); switch_at(y, ID_STATS);
    y = field(L"Vulkan validation"); switch_at(y, ID_VALIDATION);
    y = field(L"Menu input trace"); switch_at(y, ID_TRACE);
    /* LOG: the run's output */
    page_begin(TAB_LOG);
    log_edit = make(L"EDIT", L"", WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY, COL_L, CONTENT_TOP,
                    PAGE_R - 1 - 22 - COL_L, PAGE_BOTTOM - 1 - 18 - CONTENT_TOP, ID_LOG);
    SendMessageW(log_edit, WM_SETFONT, (WPARAM)font_log, TRUE);
    SendMessageW(log_edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(sx(6), sx(6)));
    dark_theme(log_edit, L"DarkMode_Explorer");
    SendMessageW(log_edit, EM_SETLIMITTEXT, 0, 0);
    building_tab = -1;
    {
        const struct { int id, count, selected; const wchar_t *const *names; } combos[] = {
            {ID_RESOLUTION, COUNT(resolution_names), settings.resolution, resolution_names},
            {ID_DISPLAY, COUNT(display_names), settings.display, display_names},
            {ID_FPS, COUNT(fps_names), settings.fps_mode, fps_names},
            {ID_PRESENT, COUNT(present_names), settings.present_mode, present_names},
            {ID_UPSCALER, COUNT(upscaler_names), settings.upscaler, upscaler_names},
            {ID_SHARPNESS, COUNT(sharpness_names), settings.sharpness, sharpness_names},
            {ID_MODE, COUNT(online_mode_names), settings.online_mode, online_mode_names},
            {ID_LANGUAGE, COUNT(language_names), settings.language, language_names},
        };
        for (int c = 0; c < COUNT(combos); ++c) {
            for (int i = 0; i < combos[c].count; ++i) SendMessageW(control(combos[c].id), CB_ADDSTRING, 0, (LPARAM)combos[c].names[i]);
            SendMessageW(control(combos[c].id), CB_SETCURSEL, combos[c].selected, 0);
        }
    }
    set_checked(ID_SHOWFPS, settings.show_fps); set_checked(ID_FULLSCREEN, settings.fullscreen); set_checked(ID_SKIPMOVIES, settings.skip_movies); set_checked(ID_CLEAR, settings.clear_cache);
    set_checked(ID_STATS, settings.frame_stats); set_checked(ID_VALIDATION, settings.validation); set_checked(ID_TRACE, settings.menu_trace);
    set_checked(ID_UPD_AUTO, settings.update_never);
    set_checked(ID_DARK, settings.dark);
    gamepads_refresh(); fill_gamepads(); gamepads_note_update(); fill_host_addresses();
    game_status_update();
    set_running(0);
    char version[256]; read_version(version, sizeof(version));
    logf("SacredFire %s (Windows). Data: ", version); logw(L"%ls\n", data);
    log_versions(version);
#ifdef UFC3_DIAGNOSTIC_PACKAGE
    logw(L"Windows diagnostic test: the data stays beside the exe in diagnostic-data; write windows and their audit are on for every run.\n");
#endif
    logw(L"Controllers: %d found; window scale %d%%\n", gamepad_count, (int)(scale * 100));
    ShowWindow(main_window, SW_SHOW);
    if (!settings.update_never && release_build(version) && !GetEnvironmentVariableW(L"BB_NO_UPDATE_CHECK", NULL, 0)) update_start(0);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (ctl_capture_key(&msg)) continue;
        if (ctl_window && IsDialogMessageW(ctl_window, &msg)) continue;
        if (!IsDialogMessageW(main_window, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        scroll_to_focus();
    }
    return 0;
}

/* The new launcher, bin\<this program's name>Launcher.exe. 0: it isn't there, couldn't be started or stopped
 * at once with an error (a missing DLL, no window), and the caller shows its own window. */
static int new_launcher(void) {
    wchar_t self[PATHW], exe[PATHW], command[PATHW + 2];
    const DWORD length = GetModuleFileNameW(NULL, self, PATHW);
    wchar_t *name = wcsrchr(self, L'\\'), *dot = wcsrchr(self, L'.');
    if (!length || length >= PATHW || !name || !dot || dot < name) return 0;
    *dot = 0;
    if (_snwprintf(exe, PATHW, L"%ls\\bin\\%lsLauncher.exe", root, name + 1) < 0) return 0;
    if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) return 0;
    if (_snwprintf(command, PATHW + 2, L"\"%ls\"", exe) < 0) return 0;
    STARTUPINFOW si = {.cb = sizeof(si)};
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(exe, command, NULL, NULL, FALSE, 0, NULL, root, &si, &pi)) return 0;
    AllowSetForegroundWindow(pi.dwProcessId);
    DWORD code = 0;
    const int failed = WaitForSingleObject(pi.hProcess, 3000) == WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess, &code) && code != 0;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return !failed;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command_line, int show) {
    (void)previous; (void)command_line; (void)show;
    /* Started from a console (cmd, a script): its output stays there as well. */
    if (AttachConsole(ATTACH_PARENT_PROCESS)) console_out = GetStdHandle(STD_OUTPUT_HANDLE);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    /* A child that cannot load (0xC0000022 ...) reports to the log, not a system dialog. */
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    managed_env_capture();
    net_load();
    GetModuleFileNameW(NULL, root, PATHW);
    { wchar_t *slash = wcsrchr(root, L'\\'); if (slash) *slash = 0; }
    SetCurrentDirectoryW(root);
    int argc = 0; wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int first = 1, play_now = 0, offline_once = 0, steam_only = 0, classic = argc > 1;
    if (argc >= 3 && !wcscmp(argv[1], L"--after")) { /* an in-game restart waits for the previous game process (its GPU device) */
        HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)wcstoul(argv[2], NULL, 10));
        if (old) { WaitForSingleObject(old, 30000); CloseHandle(old); }
        first = 3;
    }
    const wchar_t *game_argument = NULL, *check_host = NULL;
    static const wchar_t *extra[64]; int extra_count = 0;
    for (int i = first; i < argc; ++i) {
        if (!wcscmp(argv[i], L"--game") && i + 1 < argc) game_argument = argv[++i];
        else if (!wcscmp(argv[i], L"--play")) play_now = 1;
        else if (!wcscmp(argv[i], L"--classic")) { /* any argument means this window */ }
        else if (!wcscmp(argv[i], L"--offline")) offline_once = 1;
        else if (!wcscmp(argv[i], L"--add-to-steam")) steam_only = 1;
        else if (!wcscmp(argv[i], L"--check-host") && i + 1 < argc) check_host = argv[++i];
        else if (!wcscmp(argv[i], L"--help") || !wcscmp(argv[i], L"-h")) {
            logw(L"SacredFire.exe [--play [--offline]] [--classic] [--add-to-steam] [--game <folder>] [game options]\n"
                 L"  Without arguments: the launcher. --classic: the old launcher window. --play starts the game with the saved settings.\n"
                 L"  BB_DATA_DIR, BB_GAME_DIR, BB_LOG_DIR, BB_TIMEOUT and the other variables of run.sh apply.\n");
            return 0;
        } else if (extra_count < 64) extra[extra_count++] = argv[i];
    }
    if (!classic && new_launcher()) return 0;
    const wchar_t *data_env = env_or(L"BB_DATA_DIR", NULL);
    if (data_env) { if (!GetFullPathNameW(data_env, PATHW, data, NULL)) { fail(L"BB_DATA_DIR is not a usable path"); return 2; } }
#ifdef UFC3_DIAGNOSTIC_PACKAGE
    else join(data, PATHW, root, L"diagnostic-data"); /* the diagnostic run keeps its data beside the exe */
#else
    else {
        PWSTR local = NULL;
        if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &local))) { fail(L"no %LOCALAPPDATA%"); return 2; }
        join(data, PATHW, local, L"NHL19Native"); CoTaskMemFree(local);
    }
#endif
    ensure_directory(data);
    join(python, PATHW, root, L"python\\python.exe");
    join(game_exe, PATHW, root, L"bin\\sacredfire-game.exe");
    join(caps_exe, PATHW, root, L"bin\\bb-gpu-capabilities.exe");
    settings_load();
    patches_load();
    if (steam_only) { add_to_steam(); return 0; }
    if (check_host) {
        open_log_file(L"host-check.log");
        uint32_t ip; wchar_t message[1024];
        int result = 2;
        if (host_address_check(check_host, &ip, message, COUNT(message))) result = server_start(ip);
        else fail(message);
        server_stop(L"the host check finished");
        if (log_file) fclose(log_file);
        return result;
    }
    /* Another game folder given: the saved update folder belongs to the saved game folder. */
    if (game_argument) { wcsncpy(settings.game, game_argument, PATHW - 1); settings.game[PATHW - 1] = 0; settings.update[0] = 0; }
    else if (env_or(L"BB_GAME_DIR", NULL)) {
        wcsncpy(settings.game, env_or(L"BB_GAME_DIR", L""), PATHW - 1); settings.game[PATHW - 1] = 0; settings.update[0] = 0;
    }
    if (play_now) {
        open_log_file(NULL);
        if (!settings.game[0]) { fail(L"No game folder: start the launcher once to choose it, or use --game <folder>."); return 2; }
        settings_save();
        if (offline_once) settings.online_mode = ONLINE_OFFLINE; /* this run only: not saved */
        const DWORD code = play(extra, extra_count);
        if (log_file) fclose(log_file);
        return (int)code;
    }
    return gui(instance, extra, extra_count);
}
