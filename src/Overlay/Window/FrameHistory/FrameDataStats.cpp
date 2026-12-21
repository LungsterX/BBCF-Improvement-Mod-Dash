#include "FrameDataStats.h"

#include "Core/logger.h"

#include <chrono>

double FrameDataStats::Now()
{
	using namespace std::chrono;
	return duration<double>(steady_clock::now().time_since_epoch()).count();
}

void FrameDataStats::Reset()
{
	*this = FrameDataStats();
}

void FrameDataStats::Touch(int player, Slot slot, int value)
{
	// A figure of 0 means "nothing happened (yet)": the last real number stays on screen until
	// its time is up, and a counter that restarts from 0 does not blank it.
	if (value <= 0)
		return;
	if (value != m_shown[player][slot])
	{
		m_shown[player][slot] = value;
		m_stamp[player][slot] = Now();
	}
}

void FrameDataStats::NoteStun(int player, int value, bool blocked, long long key)
{
	if (value <= 0)
		return;
	if (value != m_shown[player][Slot_Stun] || key != m_stunKey[player] || blocked != m_stunBlocked[player])
	{
		m_shown[player][Slot_Stun] = value;
		m_stamp[player][Slot_Stun] = Now();
		m_stunKey[player] = key;
		m_stunBlocked[player] = blocked;
	}
}

bool FrameDataStats::Visible(int player, Slot slot, int& value, bool* blocked) const
{
	value = m_shown[player][slot];
	// Hitstop is the one figure that is real at 0.
	if (value < 0 || (value == 0 && (slot != Slot_Hitstop || m_stamp[player][slot] == 0.0)))
		return false;
	if (slot == Slot_Stun && HitstopActive(player))
		return false; // hitstop first; the stun count begins when it is over
	if (Now() - m_stamp[player][slot] > kVisibleSeconds)
		return false;
	if (blocked)
		*blocked = m_stunBlocked[player];
	return true;
}

