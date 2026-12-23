// The game this launcher starts (launcher/imgui/nhl_launcher.cpp). The NHL 21 port keeps its own
// copy of this file, and so does NHL 20; nothing else in the launcher is game-specific.
#pragma once

#define GAME_NAME "NHL 19"               // shown in the window and the messages
#define GAME_PRODUCT "NHL19Native"       // the data folder: %LOCALAPPDATA%\<this>, ~/.local/share/<this>
#define GAME_TITLE_ID "CUSA11126"        // the PS4 dump the port supports
#define GAME_REGION "North America"
#define GAME_TITLE_ID_2 "CUSA11116"      // another dump of the same executable (optional)
#define GAME_REGION_2 "Europe"
#define GAME_UPDATE "01.60"              // its update (APP_VER in sce_sys/param.sfo)
#define GAME_UPDATE_SHORT "1.60"          // the same, as people write it
#define GAME_REPO_URL "https://github.com/thegh0sts/NHL-19-PS4-PORT-WINDOWS"
#define GAME_RELEASES_URL "https://github.com/thegh0sts/NHL-19-PS4-PORT-WINDOWS/releases/latest"
#define GAME_STARTER_WINDOWS "NHL19.exe" // started with --play (the Windows launcher's game start)
#define GAME_STARTER_LINUX "nhl19.sh"    // started with --play (the Linux package's game start)
#define GAME_TITLES "CUSA11126 and CUSA11116 both work"
#define GAME_HAS_ONLINE 1                // the Online tab: Overtime, Host and Join server
#define GAME_DISCORD_URL "https://gg.puckpeak.com"
#define GAME_DISCORD_TEXT "Join the Puck Peak Discord"
#define GAME_RENDERS 4                   // 900p, 1080p, 1440p, 4K
#define GAME_RENDER_CREDIT "Patch by Kravickas."  // shown at 720p, 1440p and 4K (patches/NHL19-Resolution.xml)
// Its languages, and the PS4's number of each.
#define GAME_LANGUAGES "English (US)", "English (UK)", "French", "German", "Swedish", "Finnish", "Czech", "Russian"
#define GAME_LANGUAGE_IDS "1", "18", "2", "4", "13", "12", "23", "8"
