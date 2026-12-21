#include "RoomWindow.h"

#include "Core/info.h"
#include "Core/Localization.h"
#include "Core/Settings.h"
#include "Core/interfaces.h"
#include "Core/utils.h"
#include "Game/PerformanceMonitor.h"
#include "Game/gamestates.h"
#include "Game/Room/RoomMemberEntry.h"
#include "Network/DashMacroSync.h"
#include "Network/RoomManager.h"
#include "Overlay/imgui_utils.h"
#include "Overlay/WindowManager.h"
#include "Overlay/Widget/ActiveGameModeWidget.h"
#include "Overlay/Widget/GameModeSelectWidget.h"
#include "Overlay/Widget/StageSelectWidget.h"
#include "Overlay/Window/MainMenu/MainMenuPages.h"
#include "Overlay/Window/PaletteEditorWindow.h"
#include "Overlay/Window/PerfStatsWindow.h"
#include "Overlay/Window/ScrWindow.h"

#include "imgui_internal.h"

#include <cstdio>
#include <string>
#include <vector>

namespace
{
	using namespace PerformanceMonitor;

	// ---- remembered layout (menus.ini) ---------------------------------------------------

	enum Section
	{
		Section_Players,
		Section_Match,
		Section_Palettes,
		Section_InputDelay,
		Section_Rematch,
		Section_DashMacro,
		Section_Count
	};

	const char* const kSectionIniNames[Section_Count] = { "Players", "Match", "Palettes", "InputDelay", "Rematch", "DashMacro" };
	bool g_sectionOpen[Section_Count] = { true, true, true, true, true, true };

	const ImVec4 kGood(0.45f, 0.90f, 0.45f, 1.0f);
	const ImVec4 kWarn(1.00f, 0.65f, 0.20f, 1.0f);

	// HoverTooltip does not wrap, and these are sentences: same delay, wrapped like the (?) markers.
	void WrappedTip(const char* text)
	{
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay))
			ImGui::SetTooltipWrapped(text);
	}

	void* Layout_ReadOpen(ImGuiContext*, ImGuiSettingsHandler*, const char* name)
	{
		return strcmp(name, "Layout") == 0 ? (void*)1 : nullptr;
	}

	void Layout_ReadLine(ImGuiContext*, ImGuiSettingsHandler*, void*, const char* line)
	{
		// Unknown keys are ignored, which covers the 8.9.2-dev layout's "Detailed=" and
		// "Performance=" (the stats used to be a section of this window).
		int value = 0;
		for (int i = 0; i < Section_Count; ++i)
		{
			char key[32];
			sprintf_s(key, "%s=%%d", kSectionIniNames[i]);
			if (sscanf_s(line, key, &value) == 1) { g_sectionOpen[i] = value != 0; return; }
		}
	}

	void Layout_WriteAll(ImGuiContext*, ImGuiSettingsHandler* handler, ImGuiTextBuffer* buf)
	{
		buf->appendf("[%s][Layout]\n", handler->TypeName);
		for (int i = 0; i < Section_Count; ++i)
			buf->appendf("%s=%d\n", kSectionIniNames[i], g_sectionOpen[i] ? 1 : 0);
		buf->append("\n");
	}

	// A collapsing header whose open state survives restarts.
	bool SectionHeader(Section section, const std::string& label)
	{
		ImGui::SetNextItemOpen(g_sectionOpen[section], ImGuiCond_Always);
		const bool open = ImGui::CollapsingHeader((label + "##online_section_" + kSectionIniNames[section]).c_str());
		if (open != g_sectionOpen[section])
		{
			g_sectionOpen[section] = open;
			ImGui::MarkIniSettingsDirty();
		}
		return open;
	}

}

void RoomWindow::RegisterLayoutSettings()
{
	// AddSettingsHandler asserts on a duplicate type, and init can run again after a device loss.
	if (ImGui::FindSettingsHandler("BBCFIMOnlineWindow"))
		return;

	ImGuiSettingsHandler handler;
	handler.TypeName = "BBCFIMOnlineWindow";
	handler.TypeHash = ImHashStr("BBCFIMOnlineWindow");
	handler.ReadOpenFn = Layout_ReadOpen;
	handler.ReadLineFn = Layout_ReadLine;
	handler.WriteAllFn = Layout_WriteAll;
	ImGui::AddSettingsHandler(&handler);
}

