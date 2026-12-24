#pragma once
// Version = the 9.0.0 base mod + a build number + the Dash Button version, written "v9.0.0.1+1.1". Everything
// that reads MOD_VERSION (update check, release tags, online display, save snapshots) sees all three parts,
// and the Dash Button protocol number is built from the Dash Button numbers below.
// - To release an update that does NOT change the Dash Button rules (UI, replay database, fixes), raise
//   MOD_BASE_VERSION_BUILD (v9.0.0.1+1.1 -> v9.0.0.2+1.1). The updater sees a higher build number as newer.
// - To release a Dash Button rules update, change MOD_DASH_VERSION_MINOR (1.1 -> 1.2) and add the new version's
//   rules to Network/DashMacroRules.h. The version sent online is the one picked in the F2 window dropdown, so a
//   build keeps playing the Dash Button versions it still knows.
#define MOD_BASE_VERSION_MAJOR 9
#define MOD_BASE_VERSION_MINOR 0
#define MOD_BASE_VERSION_PATCH 0
#define MOD_BASE_VERSION_BUILD 2
#define MOD_DASH_VERSION_MAJOR 1
#define MOD_DASH_VERSION_MINOR 3
#define MOD_STR_(x) #x
#define MOD_STR(x) MOD_STR_(x)
#define MOD_BASE_VERSION "v" MOD_STR(MOD_BASE_VERSION_MAJOR) "." MOD_STR(MOD_BASE_VERSION_MINOR) "." MOD_STR(MOD_BASE_VERSION_PATCH) "." MOD_STR(MOD_BASE_VERSION_BUILD)
#define MOD_DASH_VERSION MOD_STR(MOD_DASH_VERSION_MAJOR) "." MOD_STR(MOD_DASH_VERSION_MINOR)
#define MOD_VERSION	MOD_BASE_VERSION "+" MOD_DASH_VERSION
#define MOD_VERSION_NUM	MOD_VERSION " Dash Mod Edition"
#define MOD_WINDOW_TITLE "BBCF IM"
// Shown after the mod version in the title of the F1 window.
#define MOD_DASH_BUTTON_TITLE "+ Dash Button " MOD_DASH_VERSION

// Minimum installed version that can autoupdate directly to this release.
// Bump this when the zip format changes in a way that older IsAllowedEntryPath
// validators would reject (e.g. new file types at the zip root). Users below
// this version are automatically offered the nearest compatible intermediate
// release instead, then chain-update on the next session.
// Leave at "v3.110" when the zip format is unchanged.
#define MOD_MINIMUM_FROM_VERSION "v7.2"

// Update check ON: the release address below (and Updater/UpdateModels.cpp) points at this fork's own
// releases (LungsterX/BBCF-Improvement-Mod-Dash), never at an upstream repo. Set to 1 to switch the check off.
#define MOD_FORCE_DISABLE_UPDATE_CHECK 0

// Links
#define MOD_LINK_DISCORD L"https://discord.gg/j2mCX9s"
#define MOD_LINK_FORUM L"https://steamcommunity.com/app/586140/discussions/0/3195868146163014015/"
#define MOD_LINK_GITHUB L"https://github.com/LungsterX/BBCF-Improvement-Mod-Dash/releases"
#define MOD_LINK_API_GITHUB_RELEASE L"https://api.github.com/repos/LungsterX/BBCF-Improvement-Mod-Dash/releases/latest"
#define REPLAY_DB_FRONTEND L"http://89.167.76.6:2000/"
 
