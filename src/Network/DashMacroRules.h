#pragma once
#include <cstdint>
#include "Core/info.h" // plain #defines only

// The Dash Macro rules shared by both players. Plain data and logic only (no game or
// Windows headers), so it can be checked outside the game.
namespace DashMacroRules
{
	// Built from the Dash Button version in Core/info.h (1.0 -> 10, 1.1 -> 11), so bumping
	// MOD_DASH_VERSION_MINOR when the dash behaviour changes is all it takes. Two different
	// numbers must not play with the macro on, because the two games would simulate
	// different things. Only this number is checked: the base mod version is not compared.
	constexpr uint8_t kProtocol = MOD_DASH_VERSION_MAJOR * 10 + MOD_DASH_VERSION_MINOR;
	constexpr uint8_t kBaseMajor = MOD_BASE_VERSION_MAJOR;
	constexpr uint8_t kBaseMinor = MOD_BASE_VERSION_MINOR;
	constexpr uint8_t kBasePatch = MOD_BASE_VERSION_PATCH;
	static_assert(MOD_DASH_VERSION_MAJOR >= 0 && MOD_DASH_VERSION_MINOR >= 0 && MOD_DASH_VERSION_MINOR <= 9
		&& kProtocol <= 255, "Dash Button version must be X.0 to X.9 and below 25.9");

	struct Payload
	{
		uint8_t protocol;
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