void RoomWindow::BeforeDraw()
{
	ImGui::SetNextWindowPos(ImVec2(200, 200), ImGuiCond_FirstUseEver);
	// Resizable, so its size is the user's and is saved with its position; it used to
	// auto-resize, which made it jump whenever a section opened or a number changed width.
	ImGui::SetNextWindowSize(ImVec2(520, 520), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSizeConstraints(ImVec2(320, 160), ImVec2(1600, 1400));
}

void RoomWindow::Draw()
{
	const bool roomFunctional = g_interfaces.pRoomManager && g_interfaces.pRoomManager->IsRoomFunctional();

	DrawToolbar();

	if (!roomFunctional)
	{
		m_windowTitle = m_origWindowTitle;
		ImGui::TextDisabled("%s", Messages.YOU_ARE_NOT_IN_A_ROOM_OR_ONLINE_MATCH());
	}
	else
	{
		std::string roomTypeName = g_interfaces.pRoomManager->GetRoomTypeName();
		SetWindowTitleRoomType(roomTypeName);

		if (SectionHeader(Section_Players, L("Players")))
			DrawPlayers();

		const bool matchContext = isOnCharacterSelectionScreen() || isOnVersusScreen() || isInMatch() ||
			isStageSelectorEnabledInCurrentState() || isGameModeSelectorEnabledInCurrentState();
		if (matchContext && SectionHeader(Section_Match, L("Match settings")))
			DrawMatchSettings();

		if (isInMatch() && SectionHeader(Section_Palettes, L("Palettes")))
		{
			ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 5.0f);
			WindowManager::GetInstance().GetWindowContainer()->
				GetWindow<PaletteEditorWindow>(WindowType_PaletteEditor)->ShowAllPaletteSelections("Room");
			ImGui::PopStyleVar();
		}
	}

	// Applies to your next online match, in a room or not, so it is not tied to being in one.
	if (SectionHeader(Section_InputDelay, L("Online input delay")))
		MainMenu::DrawOnlineInputDelayControl();

	// Same dropdown as F1 > Online; it says so itself when you are not in a room.
	if (SectionHeader(Section_Rematch, L("Rematch settings")))
	{
		if (ScrWindow* scr = WindowManager::GetInstance().GetWindowContainer()->GetWindow<ScrWindow>(WindowType_Scr))
			scr->DrawRoomSettingsBody();
	}

	if (SectionHeader(Section_DashMacro, L("Dash Button")))
		DrawDashMacro();
}

void RoomWindow::DrawToolbar()
{
	PerfStatsWindow* const stats = WindowManager::GetInstance().GetWindowContainer()->
		GetWindow<PerfStatsWindow>(WindowType_PerfStats);
	if (stats)
	{
		const bool open = stats->IsOpen();
		if (ImGui::Button(((open ? L("Close PC & connection stats") : L("Open PC & connection stats")) + "##online_stats").c_str()))
		{
			if (open)
				stats->Close();
			else
				stats->OpenFocused();
		}
		WrappedTip(L("A separate window with how fast each PC runs the game, the connection between the players, and who is causing any lag. Also Ctrl+F2.").c_str());
		ImGui::SameLine();
	}
	ImGui::TextDisabled("%s", MOD_VERSION);
}

void RoomWindow::SetWindowTitleRoomType(const std::string& roomTypeName)
{
	// The ### id keeps the window's saved position and size the same whatever room type the
	// visible title shows.
	m_windowTitle = FormatText(Messages.Online_room_window_title_format(), Messages.Online(), roomTypeName.c_str()) + "###Room";
}

