#include "ComboCopy.h"

#include "Core/Automation.h"
#include "Core/interfaces.h"
#include "Core/logger.h"
#include "Core/utils.h"
#include "Game/ComboHunt.h"
#include "Game/GhidraDefs.h"
#include "Game/TasManager.h"
#include "Overlay/WindowContainer/WindowContainer.h"
#include "Overlay/WindowContainer/WindowType.h"
#include "Overlay/WindowManager.h"

#include <imgui.h>

#include <Windows.h>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

namespace
{
	// Above BotFarm::kMaxWorkers: the copy gets a worker's boot and its own log
	// (BBCF_IM\DEBUG_worker16.txt), and never joins a Ghost Bot build.
	const wchar_t* const kWorkerNumber = L"16";

	struct Job
	{
		int p1Char = -1, p2Char = -1, stage = -1, counterHit = 0, crouch = 0;
		int p1x = 0, p1y = 0, p2x = 0, p2y = 0;
		// 0 = the check route; 1 = the user's route with the settings below.
		int hunt = 0, maxGap = 40, stopAtFirst = 1, skipDuplicates = 1, turbo = 0, turboWatch = 1, reuse = 0, record = 0, vary = 0;
	};

	std::wstring File(const wchar_t* name)
	{
		CreateDirectoryW(GamePathW(L"BBCF_IM").c_str(), nullptr);
		CreateDirectoryW(GamePathW(L"BBCF_IM\\ComboHunt").c_str(), nullptr);
		return GamePathW(L"BBCF_IM\\ComboHunt\\") + name;
	}

	std::string ReadAll(const std::wstring& path)
	{
		std::ifstream in(path);
		return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}

	// ---- the training menu's counter hit setting -------------------------------------------
	int GetCounterHit()
	{
		typedef int(__stdcall* GetFn)(const char*);
		const uintptr_t base = reinterpret_cast<uintptr_t>(GetBbcfBaseAdress());
		return reinterpret_cast<GetFn>(base + ADDR_TrainingMenuItem_GetByName)("TRI_CounterHit");
	}

	void SetCounterHit(int value)
	{
		typedef void(__stdcall* SetFn)(const char*, int);
		const uintptr_t base = reinterpret_cast<uintptr_t>(GetBbcfBaseAdress());
		reinterpret_cast<SetFn>(base + ADDR_TrainingMenuItem_SetByName)("TRI_CounterHit", value);
	}

	// ---- this game (the one that starts the copy) ------------------------------------------
	HANDLE g_copy = nullptr;
	std::string g_message;

	bool CopyRunning()
	{
		return g_copy && WaitForSingleObject(g_copy, 0) == WAIT_TIMEOUT;
	}

	void CloseCopy()
	{
		if (!g_copy) return;
		if (CopyRunning()) TerminateProcess(g_copy, 0);
		CloseHandle(g_copy);
		g_copy = nullptr;
	}

	// `hunt` null: the check route.
	void StartCopy(bool crouching, const ComboHunt::HuntSettings* hunt)
	{
		CharData* p1 = g_interfaces.player1.GetData();
		CharData* p2 = g_interfaces.player2.GetData();
		if (!TasManager::Instance().IsInTrainingMatch() || !p1 || !p2)
		{
			g_message = "Start this from a training match.";
			return;
		}
		if (p1->facingLeft)
		{
			g_message = "Put P1 on the left, facing right.";
			return;
		}

		CloseCopy();
		DeleteFileW(File(L"copy_status.txt").c_str());
		DeleteFileW(File(L"copy\\check_chart.txt").c_str());
		{
			std::ofstream out(File(L"copy_job.txt"), std::ios::trunc);
			out << p1->charIndex << ' ' << p2->charIndex << ' ' << Automation::CurrentStage() << ' '
				<< GetCounterHit() << ' ' << (crouching ? 1 : 0) << ' '
				<< p1->position_x << ' ' << p1->position_y << ' ' << p2->position_x << ' ' << p2->position_y;
			if (hunt)
				out << " 1 " << hunt->maxGap << ' ' << hunt->stopAtFirst << ' ' << hunt->skipDuplicates << ' '
					<< hunt->turbo << ' ' << hunt->turboWatch << ' ' << hunt->reuse << ' ' << hunt->record << ' ' << hunt->vary;
			else
				out << " 0 40 1 1 0 1 0 0 0";
			out << '\n';
			if (!out)
			{
				g_message = "Could not write copy_job.txt.";
				return;
			}
		}

		if (hunt)
		{
			// The copy reads its route from its own folder. Without one here it writes the default.
			CreateDirectoryW(File(L"copy").c_str(), nullptr);
			if (!CopyFileW(File(L"combo.txt").c_str(), File(L"copy\\combo.txt").c_str(), FALSE))
				DeleteFileW(File(L"copy\\combo.txt").c_str());
		}

		// The copy inherits this environment (as BotFarm's workers do).
		wchar_t parent[32];
		swprintf_s(parent, L"%lu", GetCurrentProcessId());
		SetEnvironmentVariableW(L"BBCF_IM_WORKER", kWorkerNumber);
		SetEnvironmentVariableW(L"BBCF_IM_COMBO_COPY", L"1");
		SetEnvironmentVariableW(L"BBCF_IM_WORKER_PARENT", parent);
		if (GetEnvironmentVariableW(L"SteamAppId", nullptr, 0) == 0)
		{
			SetEnvironmentVariableW(L"SteamAppId", L"586140");
			SetEnvironmentVariableW(L"SteamGameId", L"586140");
		}
		const std::wstring exe = GamePathW(L"BBCF.exe");
		std::wstring commandLine = L"\"" + exe + L"\"";
		STARTUPINFOW si = { sizeof(si) };
		PROCESS_INFORMATION pi = {};
		const BOOL ok = CreateProcessW(exe.c_str(), &commandLine[0], nullptr, nullptr, FALSE, 0, nullptr,
			GetGameDirectoryW().c_str(), &si, &pi);
		const DWORD error = GetLastError();
		SetEnvironmentVariableW(L"BBCF_IM_WORKER", nullptr);
		SetEnvironmentVariableW(L"BBCF_IM_COMBO_COPY", nullptr);
		SetEnvironmentVariableW(L"BBCF_IM_WORKER_PARENT", nullptr);
		if (!ok)
		{
			g_message = "The copy could not be started (error " + std::to_string(error) + ").";
			return;
		}
		CloseHandle(pi.hThread);
		g_copy = pi.hProcess;
		g_message = "Copy started.";
	}

