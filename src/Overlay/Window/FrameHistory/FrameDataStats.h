#pragma once

#include "Game/CharData.h"

// The numbers on the extra-information row of the Input History meter (the row next to the
// Startup / Current / Total / Advantage line): flash, hitstop, stun, gap, damage and chip.
//
// Everything is kept per player and tracked on that player's own events, so two things
// happening on neighbouring frames can never be added to the wrong player:
//   flash   - the player's own super flash flag (superflashTime > 0). A new flash starts on
//             that player's rising edge, even if the other player's flash is still running or
//             ends on that very frame.
//   hitstop - consecutive frames the game's hitstop field is above 0 for the player (counted
//             up from 1), not counting super flash.
//   stun    - blockstun / hitstun length, read from the history bar by the window.
//   gap     - the free frames between two stuns.
//   damage  - what the player dealt in the current / last combo (HP the opponent lost while
//             in hitstun).
//   chip    - what the player took while blocking, since the last real hit or fresh blockstring.
//
// Each shown figure stays visible for kVisibleSeconds after it last changed, then disappears.
class FrameDataStats
{
public:
	// The order the items are drawn in. Items that are not showing are skipped, the others
	// keep this order. To change the order, change it here.
	enum Slot { Slot_Flash = 0, Slot_Hitstop, Slot_Stun, Slot_Gap, Slot_Damage, Slot_Chip, Slot_Count };

	static constexpr double kVisibleSeconds = 5.0;

	void Reset();

	// Once per render frame. worldFrame is *g_gameVals.pFrameCount; worldTimeMoved says the
	// game advanced since the last call. gap1 / gap2 are the Frame Advantage window's gap
	// values (> 0 only while they are known, -1 otherwise).
	void Update(const CharData* p1, const CharData* p2, int worldFrame, bool worldTimeMoved,
	            int gap1, int gap2);

	// The window reads the stun run off the history bar and reports it here every draw. `key`
	// identifies the run (the id of its first column) so two runs of the same length each
	// restart the timer.
	void NoteStun(int player, int value, bool blocked, long long key);

	// Bit 0 = P1, bit 1 = P2: players whose flash flag is up right now. The history skips the
	// frozen frames of these players, so they are not squares and not part of Current / Total.
	unsigned FlashMask() const { return m_flashMask; }

	// True while the player is in hitstop (the stun count starts after it ends).
	bool HitstopActive(int player) const { return m_hitstopCount[player] >= 1 && m_hitstopUp[player]; }

	// The figure for a slot and whether it should be drawn right now. For Slot_Stun,
	// `blocked` says blockstun (true) or hitstun (false).
	bool Visible(int player, Slot slot, int& value, bool* blocked = nullptr) const;

private:
	static const int kPlayers = 2;
	static const int kFreshBlockstringFrames = 30; // same cap as the gap itself
	static const int kPendingTicks = 3;            // HP loss waits this long (hitstop not counted) for its stun flag

	static double Now();
	void Touch(int player, Slot slot, int value);

	bool m_started = false;
	int m_lastWorldFrame = 0;

	// What is shown, and when it last changed (real time).
	int m_shown[kPlayers][Slot_Count] = {};
	double m_stamp[kPlayers][Slot_Count] = {};
	bool m_stunBlocked[kPlayers] = {};
	long long m_stunKey[kPlayers] = { -1, -1 };

	// flash
	unsigned m_flashMask = 0;
	bool m_flashUp[kPlayers] = {};
	bool m_flagSeen[kPlayers] = {};  // the game's flag on the latest world tick
	bool m_frozen[kPlayers] = {};    // the flag on the tick before: the real flash frames
	int m_flashFrames[kPlayers] = {};
	int m_flashPeak[kPlayers] = {};
	int m_flashLogTicks[kPlayers] = {};

	// hitstop
	bool m_hitstopUp[kPlayers] = {};
	int m_hitstopCount[kPlayers] = {};
	int m_hitstopLogTicks[kPlayers] = {};
	// Last tick's values, to see a player start moving again while the field is still up.
	// Per player: on a counter hit the defender's field outlasts the attacker's, so the attacker
	// being free must not end the defender's count.
	bool m_freezeOver[kPlayers] = {};
	int m_lastField[kPlayers] = {};
	int m_lastActionTime[kPlayers] = {};
	int m_lastStateCount[kPlayers] = {};

	// damage / chip
	bool m_hpValid[kPlayers] = {};
	int m_hp[kPlayers] = {};
	bool m_comboLive[kPlayers] = {};
	int m_damage[kPlayers] = {};
	int m_chip[kPlayers] = {};
	bool m_wasBlocking[kPlayers] = {};
	int m_lastHitstun[kPlayers] = {};
	int m_freeTicks[kPlayers] = {};
	// HP lost on a tick where neither a block nor a hit flag was up yet (the first hit of a
	// string): waits a couple of ticks for the flag, then counts as chip or damage.
	int m_pendingLoss[kPlayers] = {};
	int m_pendingAge[kPlayers] = {};

	// gap
	int m_gap[kPlayers] = {};
};
