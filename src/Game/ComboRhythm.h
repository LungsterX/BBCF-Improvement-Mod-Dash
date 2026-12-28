#pragma once

// Rhythm practice for a combo hunt chart (BBCF_IM\\ComboHunt\\chart.txt): six button lanes and one for movement,
// notes falling to a hit line, each press judged by what the game then does, against the hunt's map of working presses.
namespace ComboRhythm
{
	// Game thread, once per battle frame: reads P1's buttons and judges them.
	void OnGameFrame();
	// The button that opens or closes practice, for the combo hunt panel.
	void DrawButton();
	// The lanes. Call every displayed frame: practice runs with TAS mode off.
	void DrawWindow();
	// True once after practice was opened: TAS mode has to be left so the game runs.
	bool TakeStartRequest();
}