	// ---- the copy --------------------------------------------------------------------------
	enum class Stage { Menu, Teleport, Loading, Placing, OpenTas, Start, Hunting, Done };
	Stage g_stage = Stage::Menu;
	int g_frames = 0;      // frames in the current stage
	Job g_job;
	std::string g_placed;  // how the placement went

	void Status(const std::string& text)
	{
		std::ofstream out(File(L"copy_status.txt"), std::ios::trunc);
		out << text;
		LOG(1, "[ComboCopy] %s\n", text.c_str());
	}

	void Next(Stage stage, const std::string& status)
	{
		g_stage = stage;
		g_frames = 0;
		Status(status);
	}

	void Place(CharData* c, int x, int y)
	{
		c->position_x = x;
		c->position_y = y;
		c->position_x_dupe = x;
		c->position_y_dupe = y;
	}
}

void ComboCopy::StartHunt(const ComboHunt::HuntSettings& settings)
{
	StartCopy(settings.crouching, &settings);
}

bool ComboCopy::IsCopy()
{
	static const bool copy = GetEnvironmentVariableW(L"BBCF_IM_COMBO_COPY", nullptr, 0) > 0;
	return copy;
}

void ComboCopy::OnFrame()
{
	// The copy ends with the game that started it.
	static HANDLE parent = nullptr;
	static bool looked = false;
	if (!looked)
	{
		looked = true;
		wchar_t value[16] = {};
		const DWORD len = GetEnvironmentVariableW(L"BBCF_IM_WORKER_PARENT", value, 16);
		if (len > 0 && len < 16) parent = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(_wtoi(value)));
	}
	if (parent && WaitForSingleObject(parent, 0) == WAIT_OBJECT_0) TerminateProcess(GetCurrentProcess(), 0);

	if (g_stage == Stage::Done) return;
	++g_frames;
	TasManager& tas = TasManager::Instance();

	switch (g_stage)
	{
	case Stage::Menu:
	{
		// 0x1B: main menu (the worker boot goes straight there).
		if (!g_gameVals.pGameState || *g_gameVals.pGameState != 0x1B) { g_frames = 0; return; }
		if (g_frames < 90) return;
		std::istringstream in(ReadAll(File(L"copy_job.txt")));
		if (!(in >> g_job.p1Char >> g_job.p2Char >> g_job.stage >> g_job.counterHit >> g_job.crouch
			>> g_job.p1x >> g_job.p1y >> g_job.p2x >> g_job.p2y
			>> g_job.hunt >> g_job.maxGap >> g_job.stopAtFirst >> g_job.skipDuplicates >> g_job.turbo >> g_job.turboWatch >> g_job.reuse >> g_job.record >> g_job.vary))
		{
			Next(Stage::Done, "Failed: could not read copy_job.txt.");
			return;
		}
		Next(Stage::Teleport, "Main menu reached. Going to training...");
		return;
	}
	case Stage::Teleport:
	{
		const int result = Automation::StartTrainingMatch(g_job.p1Char, g_job.p2Char, g_job.stage);
		if (result > 0) Next(Stage::Loading, "Loading the training match...");
		else if (result < 0) Next(Stage::Done, "Failed: could not enter training (code " + std::to_string(result) + ").");
		else if (g_frames > 1800) Next(Stage::Done, "Failed: timed out entering training.");
		return;
	}
	case Stage::Loading:
	{
		if (!tas.IsInTrainingMatch() || !g_interfaces.player1.GetData() || !g_interfaces.player2.GetData())
		{
			// g_frames counts from the last frame outside the match.
			static int waited = 0;
			if (++waited > 3600) Next(Stage::Done, "Failed: the training match did not load.");
			g_frames = 0;
			return;
		}
		if (g_frames < 240) return;   // let the round start
		SetCounterHit(g_job.counterHit);
		Place(g_interfaces.player1.GetData(), g_job.p1x, g_job.p1y);
		Place(g_interfaces.player2.GetData(), g_job.p2x, g_job.p2y);
		Next(Stage::Placing, "Placing the characters...");
		return;
	}
	case Stage::Placing:
	{
		if (g_frames < 120) return;
		CharData* p1 = g_interfaces.player1.GetData();
		CharData* p2 = g_interfaces.player2.GetData();
		if (!p1 || !p2) { Next(Stage::Done, "Failed: the match ended."); return; }
		const bool same = p1->position_x == g_job.p1x && p1->position_y == g_job.p1y &&
			p2->position_x == g_job.p2x && p2->position_y == g_job.p2y;
		std::ostringstream placed;
		placed << (same ? "Positions match exactly." : "POSITIONS DIFFER.")
			<< " P1 " << p1->position_x << "," << p1->position_y << " (wanted " << g_job.p1x << "," << g_job.p1y << ")"
			<< " P2 " << p2->position_x << "," << p2->position_y << " (wanted " << g_job.p2x << "," << g_job.p2y << ")";
		g_placed = placed.str();
		Next(Stage::OpenTas, g_placed);
		return;
	}
	case Stage::OpenTas:
	{
		WindowContainer* container = WindowManager::GetInstance().GetWindowContainer();
		IWindow* window = container ? container->GetWindow(WindowType_Tas) : nullptr;
		if (!window)
		{
			if (g_frames > 600) Next(Stage::Done, "Failed: the overlay is not up in the copy. " + g_placed);
			return;
		}
		window->Open();
		tas.Enter();
		if (!tas.IsActive()) { Next(Stage::Done, "Failed: TAS mode: " + tas.GetError()); return; }
		Next(Stage::Start, g_placed);
		return;
	}
	case Stage::Start:
		if (g_frames < 30) return;
		if (g_job.hunt)
			ComboHunt::StartWith({ g_job.maxGap, g_job.crouch != 0, g_job.stopAtFirst != 0,
				g_job.skipDuplicates != 0, g_job.turbo != 0, g_job.turboWatch != 0,
				g_job.reuse != 0, g_job.record != 0, g_job.vary != 0 });
		else
			ComboHunt::StartCheck(g_job.crouch != 0);
		if (!ComboHunt::IsRunning()) { Next(Stage::Done, "Failed: " + ComboHunt::GetStatus() + " " + g_placed); return; }
		Next(Stage::Hunting, (g_job.hunt ? "Hunting your route... " : "Running the check route... ") + g_placed);
		return;
	case Stage::Hunting:
		if (ComboHunt::IsRunning()) return;
		Next(Stage::Done, "Finished: " + ComboHunt::GetStatus() + "\n" + g_placed);
		return;
	default:
		return;
	}
}