void RoomWindow::ShowClickableSteamUser(const char* playerName, const CSteamID& steamId) const
{
	ImGui::TextUnformatted(playerName);
	WrappedTip(Messages.Click_to_open_Steam_profile());
	if (ImGui::IsItemClicked())
	{
		g_interfaces.pSteamFriendsWrapper->ActivateGameOverlayToUser("steamid", steamId);
	}
}

void RoomWindow::DrawPlayers()
{
	RoomManager* const room = g_interfaces.pRoomManager;
	const RoomMemberEntry* const self = room->GetThisPlayerRoomMemberEntry();
	RoomType roomType = RoomType_Lobby;
	const bool ffa = room->TryGetRoomType(&roomType) && roomType == RoomType_FFA;

	ImGui::TextDisabled("%s", FormatText(Messages.Online_type_s(), room->GetRoomTypeName().c_str()).c_str());

	const ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH;
	if (!ImGui::BeginTable("##online_players", 3, flags))
		return;
	ImGui::TableSetupColumn(L("Player").c_str(), ImGuiTableColumnFlags_WidthStretch);
	ImGui::TableSetupColumn(L("Role").c_str(), ImGuiTableColumnFlags_WidthFixed);
	ImGui::TableSetupColumn(L("Mod").c_str(), ImGuiTableColumnFlags_WidthFixed);
	ImGui::TableHeadersRow();

	for (uint16_t i = 0; i < MAX_PLAYERS_IN_ROOM; ++i)
	{
		const RoomMemberEntry* const entry = room->GetRoomMemberEntryByIndex(i);
		if (!entry)
			continue;

		const bool isSelf = self && entry->steamId == self->steamId;
		const CSteamID steamId(entry->steamId);
		const char* name = g_interfaces.pSteamFriendsWrapper ? g_interfaces.pSteamFriendsWrapper->GetFriendPersonaName(steamId) : "";

		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::PushID(i);
		ShowClickableSteamUser(name ? name : "?", steamId);
		ImGui::PopID();

		ImGui::TableSetColumnIndex(1);
		const bool sameMatch = self && self->matchId != 0 && entry->matchId == self->matchId;
		if (entry->matchId == 0)
			ImGui::TextDisabled("%s", L("In room").c_str());
		else if (!sameMatch)
			ImGui::TextDisabled("%s", L("Another match").c_str());
		else if (ffa)
			ImGui::TextUnformatted(L("Playing").c_str()); // FFA slots do not map to P1/P2 here
		else
		{
			const uint16_t index = entry->matchPlayerIndex;
			if (index == 0)
				ImGui::TextUnformatted(Messages.Player_1());
			else if (index == 1)
				ImGui::TextUnformatted(Messages.Player_2());
			else
				ImGui::TextUnformatted(Messages.Spectator());
		}

		ImGui::TableSetColumnIndex(2);
		IMPlayer imPlayer;
		if (isSelf)
			ImGui::TextColored(kGood, "%s", MOD_VERSION);
		else if (room->FindIMPlayer(entry->steamId, &imPlayer))
		{
			if (imPlayer.versionKnown)
				ImGui::TextColored(kGood, "%s", imPlayer.modVersion.c_str());
			else
			{
				ImGui::TextColored(kWarn, "%s", L("Older mod").c_str());
				WrappedTip(L("Runs a version of the mod older than 8.9.2, which does not say which version it is.").c_str());
			}
		}
		else
		{
			ImGui::TextDisabled("%s", L("No mod").c_str());
			WrappedTip(L("No reply to the mod's room handshake: this player runs the plain game. Someone who has only just joined can show this for a moment.").c_str());
		}
	}
	ImGui::EndTable();
}

void RoomWindow::DrawMatchSettings()
{
	ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 5.0f);
	if (isStageSelectorEnabledInCurrentState())
	{
		StageSelectWidget();
		ImGui::VerticalSpacing(6);
	}

	if (isOnCharacterSelectionScreen() || isOnVersusScreen() || isInMatch())
	{
		ActiveGameModeWidget();
		ImGui::VerticalSpacing(6);
	}

	if (isGameModeSelectorEnabledInCurrentState())
	{
		const bool isThisPlayerSpectator = g_interfaces.pRoomManager->IsRoomFunctional() &&
			g_interfaces.pRoomManager->GetThisPlayerRoomMemberEntry() &&
			g_interfaces.pRoomManager->IsThisPlayerSpectator();
		if (!isThisPlayerSpectator)
			GameModeSelectWidget();
	}
	ImGui::PopStyleVar();
}

