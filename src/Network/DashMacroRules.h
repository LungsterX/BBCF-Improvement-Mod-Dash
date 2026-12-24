#pragma once
#include <cstdint>
#include "Core/info.h" // plain #defines only

// The Dash Macro rules shared by both players. Plain data and logic only (no game or
// Windows headers), so it can be checked outside the game.
namespace DashMacroRules
{
	// The Dash Button versions this build knows how to play. The protocol number sent to the
	// opponent is the Dash Button version, not the build's own version. Two different numbers must not
	// play with the macro on, because the two games would simulate different things. The older
	// numbers are kept for watching replays. Only this number is checked, not the base mod version.
	// kLatestVersion is built from Core/info.h (1.1 -> 11): when a new Dash Button version is
	// added, bump MOD_DASH_VERSION_MINOR and teach IsKnownVersion about it.
	constexpr uint8_t kVersion10 = 10;
	constexpr uint8_t kVersion11 = 11;
	constexpr uint8_t kVersion12 = 12;
	constexpr uint8_t kVersion13 = 13;
	constexpr uint8_t kLatestVersion = MOD_DASH_VERSION_MAJOR * 10 + MOD_DASH_VERSION_MINOR;
	static_assert(kLatestVersion == kVersion13, "info.h has a Dash Button version this build has no rules for");

	inline bool IsKnownVersion(int version)
	{
		return version == kVersion10 || version == kVersion11 || version == kVersion12 || version == kVersion13;
	}

	// The Dash Button version a replay name carries: "Dash1.3_x.dat" / "dash1.3-x.dat" -> 13,
	// plain "Dash_x.dat" / "dash-x.dat" -> 12. 0 when it is not a Dash name.
	// prefix receives the length of the marker, including its separator.
	inline int VersionFromName(const char* name, int* prefix = nullptr)
	{
		const char* marker = "dash";
		int i = 0;
		for (; marker[i]; i++)
			if ((name[i] | 0x20) != marker[i])
				return 0;
		int version = kVersion12;
		if (name[i] == ' ')
			i++;
		if (name[i] >= '0' && name[i] <= '9' && name[i + 1] == '.' && name[i + 2] >= '0' && name[i + 2] <= '9')
		{
			version = (name[i] - '0') * 10 + (name[i + 2] - '0');
			i += 3;
		}
		if (name[i] != '-' && name[i] != '_')
			return 0;
		if (prefix)
			*prefix = i + 1;
		return version;
	}

	// The value stored in settings.ini, or the newest version when it holds something unknown.
	inline uint8_t SanitizeVersion(int version)
	{
		return IsKnownVersion(version) ? static_cast<uint8_t>(version) : kLatestVersion;
	}

	// 1.1: a Dash Button press made while holding a downward direction does nothing, on the ground or in the air.
	inline bool DownPressLocked(int version)
	{
		return version >= kVersion11;
	}

	// 1.2: forward or back is worked out separately for each facing, so a side switch cannot flip a dash.
	inline bool PerFacingDirection(int version)
	{
		return version >= kVersion12;
	}

	// 1.2: Dash and an attack pressed while walking both come out, as they do from standing.
	inline bool DashAttackFromWalk(int version)
	{
		return version >= kVersion12;
	}

	// 1.3: Stylish SP sees the real direction, so Dash + SP in neutral is the neutral special.
	inline bool SpecialUsesRealDirection(int version)
	{
		return version >= kVersion13;
	}

	// 1.3: a Dash Button backdash has no buffer. It is asked for on the press frame only.
	inline int BackDashFrames(int version)
	{
		return version >= kVersion13 ? 1 : 3;
	}

	constexpr uint8_t kBaseMajor = MOD_BASE_VERSION_MAJOR;
	constexpr uint8_t kBaseMinor = MOD_BASE_VERSION_MINOR;
	constexpr uint8_t kBasePatch = MOD_BASE_VERSION_PATCH;

	struct Payload
	{
		uint8_t protocol;   // the sender's Dash Button version: 12 for 1.2
		uint8_t myDash;     // sender's "Dash Button on Taunt"
		uint8_t myAllow;    // sender's "Allow Opponent to use the Dash Button"
		uint8_t hasYours;   // sender has received the receiver's two settings...
		uint8_t yourDash;   // ...and these are what it received
		uint8_t yourAllow;
		uint8_t latched;    // sender has fixed the rule for the current match...
		uint8_t p1Dashes;   // ...to this (spectators follow it)
		uint8_t p2Dashes;
		uint8_t baseMajor;  // base mod version, 8.9.4 at the time of writing; sent but not compared
		uint8_t baseMinor;
		uint8_t basePatch;
	};

	// Both sides have seen each other's current settings.
	inline bool Agreed(const Payload& fromOpponent, bool myDash, bool myAllow)
	{
		return fromOpponent.hasYours
			&& (fromOpponent.yourDash != 0) == myDash
			&& (fromOpponent.yourAllow != 0) == myAllow;
	}

	// A player dashes only if their Dash Macro is on AND the other player allows it.
	// Without agreement nobody does.
	inline void Decide(int myIndex, bool myDash, bool myAllow, const Payload* fromOpponent,
		bool& p1Dashes, bool& p2Dashes)
	{
		bool dashes[2] = { false, false };
		if (myIndex >= 0 && myIndex <= 1 && fromOpponent && Agreed(*fromOpponent, myDash, myAllow))
		{
			dashes[myIndex] = myDash && fromOpponent->myAllow != 0;
			dashes[1 - myIndex] = fromOpponent->myDash != 0 && myAllow;
		}
		p1Dashes = dashes[0];
		p2Dashes = dashes[1];
	}

	// The blue line in the Online window.
	inline const char* Summary(bool myDash, bool myAllow, bool oppDash, bool oppAllow)
	{
		// Index bits: myDash, myAllow, oppDash, oppAllow.
		static const char* const kText[16] = {
			/* 0000 */ "Neither player can use the Dash Button.",
			/* 0001 */ "Only you may use the Dash Button, but you have it turned OFF.",
			/* 0010 */ "Neither player can use the Dash Button. Your opponent has it ON, but you don't allow it.",
			/* 0011 */ "Only you may use the Dash Button, but you have it turned OFF. Your opponent has it ON, but you don't allow it.",
			/* 0100 */ "Only your opponent may use the Dash Button, but they have it turned OFF.",
			/* 0101 */ "Both players may use the Dash Button, but you both have it turned OFF.",
			/* 0110 */ "Only your opponent can use the Dash Button.",
			/* 0111 */ "Both players may use the Dash Button, but you have it turned OFF.",
			/* 1000 */ "Neither player can use the Dash Button. You have it ON, but your opponent doesn't allow it.",
			/* 1001 */ "Only you can use the Dash Button.",
			/* 1010 */ "Neither player can use the Dash Button. You both have it ON, but neither of you allows it.",
			/* 1011 */ "Only you can use the Dash Button. Your opponent has it ON, but you don't allow it.",
			/* 1100 */ "Only your opponent may use the Dash Button, but they have it turned OFF. You have it ON, but they don't allow it.",
			/* 1101 */ "Both players may use the Dash Button, but your opponent has it turned OFF.",
			/* 1110 */ "Only your opponent can use the Dash Button. You have it ON, but they don't allow it.",
			/* 1111 */ "Both players can use the Dash Button.",
		};
		return kText[(myDash ? 8 : 0) | (myAllow ? 4 : 0) | (oppDash ? 2 : 0) | (oppAllow ? 1 : 0)];
	}
}