void ComboCopy::Draw(bool crouching)
{
	ImGui::Separator();
	ImGui::TextWrapped("Second copy (check route: 5B > 5C > 3C)");
	if (IsCopy())
	{
		ImGui::TextWrapped("This is the second copy.");
		return;
	}
	if (ImGui::Button("Run check in a second copy")) StartCopy(crouching, nullptr);
	if (ImGui::Button("Run check in this game")) ComboHunt::StartCheck(crouching);
	if (CopyRunning() && ImGui::Button("Close second copy")) CloseCopy();

	// Files are re-read twice a second, not every frame.
	static ULONGLONG read = 0;
	static std::string status, here, there;
	const ULONGLONG now = GetTickCount64();
	if (now - read > 500)
	{
		read = now;
		status = ReadAll(File(L"copy_status.txt"));
		here = ReadAll(File(L"check_chart.txt"));
		there = ReadAll(File(L"copy\\check_chart.txt"));
	}
	if (!g_message.empty()) ImGui::TextWrapped("%s", g_message.c_str());
	if (!status.empty()) ImGui::TextWrapped("Copy: %s", status.c_str());
	if (g_copy && !CopyRunning()) ImGui::TextWrapped("The copy is closed.");
	if (!here.empty() && !there.empty())
		ImGui::TextWrapped(here == there ? "RESULT: both games found identical timings."
			: "RESULT: the timings differ. Compare the two check_chart.txt files.");
}
