#include "DashMacroSync.h"

#include "RoomManager.h"

#include "Core/interfaces.h"
#include "Core/logger.h"
#include "Core/Settings.h"
#include "Game/gamestates.h"

#include "Core/utils.h"

#include <cstring>
#include <map>
#include <mutex>
#include <set>

namespace
{
	using DashMacroRules::Payload;

	constexpr DWORD kResendMs = 500;
	constexpr DWORD kForgetMs = 15000;

	struct Peer
	{
		Payload payload;
		DWORD heardAt;
	};

	std::map<uint64_t, Peer> s_peers; // by Steam ID
	// Players whose mod sent us Dash Macro settings in another version of the protocol, by
	// Steam ID, with the time we last heard from them. Only used to say so in the Online window.
	std::map<uint64_t, DWORD> s_otherVersion;
	DWORD s_sentAt = 0;
	bool s_sendNow = false;
	bool s_sentDash = false;
	bool s_sentAllow = false;

	// The decision for the current match. Never changes once made.
	bool s_latched = false;
	bool s_dashes[2] = { false, false };
	bool s_confirmed = true;

	// Replay Theater: one flag per player.
	bool s_inReplay = false;
	// Replay Theater: one switch for the whole match (a match is a Dash match or it is not).
	bool s_replayDash = false;
	uint64_t s_replayKey = 0; // which loaded replay the boxes were last set for
	// Keys of replays known to be Dash matches (see MarkDashReplay).
	std::set<uint64_t> s_dashReplayKeys;
	std::mutex s_dashReplayKeysMutex;

	// A note that older builds wrote at the end of replay files. This build never writes or
	// changes replay files; it only reads such a note, so those old replays still set the boxes.
	constexpr size_t kReplaySize = 0x10000;
	constexpr size_t kMarkerSize = 16;
	constexpr size_t kMarkerOffset = kReplaySize - kMarkerSize;
	constexpr char kMarkerTag[8] = { 'B', 'B', 'I', 'M', 'D', 'A', 'S', 'H' };
	constexpr uint8_t kMarkerVersion = 1;

	bool ReadMarker(const char* buffer, bool& p1, bool& p2)
	{
		const unsigned char* m = reinterpret_cast<const unsigned char*>(buffer) + kMarkerOffset;
		if (memcmp(m, kMarkerTag, sizeof(kMarkerTag)) != 0 || m[8] != kMarkerVersion || m[9] > 1 || m[10] > 1)
			return false;
		p1 = m[9] != 0;
		p2 = m[10] != 0;
		return true;
	}

	// Identifies the replay in the buffer: valid flag, dates and both Steam IDs (header, not inputs).
	// 0 when no replay is loaded.
	uint64_t ReplayKey(const char* buffer)
	{
		uint32_t valid;
		memcpy(&valid, buffer + 0x10, sizeof(valid));
		if (valid != 1)
			return 0;
		uint64_t hash = 1469598103934665603ull;
		auto mix = [&](size_t from, size_t to) {
			for (size_t i = from; i < to; i++)
				hash = (hash ^ static_cast<unsigned char>(buffer[i])) * 1099511628211ull;
		};
		mix(0x20, 0x38);  // date1_int
		mix(0x60, 0x78);  // date2_int
		mix(0x9C, 0xA4);  // p1 Steam ID
		mix(0x166, 0x16E); // p2 Steam ID
		return hash ? hash : 1;
	}

	bool InOnlineMatchmaking()
	{
		RoomManager* room = g_interfaces.pRoomManager;
		return room && DashMacroSync::IsOnlineMode() && room->IsRoomFunctional() && room->IsThisPlayerInMatch();
	}

	bool IsSpectator()
	{
		RoomType type;
		if (g_interfaces.pRoomManager->TryGetRoomType(&type) && type == RoomType_FFA)
			return false;
		return g_interfaces.pRoomManager->IsThisPlayerSpectator();
	}

	const Peer* FindPeer(uint64_t steamID)
	{
		const auto it = s_peers.find(steamID);
		if (it == s_peers.end() || GetTickCount() - it->second.heardAt > kForgetMs)
			return nullptr;
		return &it->second;
	}

	// Steam ID of the other player of this match, or 0 if there isn't one.
	uint64_t FindOpponentSteamID()
	{
		const int opponentIndex = 1 - static_cast<int>(g_interfaces.pRoomManager->GetThisPlayerMatchPlayerIndex());
		for (const IMPlayer& player : g_interfaces.pRoomManager->GetIMPlayersInCurrentMatch())
		{
			const uint64_t steamID = player.steamID.ConvertToUint64();
			if (player.matchPlayerIndex == opponentIndex && !g_interfaces.pRoomManager->IsLocalSteamID(steamID))
				return steamID;
		}
		return 0;
	}

