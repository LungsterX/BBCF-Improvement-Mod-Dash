#pragma once
#include "DashMacroRules.h"
#include "Packet.h"

// Exchanges the Dash Macro settings and the picked Dash Button version between the players of an online match and fixes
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
	// The Dash Button version whose rules apply right now: 10 = 1.0, 11 = 1.1. Online, the version of the
	// match, fixed when it starts: a player's own pick, or for a spectator the one the players picked (the
	// spectator's own setting is never touched). In Replay Theater, the replay's version. Offline, the
	// setting. Only meaningful when IsActiveFor says the player dashes.
	int GetActiveVersion();
	// The version picked in the F2 window dropdown: 10 or 11.
	int GetMyVersion();
	// Replay Theater: the version the replay was played with, chosen with its own dropdown (not saved).
	int GetReplayVersion();
	void SetReplayVersion(int version);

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
	// version: 10 or 11, as stored by the database for this replay; 0 when it didn't say (the replay then
	// plays with the version picked in the Replay Theater dropdown, which starts as our own pick).
	void MarkDashReplay(const void* replayFile, int version = 0);

	// For the Online window.
	bool IsShowingOpponent();          // online, matched, and this player is not spectating
	bool GetOpponent(bool& dash, bool& allow); // false: opponent doesn't have this feature
	// Only meaningful when GetOpponent is false: their mod has Dash Macro, but another version.
	bool OpponentHasDifferentVersion();
	// The Dash Button version of an opponent whose settings we turned away because it isn't ours (10 or 11,
	// or the raw number of a version this build doesn't know), else 0. It can equal ours for a moment after
	// we change our own pick, until their next packet arrives.
	int OpponentVersion();
	bool FailedToConfirm();            // this match started before the settings were confirmed
}
