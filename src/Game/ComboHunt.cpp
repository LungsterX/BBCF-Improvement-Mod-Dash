#include "ComboHunt.h"

#include "Core/interfaces.h"
#include "Core/utils.h"
#include "Game/ComboCopy.h"
#include "Game/ComboRhythm.h"
#include "Game/TasManager.h"
#include "Hooks/hooks_bbcf.h"

#include <imgui.h>

#include <Windows.h>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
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
		bool dashAttack = false;   // the dash flag is forced on this attack's own frame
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
		bool probed = false;        // movement step: the earliest moment has been looked for
		int lastHit = -1;           // frame the latest earlier step hit on
		std::map<int, int> hits;    // hit frame -> first wait that gave it
	};

	enum class Phase { Idle, WaitingForBase, Positioning, Probing, Running, Saved };

	// What one try showed, as kept for "Reuse saved results".
	struct Verdict
	{
		bool works = false;
		std::string reason;
		std::string action;
		int hit = -1;   // hit frame; for a probe, the first frame of the movement
	};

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
	int g_checkpoint = 0;           // movie frame of the savestate tries start from
	bool g_stopAtFirst = true;
	int g_routes = 0;
	std::ofstream g_routesCsv;
	bool g_turbo = false;
	bool g_turboFailed = false;
	bool g_inCopy = false;          // "Start hunt" runs the route in a second copy of the game
	bool g_skipDuplicates = true;
	std::vector<std::string> g_names;   // the move each step produced the last time it worked

	bool g_reuse = false;
	std::map<std::string, Verdict> g_saved;
	std::ofstream g_savedFile;
	std::string g_key;                  // identifies the try that is up

	// The rhythm chart: after a route is found, every wait of each of its steps is tried.
	std::vector<int> g_firstRoute;
	bool g_mapping = false;
	size_t g_mapStep = 0;
	std::vector<std::vector<std::pair<int, int>>> g_windows;   // per step: press frame, hit frame
	std::string g_summary;

	// The check run uses its own settings and chart; the user's settings come back after it.
	bool g_check = false;
	int g_keptMaxGap = 40;
	bool g_keptCrouching = false, g_keptStopAtFirst = true, g_keptSkip = true, g_keptTurbo = false, g_keptReuse = false;

	void EndCheck()
	{
		if (!g_check) return;
		g_check = false;
		g_maxGap = g_keptMaxGap;
		g_crouching = g_keptCrouching;
		g_stopAtFirst = g_keptStopAtFirst;
		g_skipDuplicates = g_keptSkip;
		g_turbo = g_keptTurbo;
		g_reuse = g_keptReuse;
	}

	std::wstring Folder()
	{
		CreateDirectoryW(GamePathW(L"BBCF_IM").c_str(), nullptr);
		const std::wstring folder = GamePathW(L"BBCF_IM\\ComboHunt");
		CreateDirectoryW(folder.c_str(), nullptr);
		if (!ComboCopy::IsCopy()) return folder + L"\\";
		CreateDirectoryW((folder + L"\\copy").c_str(), nullptr);
		return folder + L"\\copy\\";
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
				<< "Dash|5|move|Dash\n"
				<< "3C|6|hit|\n";
		}

		g_route.clear();
		if (g_check)
		{
			for (const char* input : { "5B", "5C", "3C" })
			{
				Step step;
				step.input = input;
				step.filler = "5";
				g_route.push_back(step);
			}
			return true;
		}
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

			// Dashes are forced through the Dash Button bit (see DashMacroApply), not pressed as
			// motions: the bit alone is a forward dash, "spap" a backdash.
			std::string dash;
			if (type == "move")
			{
				if (step.input == "Dash" || step.input == "656" || step.input == "66")
					dash = DashButtonOnSpecial(0) ? "sp" : "ap";
				else if (step.input == "BackDash" || step.input == "454" || step.input == "44")
					dash = "spap";
				if (!dash.empty()) step.input = "5" + dash;
			}

			std::vector<uint16_t> parsed;
			if (step.filler.size() != 1 || step.filler[0] < '1' || step.filler[0] > '9' ||
				(type != "hit" && type != "move") || !TasManager::TryParseCommand(step.input, &parsed))
			{
				g_status = "Bad line in route.txt: " + line;
				return false;
			}
			step.mustHit = type == "hit";
			// An attack after a dash takes the dash with it, on its own frame.
			if (step.mustHit && !g_route.empty() && !g_route.back().mustHit)
			{
				const std::string& previous = g_route.back().input;
				const size_t button = previous.find_first_of("as");
				if (button != std::string::npos)
				{
					step.input += previous.substr(button);
					step.filler = g_route.back().filler;
					step.dashAttack = true;
					g_route.pop_back();
				}
			}
			g_route.push_back(step);
		}
		if (g_route.empty())
		{
			g_status = "route.txt has no steps.";
			return false;
		}
		return true;
	}

	std::string SavedFileName()
	{
		// Anything outside the route that changes what a try shows. Counter hit is not readable.
		const CharData* p1 = g_interfaces.player1.GetData();
		const CharData* p2 = g_interfaces.player2.GetData();
		std::ostringstream setup;
		setup << p1->charIndex << ' ' << p2->charIndex << ' ' << p1->position_x << ' ' << p1->position_y << ' '
			<< p2->position_x << ' ' << p2->position_y << ' ' << g_crouching << ' ' << g_turbo << ' ' << __DATE__ << __TIME__;
		return "saved_" + std::to_string(std::hash<std::string>()(setup.str())) + ".tsv";
	}

	void OpenSaved()
	{
		g_saved.clear();
		const std::string name = SavedFileName();
		const std::wstring path = Folder() + std::wstring(name.begin(), name.end());
		std::ifstream in(path);
		std::string line;
		while (std::getline(in, line))
		{
			std::istringstream fields(line);
			std::string key, works, hit;
			Verdict v;
			std::getline(fields, key, '\t');
			std::getline(fields, works, '\t');
			std::getline(fields, v.reason, '\t');
			std::getline(fields, v.action, '\t');
			std::getline(fields, hit, '\t');
			if (hit.empty()) continue;
			v.works = works == "1";
			v.hit = std::atoi(hit.c_str());
			g_saved[key] = v;
		}
		in.close();
		if (g_savedFile.is_open()) g_savedFile.close();
		g_savedFile.open(path, std::ios::app);
	}

	void Save(const Verdict& v)
	{
		if (v.reason == "no data") return;
		g_saved[g_key] = v;
		g_savedFile << g_key << '\t' << (v.works ? 1 : 0) << '\t' << v.reason << '\t' << v.action << '\t' << v.hit << '\n';
		g_savedFile.flush();
	}

	void ClearSaved()
	{
		const std::wstring folder = Folder();
		WIN32_FIND_DATAW found;
		const HANDLE search = FindFirstFileW((folder + L"saved_*.tsv").c_str(), &found);
		if (search != INVALID_HANDLE_VALUE)
		{
			do DeleteFileW((folder + found.cFileName).c_str());
			while (FindNextFileW(search, &found));
			FindClose(search);
		}
		g_status = "Saved results cleared.";
	}

	int InputFrames(size_t step)
	{
		std::vector<uint16_t> parsed;
		TasManager::TryParseCommand(g_route[step].input, &parsed);
		return static_cast<int>(parsed.size());
	}

	// Frames taken by the chosen steps.
	int ChosenFrames()
	{
		int frames = 0;
		for (size_t i = 0; i < g_chosen.size(); ++i) frames += g_chosen[i] + InputFrames(i);
		return frames;
	}

	// The try's identity: the steps and waits up to and including this one.
	std::string Key(size_t current, const std::string& wait)
	{
		std::string key;
		for (size_t i = 0; i <= current; ++i)
		{
			const Step& step = g_route[i];
			key += step.input + "|" + step.filler + "|" + (step.mustHit ? "hit|" : "move|") + step.expect + "|"
				+ (i < current ? std::to_string(g_chosen[i]) : wait) + ";";
		}
		return key;
	}

	void Finish(const std::string& status)
	{
		g_status = status;
		g_phase = Phase::Idle;
		if (g_csv.is_open()) g_csv.close();
		if (g_routesCsv.is_open()) g_routesCsv.close();
		if (g_savedFile.is_open()) g_savedFile.close();
		g_mapping = false;
		EndCheck();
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

	// Numpad text for `waits` frames of the step's filler and then its input.
	std::string StepText(const Step& step, int wait, int* frames)
	{
		std::string text;
		for (int f = 0; f < wait; ++f) text += step.filler + " ";
		std::vector<uint16_t> parsed;
		TasManager::TryParseCommand(step.input, &parsed);
		text += step.input + " ";
		*frames += wait + static_cast<int>(parsed.size());
		return text;
	}

	// Plays `p1` from the current position, with the dummy holding its direction.
	bool Play(const std::string& p1, int frames)
	{
		TasManager& tas = TasManager::Instance();
		std::string p2;
		for (int f = 0; f < frames; ++f) p2 += g_crouching ? "2 " : "5 ";
		return tas.SetInputText(p1, p2) && tas.AdvanceFrames(frames);
	}

	// Plays the chosen steps once; the savestate is made when they are through.
	void Position()
	{
		TasManager& tas = TasManager::Instance();
		std::string p1;
		int frames = 0;
		for (size_t i = 0; i < g_chosen.size(); ++i) p1 += StepText(g_route[i], g_chosen[i], &frames);

		g_samples.assign(frames + 1, Sample());
		if (!tas.LoadBaseSnapshot())
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		Record(0);
		g_checkpoint = frames;
		if (!Play(p1, frames))
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		g_phase = Phase::Positioning;
	}

	// One try: savestate after the chosen steps -> wait -> the step -> the tail.
	void StartTrial()
	{
		TasManager& tas = TasManager::Instance();
		const size_t current = g_levels.size() - 1;
		// Movement step, one-route mode: first repeat its input to see when it can happen at all.
		const bool probe = g_stopAtFirst && !g_route[current].mustHit && !g_levels[current].probed;
		const int prefix = ChosenFrames();

		int frames = 0;
		std::string p1;
		if (probe)
		{
			while (frames <= g_maxGap)
			{
				p1 += StepText(g_route[current], 0, &frames) + "5 ";
				++frames;
			}
		}
		else
		{
			p1 = StepText(g_route[current], g_levels[current].gap, &frames);
		}
		g_pressFrame = prefix + frames - 1;
		g_key = Key(current, probe ? "probe" + std::to_string(g_maxGap) : std::to_string(g_levels[current].gap));

		if (g_reuse && g_saved.count(g_key))
		{
			g_phase = Phase::Saved;
			return;
		}
		if (prefix > 0 && g_checkpoint != prefix)
		{
			Position();
			return;
		}

		const bool loaded = g_checkpoint == 0 ? tas.LoadBaseSnapshot()
			: tas.SeekToFrame(g_checkpoint) && !tas.IsPlaybackRunning();
		if (!loaded)
		{
			Finish("Stopped: could not load the savestate. " + tas.GetError());
			return;
		}
		for (int f = 0; f < kTailFrames; ++f) p1 += "5 ";
		frames += kTailFrames;

		// Keep what was seen up to the savestate, forget the previous try after it.
		g_samples.resize(g_checkpoint + 1);
		g_samples.resize(g_checkpoint + frames + 1);
		// Playback only reports frames after the start: take the start position here.
		Record(g_checkpoint);
		if (!Play(p1, frames))
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		g_phase = probe ? Phase::Probing : Phase::Running;
	}

	// Called when the search moves to another step.
	void EnterLevel()
	{
		g_checkpoint = 0;
		g_samples.clear();
		StartTrial();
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
		// The opponent left hitstun before this press: no press this late can continue the combo.
		for (int f = g_checkpoint + 1; !firstStep && f <= g_pressFrame; ++f)
		{
			if (g_samples[f - 1].valid && g_samples[f].valid && g_samples[f - 1].hitstun > 0 && g_samples[f].hitstun <= 0)
			{
				*reason = "combo dropped";
				return false;
			}
		}

		int started = -1;
		for (int f = g_pressFrame + 1; f < static_cast<int>(g_samples.size()); ++f)
		{
			const Sample& s = g_samples[f];
			// Falling back to neutral is the previous move ending, not this one coming out.
			if (!s.valid || s.action == before.action || s.action.find("_NEUTRAL") != std::string::npos) continue;
			// An earlier step's move coming out late is not this step's move.
			bool earlier = false;
			const size_t index = static_cast<size_t>(&step - g_route.data());
			for (size_t i = 0; i < index && i < g_names.size(); ++i)
				earlier = earlier || (g_route[i].input != step.input && g_names[i] == s.action);
			if (earlier) continue;
			// The dash (or walk) under a dash attack is not the attack.
			if (step.dashAttack && (s.action.find("Dash") != std::string::npos || s.action.find("Walk") != std::string::npos))
				continue;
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

	void WriteChart()
	{
		std::ofstream out(Folder() + (g_check ? L"check_chart.txt" : L"chart.txt"));
		int press = 0;
		for (size_t i = 0; i < g_route.size(); ++i)
		{
			press += g_firstRoute[i] + InputFrames(i);
			std::vector<uint16_t> parsed;
			TasManager::TryParseCommand(g_route[i].input, &parsed);
			const int buttons = parsed.back() & 0x3F0;
			int routeHit = -1;
			for (const auto& w : g_windows[i])
				if (w.first == press - 1) routeHit = w.second;
			out << g_route[i].input << '|' << buttons << '|' << press - 1 << '|' << routeHit << '|';
			for (const auto& w : g_windows[i]) out << w.first << ':' << w.second << ',';
			out << '\n';
		}
		Finish(g_summary + " Rhythm chart saved.");
	}

	// Tries every wait of one step of the found route, the earlier ones as in the route.
	void MapStep()
	{
		if (g_mapStep >= g_route.size())
		{
			WriteChart();
			return;
		}
		g_chosen.assign(g_firstRoute.begin(), g_firstRoute.begin() + g_mapStep);
		g_levels.assign(g_mapStep + 1, Level());
		g_levels.back().probed = true;
		EnterLevel();
	}

	// The search is over: map the windows of the first route for the rhythm chart.
	void SearchDone(const std::string& summary)
	{
		g_summary = summary;
		if (g_firstRoute.empty())
		{
			Finish(summary);
			return;
		}
		g_mapping = true;
		g_windows.assign(g_route.size(), {});
		// The first move is where the chart's clock starts.
		g_windows[0].push_back({ g_firstRoute[0] + InputFrames(0) - 1, -1 });
		g_mapStep = 1;
		MapStep();
	}

	void RouteFound(int lastWait)
	{
		if (g_firstRoute.empty())
		{
			g_firstRoute = g_chosen;
			g_firstRoute.push_back(lastWait);
		}
		for (int gap : g_chosen) g_routesCsv << gap << ' ';
		g_routesCsv << lastWait << '\n';
		g_routesCsv.flush();
		++g_routes;
	}

	// Goes on to the next step with `wait` chosen for the current one, which hit on `hitFrame`.
	void Descend(int wait, int hitFrame = -1)
	{
		Level next;
		next.lastHit = hitFrame >= 0 ? hitFrame : g_levels.back().lastHit;
		g_chosen.push_back(wait);
		// One-route mode starts pressing on the frame the earlier hit lands, not before.
		if (g_stopAtFirst && next.lastHit >= 0)
		{
			const int first = next.lastHit - ChosenFrames() - InputFrames(g_levels.size()) + 1;
			next.gap = first < 0 ? 0 : (first > g_maxGap ? g_maxGap : first);
		}
		g_levels.push_back(next);
		EnterLevel();
	}

	// The top step has nothing more to try: find the next thing to do.
	void Backtrack()
	{
		while (!g_levels.empty())
		{
			Level& top = g_levels.back();
			const bool hasNext = g_levels.size() < g_route.size();

			// Waits that were mapped first and are followed afterwards.
			if (hasNext && !g_stopAtFirst && top.follow < top.working.size())
			{
				const int wait = top.working[top.follow++];
				Descend(wait);
				return;
			}
			g_levels.pop_back();
			if (!g_chosen.empty()) g_chosen.pop_back();

			// One-route mode: a step followed as soon as it worked carries on from its next wait.
			// Movement steps too: a later dash can connect when the earliest one does not.
			if (g_stopAtFirst && g_levels.size() > 1 && g_levels.back().gap < g_maxGap)
			{
				++g_levels.back().gap;
				EnterLevel();
				return;
			}
		}
		SearchDone(g_routes ? "Checked everything: " + std::to_string(g_routes) + " complete routes."
			: std::string("No working route found. Try a larger max wait or check the CSV."));
	}

	// The repeated input has played: start testing just before the move first happened.
	void FinishProbe()
	{
		const size_t current = g_levels.size() - 1;
		const Step& step = g_route[current];
		Level& level = g_levels[current];
		Verdict v;
		if (g_phase == Phase::Saved)
		{
			v = g_saved[g_key];
		}
		else
		{
			int hitFrame = -1;
			const int lastPress = g_pressFrame;
			g_pressFrame = g_checkpoint;
			v.works = Judge(step, false, &v.reason, &v.action, &hitFrame);
			g_pressFrame = lastPress;
			for (int f = g_checkpoint + 1; v.works && f < static_cast<int>(g_samples.size()); ++f)
			{
				if (g_samples[f].valid && g_samples[f].action == v.action) { v.hit = f; break; }
			}
			Save(v);
		}
		const bool seen = v.works;
		const int first = v.hit;
		const std::string action = v.action;

		for (int gap : g_chosen) g_csv << gap << ' ';
		g_csv << ',' << current + 1 << ',' << step.input << ",probe," << first << ','
			<< (seen ? "possible" : "never") << ",repeated input," << action << ",-1\n";
		g_csv.flush();
		++g_trials;
		level.probed = true;

		if (first < 0)
		{
			Backtrack();
			return;
		}
		std::vector<uint16_t> parsed;
		TasManager::TryParseCommand(step.input, &parsed);
		// A few frames early, so the exact first wait is still found by testing.
		const int wait = first - ChosenFrames() - static_cast<int>(parsed.size()) - 3;
		const int earliest = wait < 0 ? 0 : (wait > g_maxGap ? g_maxGap : wait);
		if (earliest > level.gap) level.gap = earliest;
		StartTrial();
	}

	void Advance()
	{
		const size_t current = g_levels.size() - 1;
		Level& level = g_levels[current];
		Verdict v;
		if (g_phase == Phase::Saved)
		{
			v = g_saved[g_key];
		}
		else
		{
			v.works = Judge(g_route[current], current == 0, &v.reason, &v.action, &v.hit);
			Save(v);
		}
		std::string reason = v.reason;
		const std::string action = v.action;
		const int hitFrame = v.hit;
		const bool works = v.works;
		++g_trials;
		if (works) g_names[current] = action;

		// A wait that hits on the same frame as an earlier one leaves the same situation behind,
		// so the later steps are not searched again for it.
		bool duplicate = false;
		if (works && !g_mapping && g_skipDuplicates && g_route[current].mustHit && current + 1 < g_route.size())
		{
			const auto seen = level.hits.emplace(hitFrame, level.gap);
			duplicate = !seen.second;
			if (duplicate) reason = "same as wait " + std::to_string(seen.first->second);
		}

		for (int gap : g_chosen) g_csv << gap << ' ';
		g_csv << ',' << current + 1 << ',' << g_route[current].input << ',' << level.gap << ','
			<< g_pressFrame + 1 << ',' << (works ? "works" : "fails") << ',' << reason << ','
			<< action << ',' << hitFrame << '\n';
		g_csv.flush();
		if (works && !duplicate) level.working.push_back(level.gap);

		if (g_mapping)
		{
			if (works) g_windows[current].push_back({ g_pressFrame, hitFrame });
			if (level.gap < g_maxGap)
			{
				++level.gap;
				StartTrial();
				return;
			}
			++g_mapStep;
			MapStep();
			return;
		}

		const bool last = current + 1 == g_route.size();
		if (works && !duplicate && g_stopAtFirst)
		{
			if (last)
			{
				RouteFound(level.gap);
				SearchDone("Route found.");
				return;
			}
			Descend(level.gap, hitFrame);
			return;
		}

		// The first step has nothing before it, so waiting changes nothing.
		const int lastGap = current == 0 ? 0 : g_maxGap;
		// Once the combo has dropped before the press, later waits are no use either.
		if (reason != "combo dropped" && level.gap < lastGap)
		{
			++level.gap;
			StartTrial();
			return;
		}

		if (last && !g_stopAtFirst)
		{
			for (int wait : level.working) RouteFound(wait);
		}
		Backtrack();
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

		const std::wstring stamp = std::to_wstring(std::time(nullptr)) + L".csv";
		g_csv.open(Folder() + L"results_" + stamp);
		g_routesCsv.open(Folder() + L"routes_" + stamp);
		if (!g_csv || !g_routesCsv)
		{
			g_status = "Could not write the results file.";
			return;
		}
		g_csv << "earlier_gaps,step,input,gap,press_frame,result,reason,action,hit_frame\n";
		g_routesCsv << "wait_before_each_step\n";

		if (!tas.SaveBaseSnapshot())
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		g_levels.assign(1, Level());
		g_chosen.clear();
		g_trials = 0;
		g_routes = 0;
		g_checkpoint = 0;
		g_firstRoute.clear();
		g_mapping = false;
		OpenSaved();
		g_names.assign(g_route.size(), std::string());
		g_phase = Phase::WaitingForBase;
		g_status = "Saving the start position...";
	}
}

void ComboHunt::OnGameFrame()
{
	ComboRhythm::OnGameFrame();
	if (g_phase != Phase::Running && g_phase != Phase::Probing) return;
	Record(TasManager::Instance().GetCursor());
}

void ComboHunt::Update()
{
	if (g_phase == Phase::Idle) return;
	TasManager& tas = TasManager::Instance();
	if (tas.IsPlaybackRunning())
	{
		// A verdict that cannot change any more ends the try early.
		if (g_phase == Phase::Probing)
		{
			// Stop as soon as the movement has started.
			const std::string& expect = g_route[g_levels.size() - 1].expect;
			for (size_t f = g_checkpoint + 1; !expect.empty() && f < g_samples.size(); ++f)
			{
				if (g_samples[f].valid && g_samples[f].action.find(expect) != std::string::npos)
				{
					tas.StopPlayback();
					break;
				}
			}
		}
		if (g_phase == Phase::Running)
		{
			const size_t current = g_levels.size() - 1;
			std::string reason, action;
			int hitFrame = -1;
			if (Judge(g_route[current], current == 0, &reason, &action, &hitFrame) || reason == "combo dropped")
				tas.StopPlayback();
		}
		return;
	}

	if (g_phase == Phase::WaitingForBase)
	{
		if (!tas.HasBaseSnapshot()) Finish("The start position could not be saved.");
		else EnterLevel();
		return;
	}
	if (g_phase == Phase::Positioning)
	{
		if (!tas.SaveCheckpoint()) Finish("Stopped: could not save the step's savestate.");
		else StartTrial();
		return;
	}
	if (g_phase == Phase::Probing)
	{
		FinishProbe();
		return;
	}
	if (g_phase == Phase::Running)
	{
		Advance();
		return;
	}
	// Saved results need no playback: take several per displayed frame.
	for (int i = 0; i < 50 && g_phase == Phase::Saved; ++i)
	{
		const bool probe = g_key.find("|probe") != std::string::npos;
		if (probe) FinishProbe();
		else Advance();
	}
}

void ComboHunt::StartCheck(bool crouching)
{
	if (g_phase != Phase::Idle) return;
	g_keptMaxGap = g_maxGap;
	g_keptCrouching = g_crouching;
	g_keptStopAtFirst = g_stopAtFirst;
	g_keptSkip = g_skipDuplicates;
	g_keptTurbo = g_turbo;
	g_keptReuse = g_reuse;
	g_check = true;
	g_maxGap = 40;
	g_crouching = crouching;
	g_stopAtFirst = true;
	g_skipDuplicates = true;
	g_turbo = false;
	g_reuse = false;
	DeleteFileW((Folder() + L"check_chart.txt").c_str());
	Start();
	if (g_phase == Phase::Idle) EndCheck();
}

void ComboHunt::StartWith(const HuntSettings& settings)
{
	if (g_phase != Phase::Idle) return;
	g_maxGap = settings.maxGap;
	g_crouching = settings.crouching;
	g_stopAtFirst = settings.stopAtFirst;
	g_skipDuplicates = settings.skipDuplicates;
	g_turbo = settings.turbo;
	g_reuse = settings.reuse;
	g_turboFailed = false;
	Start();
}

bool ComboHunt::IsRunning()
{
	return g_phase != Phase::Idle;
}

const std::string& ComboHunt::GetStatus()
{
	return g_status;
}

int ComboHunt::TurboBudgetMs()
{
	const bool playing = g_phase == Phase::Positioning || g_phase == Phase::Probing || g_phase == Phase::Running;
	return g_turbo && !g_turboFailed && playing && TasManager::Instance().IsPlaybackRunning() ? 12 : 0;
}

void ComboHunt::TurboFailed()
{
	g_turboFailed = true;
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
		ImGui::Checkbox("Stop at first full route", &g_stopAtFirst);
		ImGui::Checkbox("Skip duplicate timings", &g_skipDuplicates);
		if (ImGui::Checkbox("Turbo (experimental)", &g_turbo)) g_turboFailed = false;
		ImGui::Checkbox("Reuse saved results", &g_reuse);
		if (ImGui::Button("Clear saved results")) ClearSaved();
		if (!ComboCopy::IsCopy()) ImGui::Checkbox("Hunt in a second copy", &g_inCopy);
		if (ImGui::Button("Start hunt"))
		{
			if (g_inCopy) ComboCopy::StartHunt({ g_maxGap, g_crouching, g_stopAtFirst, g_skipDuplicates, g_turbo, g_reuse });
			else Start();
		}
		ComboRhythm::DrawButton();
		ComboCopy::Draw(g_crouching);
	}
	else
	{
		if (ImGui::Button("Stop hunt"))
		{
			TasManager::Instance().StopPlayback();
			Cancel();
		}
		ImGui::Text("Full routes found: %d", g_routes);
		if (g_mapping) ImGui::Text("Mapping the windows for the rhythm chart...");
		ImGui::Text("Step %d of %d, wait %d, %d tries so far",
			static_cast<int>(g_levels.size()), static_cast<int>(g_route.size()),
			g_levels.empty() ? 0 : g_levels.back().gap, g_trials);
	}
	ImGui::TextWrapped("%s", g_status.c_str());
	if (g_turboFailed) ImGui::TextWrapped("Turbo is off: an extra tick did not advance the game.");
}