	// The other player of this match, if their mod has sent us its settings.
	const Peer* FindOpponent()
	{
		const uint64_t steamID = FindOpponentSteamID();
		return steamID ? FindPeer(steamID) : nullptr;
	}

	void SendSettings()
	{
		for (const IMPlayer& player : g_interfaces.pRoomManager->GetIMPlayersInCurrentMatch())
		{
			const uint64_t steamID = player.steamID.ConvertToUint64();
			if (g_interfaces.pRoomManager->IsLocalSteamID(steamID))
				continue;

			Payload payload = {};
			payload.protocol = DashMacroRules::kProtocol;
			payload.baseMajor = DashMacroRules::kBaseMajor;
			payload.baseMinor = DashMacroRules::kBaseMinor;
			payload.basePatch = DashMacroRules::kBasePatch;
			payload.myDash = Settings::settingsIni.dashMacroOnTaunt;
			payload.myAllow = Settings::settingsIni.dashMacroOnTaunt;
			if (const Peer* peer = FindPeer(steamID))
			{
				payload.hasYours = 1;
				payload.yourDash = peer->payload.myDash;
				payload.yourAllow = peer->payload.myAllow;
			}
			payload.latched = s_latched;
			payload.p1Dashes = s_dashes[0];
			payload.p2Dashes = s_dashes[1];

			Packet packet = Packet(&payload, sizeof(payload), PacketType_DashMacroSettings, 0);
			g_interfaces.pRoomManager->SendReliablePacket(player.steamID, &packet);
		}
	}

	void Latch()
	{
		if (IsSpectator())
		{
			// Follow what a player decided. Keep trying until one of them has said.
			for (const auto& entry : s_peers)
			{
				if (!entry.second.payload.latched || !FindPeer(entry.first))
					continue;
				s_dashes[0] = entry.second.payload.p1Dashes != 0;
				s_dashes[1] = entry.second.payload.p2Dashes != 0;
				s_latched = true;
				return;
			}
			return;
		}

		const bool myDash = Settings::settingsIni.dashMacroOnTaunt;
		const bool myAllow = Settings::settingsIni.dashMacroOnTaunt;
		const Peer* opponent = FindOpponent();
		DashMacroRules::Decide(g_interfaces.pRoomManager->GetThisPlayerMatchPlayerIndex(), myDash, myAllow,
			opponent ? &opponent->payload : nullptr, s_dashes[0], s_dashes[1]);
		s_confirmed = !opponent || DashMacroRules::Agreed(opponent->payload, myDash, myAllow);
		s_latched = true;
		s_sendNow = true;

		LOG(2, "DashMacro match rule: P1=%d P2=%d opponentFeature=%d confirmed=%d\n",
			s_dashes[0], s_dashes[1], opponent ? 1 : 0, s_confirmed ? 1 : 0);
	}

	void ResetMatchRule()
	{
		s_latched = false;
		s_dashes[0] = s_dashes[1] = false;
		s_confirmed = true;
	}
}

namespace DashMacroSync
{
	bool IsOnlineMode()
	{
		return g_gameVals.pGameMode && *g_gameVals.pGameMode == GameMode_Online;
	}

	bool SettingsLocked()
	{
		return IsOnlineMode() && g_gameVals.pGameState && (isOnVersusScreen() || isInMatch());
	}

	bool IsReplayMode()
	{
		return g_gameVals.pGameMode && *g_gameVals.pGameMode == GameMode_ReplayTheater;
	}

	bool GetReplayDash()
	{
		return s_replayDash;
	}

	void SetReplayDash(bool on)
	{
		s_replayDash = on;
	}

	void MarkDashReplay(const void* replayFile)
	{
		if (!replayFile)
			return;
		const uint64_t key = ReplayKey(static_cast<const char*>(replayFile));
		if (key == 0)
			return;
		std::lock_guard<std::mutex> lock(s_dashReplayKeysMutex);
		s_dashReplayKeys.insert(key);
	}

