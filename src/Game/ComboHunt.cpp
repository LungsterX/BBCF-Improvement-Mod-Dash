#include "ComboHunt.h"

#include "Core/interfaces.h"
#include "Core/utils.h"
#include "Game/TasManager.h"

#include <imgui.h>

#include <Windows.h>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace
{
	// Frames watched after a step's press for its move to start and hit.
	constexpr int kTailFrames = 90;

	struct Step
	{
		std::string input;    // numpad notation, e.g. 6B, 214C, 656
		std::string filler;   // direction held while waiting before this step
		bool mustHit = true;  // false: a movement step such as a dash
		std::string expect;   // optional: part of the move's internal name
	};

	struct Sample
	{
		bool valid = false;
		std::string action;
		int hitstun = 0;
		int hits = 0;
	};

	// The search state of one step: every gap is tried, then the working ones are followed.
	struct Level
	{
		int gap = 0;
		std::vector<int> working;
		size_t follow = 0;
	};

	enum class Phase { Idle, WaitingForBase, Running };

	Phase g_phase = Phase::Idle;
	std::vector<Step> g_route;
	std::vector<Level> g_levels;
	std::vector<int> g_chosen;      // gap taken for each earlier step
	std::vector<Sample> g_samples;  // by movie frame
	std::ofstream g_csv;
	std::string g_status = "Idle.";
	int g_maxGap = 40;
	bool g_crouching = false;
	int g_trials = 0;
	int g_pressFrame = 0;

	std::wstring Folder()
	{
		CreateDirectoryW(GamePathW(L"BBCF_IM").c_str(), nullptr);
		const std::wstring folder = GamePathW(L"BBCF_IM\\ComboHunt");
		CreateDirectoryW(folder.c_str(), nullptr);
		return folder + L"\\";
	}

	std::string ActionName(const char (&raw)[32])
	{
		return std::string(raw, strnlen(raw, sizeof(raw)));
	}

	// route.txt: one step per line, input|filler|hit or move|expected name (optional)
	bool LoadRoute()
	{
		const std::wstring path = Folder() + L"route.txt";
		if (!std::ifstream(path).good())
		{
			std::ofstream out(path);
			out << "# input|held while waiting|hit or move|part of the move name (optional)\n"
				<< "6B|5|hit|\n"
				<< "214C|5|hit|\n"
				<< "656|5|move|Dash\n"
				<< "3C|6|hit|\n";
		}

		g_route.clear();
		std::ifstream in(path);
		std::string line;
		while (std::getline(in, line))
		{
			if (!line.empty() && line.back() == '\r') line.pop_back();
			if (line.empty() || line[0] == '#') continue;

			std::istringstream fields(line);
			Step step;
			std::string type;
			std::getline(fields, step.input, '|');
			std::getline(fields, step.filler, '|');
			std::getline(fields, type, '|');
			std::getline(fields, step.expect, '|');

			std::vector<uint16_t> parsed;
			if (step.filler.size() != 1 || step.filler[0] < '1' || step.filler[0] > '9' ||
				(type != "hit" && type != "move") || !TasManager::TryParseCommand(step.input, &parsed))
			{
				g_status = "Bad line in route.txt: " + line;
				return false;
			}
			step.mustHit = type == "hit";
			g_route.push_back(step);
		}
		if (g_route.empty())
		{
			g_status = "route.txt has no steps.";
			return false;
		}
		return true;
	}

	void Finish(const std::string& status)
	{
		g_status = status;
		g_phase = Phase::Idle;
		if (g_csv.is_open()) g_csv.close();
	}

	void Record(size_t frame)
	{
		CharData* p1 = g_interfaces.player1.GetData();
		CharData* p2 = g_interfaces.player2.GetData();
		if (frame >= g_samples.size() || !p1 || !p2) return;

		Sample& s = g_samples[frame];
		s.valid = true;
		s.action = ActionName(p1->currentAction);
		s.hitstun = p2->hitstun;
		s.hits = p2->hitCount;
	}

	// Base state -> the chosen prefix -> `gap` waiting frames -> the step -> the tail.
	void StartTrial()
	{
		TasManager& tas = TasManager::Instance();
		const size_t current = g_levels.size() - 1;
		std::string p1;
		int frames = 0;

		for (size_t i = 0; i <= current; ++i)
		{
			const int gap = i < current ? g_chosen[i] : g_levels[i].gap;
			for (int f = 0; f < gap; ++f) p1 += g_route[i].filler + " ";
			std::vector<uint16_t> parsed;
			TasManager::TryParseCommand(g_route[i].input, &parsed);
			p1 += g_route[i].input + " ";
			frames += gap + static_cast<int>(parsed.size());
		}
		g_pressFrame = frames - 1;
		for (int f = 0; f < kTailFrames; ++f) p1 += "5 ";
		frames += kTailFrames;

		std::string p2;
		for (int f = 0; f < frames; ++f) p2 += g_crouching ? "2 " : "5 ";

		g_samples.assign(frames + 1, Sample());
		if (!tas.LoadBaseSnapshot())
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		// Playback only reports frames from 1 on: take the start position here.
		Record(0);
		if (!tas.SetInputText(p1, p2) || !tas.AdvanceFrames(frames))
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		g_phase = Phase::Running;
	}

	// Did the step's move come out, and (for attacks) hit while the combo was still going?
	bool Judge(const Step& step, bool firstStep, std::string* reason, std::string* action, int* hitFrame)
	{
		*hitFrame = -1;
		action->clear();
		const Sample& before = g_samples[g_pressFrame];
		if (!before.valid)
		{
			*reason = "no data";
			return false;
		}

		int started = -1;
		for (int f = g_pressFrame + 1; f < static_cast<int>(g_samples.size()); ++f)
		{
			const Sample& s = g_samples[f];
			if (!s.valid || s.action == before.action) continue;
			if (!step.expect.empty() && s.action.find(step.expect) == std::string::npos) continue;
			started = f;
			*action = s.action;
			break;
		}
		if (started < 0)
		{
			*reason = "move did not come out";
			return false;
		}
		if (!step.mustHit)
		{
			*reason = "ok";
			return true;
		}

		for (int f = started; f < static_cast<int>(g_samples.size()); ++f)
		{
			const Sample& s = g_samples[f];
			const Sample& previous = g_samples[f - 1];
			if (!s.valid || !previous.valid) continue;
			const bool newHit = s.hits > previous.hits || (previous.hitstun <= 0 && s.hitstun > 0);
			if (!newHit) continue;
			*hitFrame = f;
			if (!firstStep && previous.hitstun <= 0)
			{
				*reason = "combo dropped";
				return false;
			}
			*reason = "ok";
			return true;
		}
		*reason = "did not hit";
		return false;
	}

	void Advance()
	{
		const size_t current = g_levels.size() - 1;
		Level& level = g_levels[current];
		std::string reason, action;
		int hitFrame = -1;
		const bool works = Judge(g_route[current], current == 0, &reason, &action, &hitFrame);
		++g_trials;

		for (int gap : g_chosen) g_csv << gap << ' ';
		g_csv << ',' << current + 1 << ',' << g_route[current].input << ',' << level.gap << ','
			<< g_pressFrame << ',' << (works ? "works" : "fails") << ',' << reason << ','
			<< action << ',' << hitFrame << '\n';
		g_csv.flush();
		if (works) level.working.push_back(level.gap);

		// The first step has nothing before it, so waiting changes nothing.
		const int lastGap = current == 0 ? 0 : g_maxGap;
		if (level.gap < lastGap)
		{
			++level.gap;
			StartTrial();
			return;
		}

		// This step is mapped. Follow a working gap, going back where there is none left.
		while (!g_levels.empty())
		{
			Level& top = g_levels.back();
			if (top.follow < top.working.size())
			{
				if (g_levels.size() == g_route.size())
				{
					std::string found = "Route found, gaps:";
					for (int gap : g_chosen) found += " " + std::to_string(gap);
					found += " " + std::to_string(top.working.front()) + ". See the CSV for every timing.";
					Finish(found);
					return;
				}
				g_chosen.push_back(top.working[top.follow++]);
				g_levels.push_back(Level());
				StartTrial();
				return;
			}
			g_levels.pop_back();
			if (!g_chosen.empty()) g_chosen.pop_back();
		}
		Finish("No working route found. Try a larger max wait or check the CSV.");
	}

	void Start()
	{
		TasManager& tas = TasManager::Instance();
		CharData* p1 = g_interfaces.player1.GetData();
		if (!tas.IsActive() || !p1 || !g_interfaces.player2.GetData())
		{
			g_status = "Open TAS mode in a training match first.";
			return;
		}
		if (p1->facingLeft)
		{
			g_status = "Put P1 on the left, facing right.";
			return;
		}
		if (!LoadRoute()) return;

		const std::wstring path = Folder() + L"results_" + std::to_wstring(std::time(nullptr)) + L".csv";
		g_csv.open(path);
		if (!g_csv)
		{
			g_status = "Could not write the results file.";
			return;
		}
		g_csv << "earlier_gaps,step,input,gap,press_frame,result,reason,action,hit_frame\n";

		if (!tas.SaveBaseSnapshot())
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		g_levels.assign(1, Level());
		g_chosen.clear();
		g_trials = 0;
		g_phase = Phase::WaitingForBase;
		g_status = "Saving the start position...";
	}
}

