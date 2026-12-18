#pragma once

#include <string>
#include <vector>

// Ported from BBCF-Improvement-Mod 3.110's Patches section. Each Patch is a small,
// independently toggleable byte-patch against the game's own code (not a hook that runs
// mod code - it overwrites a handful of instruction bytes directly). See PagePatches.cpp
// for the menu section that lists these.
struct Patch
{
  const char* name;
  const char* tooltip;
  bool* enabledSetting;
  void (*enable)();
  void (*disable)();
  std::string settingName;
  bool enabled = false;
};

class PatchManager
{
  public:
    // Diffs each patch's live `enabled` state against its settings.ini-backed
    // `enabledSetting` and calls enable()/disable() (and persists the change) for any
    // that changed. Safe to call every frame; it's a no-op once everything matches.
    static void ApplyPatches();
    static std::vector<Patch> GetPatches();
};