void FrameDataStats::Update(const CharData* p1, const CharData* p2, int worldFrame,
                            bool worldTimeMoved, int gap1, int gap2)
{
	if (!p1 || !p2)
		return;

	// The counter went backwards: training mode was reset, or a new round started.
	if (m_started && worldFrame < m_lastWorldFrame)
		Reset();
	m_started = true;
	m_lastWorldFrame = worldFrame;

	const CharData* chars[kPlayers] = { p1, p2 };
	const int gapNow[kPlayers] = { gap1, gap2 };

	// --- flash: each player on their own flag ---
	m_flashMask = 0;
	for (int p = 0; p < kPlayers; ++p)
	{
		const int value = chars[p]->superflashTime;
		// The flag comes up one frame before the freeze: on that frame the move still advances,
		// so it is a normal startup frame. The flash frames are the flag delayed by one world tick.
		if (worldTimeMoved)
		{
			m_frozen[p] = m_flagSeen[p];
			m_flagSeen[p] = value > 0;
		}
		const bool up = m_frozen[p];

		if (up && !m_flashUp[p])
		{
			// This player's flash begins now. Starting it here, on this player's own rising
			// edge, is what keeps a flash that begins right as the other player's ends from
			// being added to the other player's counter.
			m_flashFrames[p] = 0;
			m_flashPeak[p] = 0;
			m_flashLogTicks[p] = 0;
			LOG(2, "[FrameData] P%d flash starts (superflashTime %d, world frame %d, other player flag %d)\n",
				p + 1, value, worldFrame, m_flashUp[1 - p] ? 1 : 0);
		}

		if (up)
		{
			m_flashMask |= (1u << p);
			if (value > m_flashPeak[p])
				m_flashPeak[p] = value;
			if (worldTimeMoved)
				++m_flashFrames[p];
			// The first few ticks of every flash, with both players' fields, so a flag that does
			// not match the real freeze can be read off DEBUG.txt.
			if (m_flashLogTicks[p] < 4)
			{
				++m_flashLogTicks[p];
				LOG(1, "[FrameData] P%d flash tick %d: world %d | P1 superflashTime %d moveSuperflashTime %d actionTime %d hitstop %d | P2 superflashTime %d moveSuperflashTime %d actionTime %d hitstop %d\n",
					p + 1, m_flashLogTicks[p], worldFrame,
					p1->superflashTime, p1->moveSuperflashTime, p1->actionTime, p1->hitstop,
					p2->superflashTime, p2->moveSuperflashTime, p2->actionTime, p2->hitstop);
			}
			Touch(p, Slot_Flash, m_flashFrames[p]);
		}
		else if (m_flashUp[p])
		{
			// If the game's frame counter stood still for the whole flash, no tick was
			// counted; the flag's own highest value is the best figure left.
			if (m_flashFrames[p] == 0 && m_flashPeak[p] > 0)
				m_flashFrames[p] = m_flashPeak[p];
			Touch(p, Slot_Flash, m_flashFrames[p]);
			LOG(2, "[FrameData] P%d flash ends: %d frame(s) counted, flag peaked at %d, world frame %d\n",
				p + 1, m_flashFrames[p], m_flashPeak[p], worldFrame);
		}

		m_flashUp[p] = up;
	}

	if (!worldTimeMoved)
		return;

	// --- hitstop: the game's own countdown field, counted up from 1 ---
	// The field is above 0 for exactly the frozen frames (DEBUG.txt showed it going 12, 11, 10 ...
	// on both players at once), so the count starts on the first frame it is above 0 and ends on
	// the last one. The animation standing still is NOT used any more: that could only be seen a
	// frame late and kept counting after the freeze was over. Super flash is not hitstop.
	// The field can still be above 0 on the first frame a player already moves (a cancel or
	// jump cancel comes out there). That frame is not hitstop, so that player's count stops before it.
	// This is decided per player from that player's own field: on a counter hit the defender is
	// frozen longer than the attacker, and the attacker moving again must not cut the defender's
	// count short.
	bool newHit = false;
	for (int p = 0; p < kPlayers; ++p)
		if (chars[p]->hitstop > m_lastField[p])
			newHit = true;
	for (int p = 0; p < kPlayers; ++p)
	{
		const CharData* c = chars[p];
		if (newHit || c->hitstop == 0)
			m_freezeOver[p] = false;
		else if (m_flashMask == 0)
		{
			const bool stunned = c->hitstun > 0 || c->blockstun > 0 || c->moveSpecialBlockstun > 0;
			if (!m_freezeOver[p] && !stunned && m_hitstopCount[p] >= 2 &&
				(c->stateChangedCount != m_lastStateCount[p] || c->actionTime > m_lastActionTime[p]))
			{
				m_freezeOver[p] = true;
				const CharData* o = chars[1 - p];
				LOG(1, "[FrameData] P%d moves again with hitstop field %d after %d frame(s); P%d field %d (%s)\n",
					p + 1, c->hitstop, m_hitstopCount[p], 2 - p, o->hitstop,
					o->hitstop > 0 ? "other player still frozen, its count goes on" : "both done");
			}
		}
	}
	for (int p = 0; p < kPlayers; ++p)
	{
		m_lastField[p] = chars[p]->hitstop;
		m_lastActionTime[p] = chars[p]->actionTime;
		m_lastStateCount[p] = chars[p]->stateChangedCount;
	}

	for (int p = 0; p < kPlayers; ++p)
	{
		const CharData* c = chars[p];
		const bool frozen = m_flashMask == 0 && c->hitstop > 0;
		if (frozen && m_freezeOver[p])
			continue; // the figure stays where it ended
		if (frozen)
		{
			if (m_hitstopCount[p] == 0)
				m_hitstopLogTicks[p] = 0;
			++m_hitstopCount[p];
			// Every frame of the first hits is logged (first, second, ... and the last one below),
			// so the count can be checked against the field in DEBUG.txt.
			if (m_hitstopLogTicks[p] < 40)
			{
				++m_hitstopLogTicks[p];
				LOG(1, "[FrameData] P%d hitstop count %d: world %d hitstop field %d actionTime %d blockstun %d hitstun %d\n",
					p + 1, m_hitstopCount[p], worldFrame, c->hitstop, c->actionTime, c->blockstun, c->hitstun);
			}
			m_hitstopUp[p] = true;
			// The frame the hit connects on is hitstop 0. Touch() drops zeros, so set it here.
			m_shown[p][Slot_Hitstop] = m_hitstopCount[p] - 1;
			m_stamp[p][Slot_Hitstop] = Now();
		}
		else if (m_flashMask == 0)
		{
			if (m_hitstopCount[p] > 0)
				LOG(1, "[FrameData] P%d hitstop over after %d frame(s): world %d hitstop field %d blockstun %d hitstun %d\n",
					p + 1, m_hitstopCount[p], worldFrame, c->hitstop, c->blockstun, c->hitstun);
			m_hitstopCount[p] = 0;
			m_hitstopUp[p] = false;
		}
	}

	// --- gap: keep the last known value until the next stun ---
	for (int p = 0; p < kPlayers; ++p)
	{
		if (gapNow[p] > 0)
		{
			m_gap[p] = gapNow[p];
			Touch(p, Slot_Gap, m_gap[p]);
		}
	}

	// --- stun edges, damage and chip ---
	for (int side = 0; side < kPlayers; ++side)
	{
		const CharData* def = chars[side];
		const int atk = 1 - side;

		const bool blocking = def->blockstun > 0 || def->moveSpecialBlockstun > 0;
		const bool hitStun = def->hitstun > 0;

		// The hitstun figure is the game's own value (the one Combo data shows), taken on each new
		// hit. Counting squares on the bar went wrong for states such as freeze.
		if (hitStun && (newHit || def->hitstun > m_lastHitstun[side]))
			NoteStun(side, def->hitstun, false, worldFrame);
		m_lastHitstun[side] = def->hitstun;

		if (blocking || hitStun)
		{
			// A blockstring that starts after a long free spell is a new one: its chip starts
			// from zero, and the gap of the string before it no longer applies. The numbers on
			// screen stay until their time is up; only the running totals start over.
			if (blocking && !m_wasBlocking[side] && m_freeTicks[side] >= kFreshBlockstringFrames)
			{
				m_chip[side] = 0;
				m_gap[side] = 0;
			}
			m_freeTicks[side] = 0;
		}
		else if (m_flashMask == 0 && m_freeTicks[side] < 0x7fffffff)
		{
			// super flash frames do not count as free time
			++m_freeTicks[side];
		}
		m_wasBlocking[side] = blocking;

		if (m_freeTicks[side] == kFreshBlockstringFrames + 1)
			m_gap[side] = 0;

		const int hp = def->currentHP;
		if (!m_hpValid[side])
		{
			m_hpValid[side] = true;
			m_hp[side] = hp;
			continue;
		}

		const int delta = m_hp[side] - hp;
		m_hp[side] = hp;

		// The defender's combo counter lives on the defender (the Combo Data window reads it
		// the same way). Once it is back to 0 and the defender is out of hitstun the combo
		// is over, and the next hit starts a new damage total.
		if (def->hitCount == 0 && !hitStun)
			m_comboLive[atk] = false;

		auto addDamage = [&](int amount) {
			if (!m_comboLive[atk] || def->hitCount == 1)
				m_damage[atk] = 0;
			m_comboLive[atk] = true;
			m_damage[atk] += amount;
			Touch(atk, Slot_Damage, m_damage[atk]);
			// a real hit ends the chip count of the string before it
			m_chip[0] = 0;
			m_chip[1] = 0;
		};
		auto addChip = [&](int amount) {
			m_chip[side] += amount;
			Touch(side, Slot_Chip, m_chip[side]);
		};

		if (delta > 0)
		{
			if (blocking)
				addChip(delta);
			else if (hitStun || def->hitCount > 0)
				addDamage(delta);
			else
			{
				// HP dropped before the block / hit flag came up (the first hit of a string):
				// hold it for a couple of ticks instead of dropping it.
				m_pendingLoss[side] += delta;
				m_pendingAge[side] = 0;
			}
		}
		else if (m_pendingLoss[side] > 0)
		{
			if (blocking)
			{
				addChip(m_pendingLoss[side]);
				m_pendingLoss[side] = 0;
			}
			else if (hitStun || def->hitCount > 0)
			{
				addDamage(m_pendingLoss[side]);
				m_pendingLoss[side] = 0;
			}
			else if (!m_hitstopUp[side] && !m_hitstopUp[atk] && ++m_pendingAge[side] > kPendingTicks)
			{
				// Anything else (poison, self damage, scripted drains) is not a hit and is left out.
				m_pendingLoss[side] = 0;
			}
		}
		// A loss that arrives while another is still pending resolves together with it.
		if (delta > 0 && m_pendingLoss[side] > 0 && (blocking || hitStun || def->hitCount > 0))
		{
			if (blocking) addChip(m_pendingLoss[side]);
			else addDamage(m_pendingLoss[side]);
			m_pendingLoss[side] = 0;
		}
	}
}