namespace
{
	void DrawOpponentSetting(bool on)
	{
		const ImVec4 color = on ? ImVec4(0.30f, 0.90f, 0.30f, 1.0f) : ImVec4(0.95f, 0.30f, 0.30f, 1.0f);
		ImGui::PushStyleColor(ImGuiCol_Text, color);
		ImGui::TextWrapped("%s", on ? "OPPONENT HAS THIS ON" : "OPPONENT HAS THIS OFF");
		ImGui::PopStyleColor();
	}

	// 10 -> "1.0", 11 -> "1.1".
	std::string DashVersionText(int version)
	{
		return std::to_string(version / 10) + "." + std::to_string(version % 10);
	}

	// The two Dash Button versions, as a dropdown. Returns true when the pick changed, with the new
	// version (10 or 11) in `version`.
	bool DrawDashVersionCombo(const char* id, int& version)
	{
		static const char* const kItems[] = { "1.0", "1.1" };
		int index = version == DashMacroRules::kVersion10 ? 0 : 1;
		ImGui::SetNextItemWidth(ImGui::CalcTextSize("1.0").x + ImGui::GetFrameHeight()
			+ ImGui::GetStyle().FramePadding.x * 2.0f);
		if (!ImGui::Combo(id, &index, kItems, IM_ARRAYSIZE(kItems)))
			return false;
		version = index == 0 ? DashMacroRules::kVersion10 : DashMacroRules::kVersion11;
		return true;
	}

	// What each version does, shared by the tooltips of both dropdowns.
	const char* DashVersionDifferences()
	{
		return "1.0 - Original rules. On the ground, Dash + Down-Back never gives a backdash, but Dash + Down "
			"and Dash + Down-Forward still dash forward. In the air, the Dash Button works with any direction.\n\n"
			"1.1 - Pressing the Dash Button while holding any downward direction (Down-Back, Down or "
			"Down-Forward) does not dash, on the ground or in the air. Only the direction you hold on the "
			"frame you press the Dash Button counts. If you press Dash with a valid direction and press Down "
			"on a later frame (for example Dash, then 2B on the next frame), the dash still comes out, so "
			"dashing crouching normals still work.";
	}
}

// Replay Theater: one toggle for the whole match.
static void DrawReplayDashMacroSettings()
{
	bool on = DashMacroSync::GetReplayDash();
	ImGui::HorizontalSpacing();
	if (ImGui::CheckboxWrapped((L("Dash Button") + "##replay_dash").c_str(), &on))
		DashMacroSync::SetReplayDash(on);
	ImGui::ShowHelpMarkerSameLine(L("Replays only store the buttons that were pressed, so the game can't tell a Taunt or SP press from a Dash Button press. It turns on by itself for replays from the Dash Button database. Tick it for a replay that was played with the Dash Button (Taunt for Stylish, SP for Technical). Set it before the replay starts: changing it later only affects what happens from that point.").c_str());

	// Replays don't store the Dash Button version either, so it is picked here, never locked.
	int version = DashMacroSync::GetReplayVersion();
	ImGui::HorizontalSpacing();
	if (DrawDashVersionCombo("##replay_dash_version", version))
		DashMacroSync::SetReplayVersion(version);
	ImGui::SameLine();
	ImGui::TextUnformatted(L("Dash Button version").c_str());
	ImGui::ShowHelpMarkerSameLine((L("Dash Button version\nReplays don't store which version the Dash Button had, so pick the one the replay was played with (it starts as your own pick). It only changes how this replay plays, not your own setting. Set it before the replay starts.")
		+ "\n\n" + DashVersionDifferences()).c_str());
}

