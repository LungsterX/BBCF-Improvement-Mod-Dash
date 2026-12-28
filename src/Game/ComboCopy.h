#pragma once

#include "Game/ComboHunt.h"

// Combo hunt, stage 1 of parallel copies: one VISIBLE second copy of the game that goes straight
// to a training match, puts both characters where this game's are, and runs the check route or
// this game's hunt.
// See docs/ComboHunt.md.
namespace ComboCopy
{
	// True in the second copy (BBCF_IM_COMBO_COPY is set).
	bool IsCopy();
	// The second copy, once per rendered frame.
	void OnFrame();
	// Starts the copy on the typed route (combo.txt) with these settings.
	void StartHunt(const ComboHunt::HuntSettings& settings);
	// Buttons and status, drawn inside the combo hunt section of this game.
	void Draw(bool crouching);
}