void ComboHunt::OnGameFrame()
{
	if (g_phase != Phase::Running) return;
	Record(TasManager::Instance().GetCursor());
}

void ComboHunt::Update()
{
	if (g_phase == Phase::Idle) return;
	TasManager& tas = TasManager::Instance();
	if (tas.IsPlaybackRunning()) return;

	if (g_phase == Phase::WaitingForBase)
	{
		if (tas.HasBaseSnapshot()) StartTrial();
		else Finish("The start position could not be saved.");
		return;
	}
	Advance();
}

void ComboHunt::Cancel()
{
	if (g_phase != Phase::Idle) Finish("Stopped.");
}

void ComboHunt::DrawSection()
{
	if (!ImGui::CollapsingHeader("Combo hunt (experimental)")) return;

	ImGui::TextWrapped("Route: BBCF_IM\\ComboHunt\\route.txt. Stand at the start position with P1 facing right.");
	if (g_phase == Phase::Idle)
	{
		ImGui::SliderInt("Max wait (frames)", &g_maxGap, 5, 120);
		ImGui::Checkbox("P2 holds crouch", &g_crouching);
		if (ImGui::Button("Start hunt")) Start();
	}
	else
	{
		if (ImGui::Button("Stop hunt"))
		{
			TasManager::Instance().StopPlayback();
			Cancel();
		}
		ImGui::Text("Step %d of %d, wait %d, %d tries so far",
			static_cast<int>(g_levels.size()), static_cast<int>(g_route.size()),
			g_levels.empty() ? 0 : g_levels.back().gap, g_trials);
	}
	ImGui::TextWrapped("%s", g_status.c_str());
}
