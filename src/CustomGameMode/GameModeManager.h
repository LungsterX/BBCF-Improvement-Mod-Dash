#pragma once
#include "customGameMode.h"

class GameModeManager
{
public:
	GameModeManager();

	void InitGameMode();
	void EndGameMode();
	void SetActiveGameMode(CustomGameMode gameMode);

	CustomGameMode& GetActiveGameModeRef();
	const CustomGameMode GameModeManager::GetActiveGameMode() const;
	// Whether the latest match started with a game mode. Stays set after the match ends.
	bool LastMatchHadGameMode() const { return m_lastMatchHadGameMode; }
	const std::string& GetCurrentGameModeName() const;
	const std::string& GetGameModeName(CustomGameMode gameMode) const;
	const std::string& GetGameModeDesc(CustomGameMode gameMode) const;
	int GetGameModesCount() const;

private:
	bool m_lastMatchHadGameMode = false;
	void ActivateGameModeHooks();
	void ResetAllHooks();

	std::vector<GameMode_t> m_gameModes;
	CustomGameMode m_activeGameMode;
};