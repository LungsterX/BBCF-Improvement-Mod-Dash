#include "DashMacroSync.h"

#include "RoomManager.h"

#include "Core/interfaces.h"
#include "Core/logger.h"
#include "Core/Settings.h"
#include "Game/gamestates.h"
#include "Game/ReplayAi/BotRuntime.h"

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
	// Players whose mod sent us Dash Macro settings for another Dash Button version than the one we
	// play (a spectator follows any version it knows, so this is for players only), by Steam ID.
	// Holds when we last heard from them and the version they sent. Only used to say so in the Online window.
	struct OtherVersion
	{
		DWORD heardAt;
		uint8_t version;
	};
	std::map<uint64_t, OtherVersion> s_otherVersion;
	DWORD s_sentAt = 0;
	bool s_sendNow = false;
	bool s_sentDash = false;
	bool s_sentAllow = false;
	uint8_t s_sentVersion = 0;

	// The decision for the current match. Never changes once made.
	bool s_latched = false;
	bool s_dashes[2] = { false, false };
	bool s_confirmed = true;
	// The Dash Button version the match is played with: our own pick for a player, the one the players
	// sent for a spectator. Never touches the setting itself.
	uint8_t s_matchVersion = 0;

	// Replay Theater: the Dash Button version of the replay. Not saved: starts as our own pick each
	// time a replay is entered and is changed in the Replay Theater dropdown.
	uint8_t s_replayVersion = DashMacroRules::kLatestVersion;

	// Replay Theater: one flag per player.
	bool s_inReplay = false;
	// Replay Theater: one switch for the whole match (a match is a Dash match or it is not).
	bool s_replayDash = false;
	uint64_t s_replayKey = 0; // which loaded replay the boxes were last set for
	// Keys of replays known to be Dash matches (see MarkDashReplay), with the Dash Button version the database
	// says each was played with (10 or 11; 0 = the database didn't say).
	std::map<uint64_t, uint8_t> s_dashReplayKeys;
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

	// The Dash Button version picked in the dropdown (10 or 11).
	uint8_t MyVersion()
	{
		return DashMacroRules::SanitizeVersion(Settings::settingsIni.dashMacroVersion);
	}

	// Spectators take any version they know from the players; players only the one they picked themselves.
	bool IsSpectatorSafe()
	{
		RoomManager* room = g_interfaces.pRoomManager;
		return room && room->IsRoomFunctional() && IsSpectator();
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
		const Peer* peer = steamID ? FindPeer(steamID) : nullptr;
		// A packet stored before we changed our own pick doesn't count any more.
		return peer && peer->payload.protocol == MyVersion() ? peer : nullptr;
	}

	void SendSettings()
	{
		for (const IMPlayer& player : g_interfaces.pRoomManager->GetIMPlayersInCurrentMatch())
		{
			const uint64_t steamID = player.steamID.ConvertToUint64();
			if (g_interfaces.pRoomManager->IsLocalSteamID(steamID))
				continue;
			// Only builds that listed "DSHB" can read the message.
			if (!player.versionKnown || (player.features & ModFeature_DashButton) == 0)
				continue;

			Payload payload = {};
			payload.protocol = MyVersion();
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

			Packet packet = Packet::Tagged(TaggedTag_DashSettings, &payload, sizeof(payload), 0);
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
				if (!entry.second.payload.latched || !FindPeer(entry.first)
					|| !DashMacroRules::IsKnownVersion(entry.second.payload.protocol))
					continue;
				s_dashes[0] = entry.second.payload.p1Dashes != 0;
				s_dashes[1] = entry.second.payload.p2Dashes != 0;
				// Watch the match with the rules the players picked. Our own setting is left alone.
				s_matchVersion = entry.second.payload.protocol;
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
		s_matchVersion = MyVersion();
		s_latched = true;
		s_sendNow = true;

		LOG(2, "DashMacro match rule: P1=%d P2=%d version=%d opponentFeature=%d confirmed=%d\n",
			s_dashes[0], s_dashes[1], s_matchVersion, opponent ? 1 : 0, s_confirmed ? 1 : 0);
	}

	void ResetMatchRule()
	{
		s_latched = false;
		s_dashes[0] = s_dashes[1] = false;
		s_confirmed = true;
		s_matchVersion = 0;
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

	void MarkDashReplay(const void* replayFile, int version)
	{
		if (!replayFile)
			return;
		const uint64_t key = ReplayKey(static_cast<const char*>(replayFile));
		if (key == 0)
			return;
		std::lock_guard<std::mutex> lock(s_dashReplayKeysMutex);
		s_dashReplayKeys[key] = DashMacroRules::IsKnownVersion(version) ? static_cast<uint8_t>(version) : 0;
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
			// Replays don't store the Dash Button version either: start from our own pick.
			s_replayVersion = MyVersion();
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
					uint8_t dbVersion = 0;
					{
						std::lock_guard<std::mutex> lock(s_dashReplayKeysMutex);
						const auto it = s_dashReplayKeys.find(key);
						known = it != s_dashReplayKeys.end();
						if (known)
							dbVersion = it->second;
					}
					// A replay from our database is a Dash match, played with the Dash Button version the
					// database stored for it. Without one (an old database) the version stays our own pick.
					s_replayDash = known;
					if (known)
					{
						if (dbVersion != 0)
							s_replayVersion = dbVersion;
						LOG(2, "DashMacro replay from the Dash database: on, version=%d\n", (int)s_replayVersion);
					}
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

		// The version can be changed in the lobby: what we heard from players under the old pick now
		// belongs to another version, so it must not count as the opponent's settings.
		const uint8_t version = MyVersion();
		for (auto it = s_peers.begin(); it != s_peers.end();)
		{
			if (it->second.payload.protocol != version)
			{
				s_otherVersion[it->first] = OtherVersion{ it->second.heardAt, it->second.payload.protocol };
				it = s_peers.erase(it);
			}
			else
				++it;
		}

		const bool dash = Settings::settingsIni.dashMacroOnTaunt;
		const bool allow = Settings::settingsIni.dashMacroOnTaunt;
		if (!s_sendNow && dash == s_sentDash && allow == s_sentAllow && version == s_sentVersion
			&& GetTickCount() - s_sentAt < kResendMs)
			return;

		s_sendNow = false;
		s_sentDash = dash;
		s_sentAllow = allow;
		s_sentVersion = version;
		s_sentAt = GetTickCount();
		SendSettings();
	}

	void OnMatchInit()
	{
		ResetMatchRule();
	}

	void RecvPacket(Packet* packet)
	{
		Payload payload;
		memcpy(&payload, packet->data + sizeof(TaggedHead), sizeof(payload));
		const uint8_t version = payload.protocol;

		// A player plays only against someone who picked the same version as themselves. A spectator
		// follows the players, so it accepts every version it has rules for.
		const bool known = DashMacroRules::IsKnownVersion(version);
		if (!known || (version != MyVersion() && !IsSpectatorSafe()))
		{
			s_peers.erase(packet->steamID);
			s_otherVersion[packet->steamID] = OtherVersion{ GetTickCount(), version };
			return;
		}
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
		{
			// A Ghost Bot's inputs come from replays where Taunt and SP meant Taunt and SP,
			// so the side it is driving never dashes.
			dashes = Settings::settingsIni.dashMacroOnTaunt
				&& BotRuntime::DrivenSide(0) != playerIndex && BotRuntime::DrivenSide(1) != playerIndex;
		}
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

	int GetMyVersion()
	{
		return MyVersion();
	}

	int GetActiveVersion()
	{
		if (IsReplayMode())
			return s_replayVersion;
		// Online the rules are fixed when the match starts (see Latch); offline the setting is read live,
		// like the checkbox.
		if (IsOnlineMode() && s_latched && s_matchVersion != 0)
			return s_matchVersion;
		return MyVersion();
	}

	int GetReplayVersion()
	{
		return s_replayVersion;
	}

	void SetReplayVersion(int version)
	{
		s_replayVersion = DashMacroRules::SanitizeVersion(version);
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
		const int version = OpponentVersion();
		return version != 0 && version != MyVersion();
	}

	int OpponentVersion()
	{
		if (!IsShowingOpponent())
			return 0;

		const auto it = s_otherVersion.find(FindOpponentSteamID());
		if (it == s_otherVersion.end() || GetTickCount() - it->second.heardAt > kForgetMs)
			return 0;
		return it->second.version;
	}

	bool FailedToConfirm()
	{
		return s_latched && !s_confirmed;
	}
}
