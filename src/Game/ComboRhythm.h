#pragma once

// Rhythm practice for a combo hunt chart (BBCF_IM\\ComboHunt\\chart.txt): six button lanes,
// notes falling to a hit line, each press judged against the frames the hunt saw working.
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