void RoomWindow::DrawDashMacro()
{
	if (DashMacroSync::IsReplayMode())
	{
		DrawReplayDashMacroSettings();
		return;
	}

	bool opponentDash = false;
	bool opponentAllow = false;
	const bool showOpponent = DashMacroSync::IsShowingOpponent();
	const bool hasOpponent = DashMacroSync::GetOpponent(opponentDash, opponentAllow);

	ImGui::HorizontalSpacing();
	ImGui::BeginDisabled(DashMacroSync::SettingsLocked());
	if (ImGui::CheckboxWrapped(L("Add Dash Button").c_str(), &Settings::settingsIni.dashMacroOnTaunt))
		Settings::changeSetting("DashMacroOnTaunt", Settings::settingsIni.dashMacroOnTaunt ? "1" : "0");
	ImGui::EndDisabled();
	ImGui::ShowHelpMarkerSameLine(L("If both players have this enabled:\n- Technical: SP = Dash Button\n- Stylish: Taunt = Dash Button\nOnline, the Dash Button only works when both players have it enabled.").c_str());
	if (hasOpponent)
		DrawOpponentSetting(opponentDash);

	// Which rules the Dash Button plays by. Locked at the same time as the checkbox.
	int version = DashMacroSync::GetMyVersion();
	ImGui::HorizontalSpacing();
	ImGui::BeginDisabled(DashMacroSync::SettingsLocked());
	if (DrawDashVersionCombo("##dash_version", version))
	{
		Settings::settingsIni.dashMacroVersion = version;
		Settings::changeSetting("DashMacroVersion", std::to_string(version));
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::TextUnformatted(L("Dash Button version").c_str());
	ImGui::ShowHelpMarkerSameLine((L("Dash Button version\nBoth players must pick the same version for the Dash Button to work online. It doesn't matter which version of the mod you have installed: a " MOD_BASE_VERSION "+1.1 player who picks 1.0 can play against a " MOD_BASE_VERSION "+1.0 player. This can't be changed once a match is being set up. Spectators watch with the version the players picked, and their own pick stays as it is.")
		+ "\n\n" + DashVersionDifferences()).c_str());

	// Which mod build this is, and which Dash Button rules are in play (online, the match's rules once it started).
	ImGui::HorizontalSpacing();
	ImGui::TextDisabled("Improvement Mod %s | playing Dash Button %s rules", MOD_VERSION,
		DashVersionText(DashMacroSync::GetActiveVersion()).c_str());

	if (!showOpponent)
		return;

	// Online: will the Dash Button be on when the match starts? Only if both players have it on.
	const bool enabled = hasOpponent && !DashMacroSync::FailedToConfirm()
		&& Settings::settingsIni.dashMacroOnTaunt && opponentDash;
	ImGui::HorizontalSpacing();
	ImGui::PushStyleColor(ImGuiCol_Text, enabled ? ImVec4(0.30f, 0.90f, 0.30f, 1.0f) : ImVec4(0.95f, 0.30f, 0.30f, 1.0f));
	ImGui::TextUnformatted(enabled ? "Dash Button enabled" : "Dash Button disabled");
	ImGui::PopStyleColor();

	// Why, when the cause is not just a missing tick box.
	std::string why;
	if (!hasOpponent)
	{
		const int theirVersion = DashMacroSync::OpponentVersion();
		if (DashMacroSync::OpponentHasDifferentVersion())
		{
			why = "Opponent uses Dash Button " + DashVersionText(theirVersion);
			if (DashMacroRules::IsKnownVersion(theirVersion))
				why += " (you: " + DashVersionText(version) + "). Pick the same version in the dropdown.";
			else
				why += ", which this mod doesn't have.";
		}
		else if (theirVersion != 0)
			why = "Waiting for the opponent's settings...";
		else
			why = "Opponent doesn't have this feature";
	}
	else if (DashMacroSync::FailedToConfirm())
		why = "Settings weren't confirmed in time, so the Dash Button is off for both players this match.";
	if (!why.empty())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.40f, 0.65f, 1.0f, 1.0f));
		ImGui::TextWrapped("%s", why.c_str());
		ImGui::PopStyleColor();
	}
}
