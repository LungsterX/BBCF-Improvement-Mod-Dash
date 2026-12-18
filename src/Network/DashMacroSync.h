#pragma once
#include "DashMacroRules.h"
#include "Packet.h"

// Exchanges the two Dash Macro settings between the players of an online match and fixes
// who may dash for the length of each match. Offline, the local checkbox alone decides.
namespace DashMacroSync
{
	bool IsOnlineMode();
	// Checkboxes are greyed out from the versus screen until the match ends.
	bool SettingsLocked();

	void OnUpdate();    // every frame: sends the settings
	void OnMatchInit(); // forgets the previous match's decision
	void RecvPacket(Packet* packet);

	// For the input parser hook. playerIndex: 0 = P1, 1 = P2.
	bool IsActiveFor(int playerIndex);

	// Replay upload: a "Dash match" is one where both players dash (never a replay being watched).
	bool IsDashMatch();

	// Replay Theater: the Taunt/SP of both players is a Dash or not, chosen with one toggle.
	// Off when a replay is entered, or set from the replay's note when it has one; the user can change it.
	bool IsReplayMode();
	bool GetReplayDash();
	void SetReplayDash(bool on);
	// A replay file (0x10000 bytes, same layout as the game's replay buffer) that is known to come from a Dash
	// match, e.g. downloaded from our replay database. Remembered by its key until the game closes; when it is
	// loaded in Replay Theater, the Dash Button toggle is turned on. A note in the file still wins.
	void MarkDashReplay(const void* replayFile);

	// For the Online window.
	bool IsShowingOpponent();          // online, matched, and this player is not spectating
	bool GetOpponent(bool& dash, bool& allow); // false: opponent doesn't have this feature
	// Only meaningful when GetOpponent is false: their mod has Dash Macro, but another version.
	bool OpponentHasDifferentVersion();
	bool FailedToConfirm();            // this match started before the settings were confirmed
}
