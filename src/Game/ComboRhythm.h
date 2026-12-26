#pragma once

// Rhythm practice for a combo hunt chart (BBCF_IM\\ComboHunt\\chart.txt): six button lanes,
// notes falling to a hit line, each press judged against the frames the hunt saw working.
namespace ComboRhythm
{
	// Game thread, once per battle frame: reads P1's buttons and judges them.
	void OnGameFrame();
	// Controls and the lanes; call while TAS mode is off (the game has to run).
	void Draw();
}