	void OnUpdate()
	{
		// On entering Replay Theater the Dash Button toggle starts OFF: a replay without a note was made
		// without the Dash Button (any replay made while somebody dashed carries a note), so
		// your own setting must not change how it plays.
		// When the replay carries a note from the match, that sets the toggle instead.
		const bool inReplay = IsReplayMode();
		if (inReplay && !s_inReplay)
		{
			s_replayDash = false;
			s_replayKey = 0;
		}
		s_inReplay = inReplay;

		if (inReplay)
		{
			// Whenever a different replay is loaded, take its note (if any). Edits the user makes
			// to the toggle stay until the next replay is loaded.
			const char* buffer = GetBbcfBaseAdress() + 0x11B0348;
			const uint64_t key = ReplayKey(buffer);
			if (key != 0 && key != s_replayKey)
			{
				s_replayKey = key;
				bool p1, p2;
				if (ReadMarker(buffer, p1, p2))
				{
					// An old note that set only one player counts as on.
					s_replayDash = p1 || p2;
					LOG(2, "DashMacro replay note: P1=%d P2=%d -> %d\n", p1, p2, (int)s_replayDash);
				}
				else
				{
					bool known;
					{
						std::lock_guard<std::mutex> lock(s_dashReplayKeysMutex);
						known = s_dashReplayKeys.count(key) != 0;
					}
					// A replay from our database is a Dash match.
					s_replayDash = known;
					if (known)
						LOG(2, "DashMacro replay from the Dash database: on\n");
				}
			}
		}

		if (!InOnlineMatchmaking())
		{
			s_peers.clear();
			ResetMatchRule();
			return;
		}

		// Outside a match there is no rule yet; the first frame of the next one makes it.
		if (!isInMatch())
			ResetMatchRule();

		if (IsSpectator())
			return;

		const bool dash = Settings::settingsIni.dashMacroOnTaunt;
		const bool allow = Settings::settingsIni.dashMacroOnTaunt;
		if (!s_sendNow && dash == s_sentDash && allow == s_sentAllow && GetTickCount() - s_sentAt < kResendMs)
			return;

		s_sendNow = false;
		s_sentDash = dash;
		s_sentAllow = allow;
		s_sentAt = GetTickCount();
		SendSettings();
	}

	void OnMatchInit()
	{
		ResetMatchRule();
	}

	void RecvPacket(Packet* packet)
	{
		// The protocol number is the first byte in every version, so it can be read even when
		// the rest of the packet has a different size or meaning.
		if (packet->dataSize < 1)
			return;
		if (static_cast<uint8_t>(packet->data[0]) != DashMacroRules::kProtocol)
		{
			s_otherVersion[packet->steamID] = GetTickCount();
			return;
		}
		if (packet->dataSize != sizeof(Payload))
			return;

		Payload payload;
		memcpy(&payload, packet->data, sizeof(payload));
		// Only the Dash Button version (the protocol number above) has to match. The base mod version
		// in the payload is not compared.
		s_otherVersion.erase(packet->steamID);

		const auto it = s_peers.find(packet->steamID);
		// Answer at once when they changed something, so they learn that we have it.
		if (it == s_peers.end() || it->second.payload.myDash != payload.myDash
			|| it->second.payload.myAllow != payload.myAllow)
			s_sendNow = true;

		s_peers[packet->steamID] = Peer{ payload, GetTickCount() };
	}

	bool IsActiveFor(int playerIndex)
	{
		if (IsReplayMode())
			return GetReplayDash();

		bool dashes;
		if (!IsOnlineMode())
			dashes = Settings::settingsIni.dashMacroOnTaunt;
		else if (!InOnlineMatchmaking())
			dashes = false;
		else
		{
			if (!s_latched)
				Latch();
			dashes = s_latched && s_dashes[playerIndex];
		}

		return dashes;
	}

	bool IsDashMatch()
	{
		if (IsReplayMode())
			return false;
		return IsActiveFor(0) && IsActiveFor(1);
	}

	bool IsShowingOpponent()
	{
		return InOnlineMatchmaking() && !IsSpectator();
	}

	bool GetOpponent(bool& dash, bool& allow)
	{
		if (!IsShowingOpponent())
			return false;

		const Peer* opponent = FindOpponent();
		if (!opponent)
			return false;

		dash = opponent->payload.myDash != 0;
		allow = opponent->payload.myAllow != 0;
		return true;
	}

	bool OpponentHasDifferentVersion()
	{
		if (!IsShowingOpponent())
			return false;

		const auto it = s_otherVersion.find(FindOpponentSteamID());
		return it != s_otherVersion.end() && GetTickCount() - it->second <= kForgetMs;
	}

	bool FailedToConfirm()
	{
		return s_latched && !s_confirmed;
	}
}
