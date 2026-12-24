#include "Game/ReplayAi/ReplaySim.h"
#include "update_check.h"

#include "url_downloader.h"
#include "Network/DashMacroSync.h"

#include "Core/info.h"
#include "Core/logger.h"
#include "Core/utils.h"
#include "Core/interfaces.h"
#include "Overlay/Logger/ImGuiLogger.h"
#include "Overlay/WindowManager.h"
#include "Updater/GitHubReleaseClient.h"
#include "Updater/UpdateCoordinator.h"

#include <handleapi.h>
#include <processthreadsapi.h>

std::string newVersionNum = "";
std::wstring newVersionReleaseUrl = Updater::GetGitHubReleasesPageUrl();

std::string GetNewVersionNum()
{
	if (newVersionNum != "")
	{
		return newVersionNum;
	}

	return "";
}

const wchar_t* GetNewVersionReleaseUrl()
{
	Updater::UpdateUiSnapshot snapshot = Updater::UpdateCoordinator::GetInstance().GetSnapshot();
	static std::wstring releaseUrl;
	if (!snapshot.releaseUrl.empty())
	{
		releaseUrl.assign(snapshot.releaseUrl.begin(), snapshot.releaseUrl.end());
		return releaseUrl.c_str();
	}

	if (!newVersionReleaseUrl.empty())
		return newVersionReleaseUrl.c_str();

	return Updater::GetGitHubReleasesPageUrl();
}

void CheckUpdate()
{
	Updater::SemVersion currentVersion;
	if (!Updater::TryParseSemVersion(MOD_VERSION, currentVersion))
	{
		LOG(2, "Update check skipped. Current version is not semantic version text: %s\n", MOD_VERSION);
		return;
	}

	Updater::GitHubReleaseClient client;
	Updater::UpdateCheckResult result = client.CheckForUpdates(
		currentVersion,
		IsDebuggerPresent() || Settings::settingsIni.enableInDevelopmentFeatures);
	if (result.status == Updater::UpdateCheckStatus_UpdateAvailable)
	{
		newVersionNum = result.update.release.tagName;
		newVersionReleaseUrl.assign(
			result.update.release.htmlUrl.begin(),
			result.update.release.htmlUrl.end());
		if (newVersionReleaseUrl.empty())
			newVersionReleaseUrl = Updater::GetGitHubReleasesPageUrl();

		LOG(2, "New version found: %s\n", newVersionNum.c_str());
		g_imGuiLogger->Log("[system] Update available: BBCF Improvement Mod %s has been released!(current: %s)\n",
			newVersionNum.c_str(), MOD_VERSION_NUM);

		WindowManager::GetInstance().GetWindowContainer()->GetWindow(WindowType_UpdateNotifier)->Open();
		return;
	}

	if (result.status == Updater::UpdateCheckStatus_NoUpdate)
	{
		if (!result.update.release.tagName.empty())
			newVersionNum = result.update.release.tagName;

		g_imGuiLogger->Log("[system] BBCF Improvement Mod is up-to-date, current: %s, latest: %s\n",
		   MOD_VERSION_NUM, newVersionNum.c_str());
		return;
	}

	LOG(2, "Update check failed silently. Status: %d, message: %s\n", result.status, result.message.c_str());
}

void StartAsyncUpdateCheck()
{
	Updater::UpdateCoordinator::GetInstance().StartAsyncCheck();
}




	// Function to send a POST request with the provided bytes as the body






void StartAsyncReplayUpload() {
	// A replay does not record the game mode, so it would play back wrongly.
	if (g_interfaces.pGameModeManager && g_interfaces.pGameModeManager->LastMatchHadGameMode()) {
		LOG(2, "Replay upload skipped: the match used a game mode\n");
		return;
	}
	// Only on a yes (1): -1 is "not chosen yet", which must never upload (it passed the old !value check).
	if (Settings::settingsIni.uploadReplayData <= 0 || g_modVals.uploadReplayDataVeto) {
		return;
	}
	// A Ghost Bot match saved by RecordBotMatches is half a bot's inputs: kept locally (offline testing), never uploaded
	// (2026-12-13: the recording tests had sent such matches to the database as "Offline player" vs "Offline player").
	if (ReplaySim::RecordingBotMatch()) {
		LOG(1, "[Upload] skipped: a recorded Ghost Bot match is not uploaded\n");
		return;
	}

	// A match where both players had the Dash Button goes to the Dash Button replay database only.
	// Both players send their copy; the server keeps the first one. Every other match goes where it always went.
	// The usual upload rules above (own setting, other player's veto) apply to this database too.
	if (DashMacroSync::IsDashMatch())
	{
		// Say which Dash Button rules the match was played with: the upload thread starts a moment later,
		// when the match state may already be gone.
		SetDashUploadVersion(DashMacroSync::GetActiveVersion());
		// Remember it, so that an archived copy of this match gets the version in its name.
		DashMacroSync::MarkDashReplay(GetBbcfBaseAdress() + 0x11B0348, DashMacroSync::GetActiveVersion());
		CloseHandle(CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)UploadDashReplayBinary, nullptr, 0, nullptr));
		return;
	}

		CloseHandle(CreateThread(nullptr, 0, (LPTHREAD_START_ROUTINE)UploadReplayBinary, nullptr, 0, nullptr));
	
}
