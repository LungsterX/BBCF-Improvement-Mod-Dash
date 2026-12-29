#pragma once

#include <string>

// Combo hunt tool (first version): searches the timing of each step of a route in training mode.
// Built on the TAS editor's savestate and input playback; every trial starts from its base state.
// Route and results live in BBCF_IM\ComboHunt\. See docs/ComboHunt.md.
namespace ComboHunt
{
	// Game thread, once per battle frame: records what the running trial looks like.
	void OnGameFrame();
	// Overlay, once per rendered frame while TAS mode is active: judges trials, starts the next.
	void Update();
	// Drops a running hunt (TAS mode was left).
	void Cancel();
	// Milliseconds of extra game ticks wanted per displayed frame (turbo); 0 = none.
	int TurboBudgetMs();
	// An extra tick did not advance the game frame: turbo is switched off.
	void TurboFailed();
	struct HuntSettings
	{
		int maxGap;
		bool crouching, stopAtFirst, skipDuplicates, turbo, turboWatch, reuse, record, vary;
	};
	// Starts a hunt of the typed route (combo.txt) with these settings (the second copy).
	void StartWith(const HuntSettings& settings);
	// The fixed check route (5B > 5C > 3C) with fixed settings, to compare two games.
	void StartCheck(bool crouching);
	bool IsRunning();
	const std::string& GetStatus();
	// Controls, drawn inside the TAS combo editor.
	void DrawSection();
}
