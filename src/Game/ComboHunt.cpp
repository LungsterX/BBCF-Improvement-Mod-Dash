#include "ComboHunt.h"

#include "Core/interfaces.h"
#include "Core/utils.h"
#include "Game/ComboCopy.h"
#include "Game/ComboRhythm.h"
#include "Game/ComboSheet.h"
#include "Game/Scr/ScrStateReader.h"
#include "Game/TasManager.h"
#include "Hooks/hooks_bbcf.h"

#include <imgui.h>

#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

namespace
{
	// Frames watched after a step's press for its move to start and hit.
	constexpr int kTailFrames = 90;
	// Most frames a dash is pressed ahead of its attack when the same frame does not work.
	constexpr int kMaxDashLead = 8;
	// "Try every timing": frames of delay tried for each step, and the tries one timing may take
	// to finish the combo before it is left unsettled.
	constexpr int kVaryWaits = 10;
	constexpr int kVaryTries = 400;
	constexpr size_t kSheetColumns = 200;

	struct Step
	{
		std::string input;    // numpad notation, e.g. 6B, 214C, 656
		std::string filler;   // direction held while waiting before this step
		bool mustHit = true;  // false: a movement step such as a dash
		std::string expect;   // optional: part of the move's internal name
		bool dashAttack = false;   // an attack with a dash: lead 0 forces the flag on its own frame
		std::string attack;        // dashAttack: the attack alone
		std::string dash;          // dashAttack: the dash alone, such as 5sp
		std::string between;       // dashAttack: held between an earlier dash and the attack
		std::string label;         // the move as typed
	};

	struct Sample
	{
		bool valid = false;
		std::string action;
		struct CharacterState
		{
			int x, y, facing, spriteFrame, actionTime, hitstop, hitstun, hits;
			std::string action, sprite;

			bool operator<(const CharacterState& other) const
			{
				return std::tie(x, y, facing, action, sprite, spriteFrame, actionTime, hitstop, hitstun, hits)
					< std::tie(other.x, other.y, other.facing, other.action, other.sprite, other.spriteFrame,
						other.actionTime, other.hitstop, other.hitstun, other.hits);
			}
		};
		CharacterState p1, p2;
		int hitstun = 0;
		int hits = 0;
		bool stunned = false;   // the opponent cannot act: hitstun left, or frozen
	};

	// The search state of one step: every gap is tried, then the working ones are followed.
	struct Level
	{
		int gap = 0;
		int lead = 0;               // frames the dash is pressed before the attack
		std::vector<std::pair<int, int>> working;   // gap, lead
		size_t follow = 0;
		bool probed = false;        // movement step: the earliest moment has been looked for
		int lastHit = -1;           // frame the latest earlier step hit on
		std::map<std::tuple<int, int, Sample::CharacterState, Sample::CharacterState>, int> hits;
		// hit frame, lead, and observed state -> first wait that gave it
		int ok = 0;                 // timings that worked, duplicates included
		std::map<std::pair<int, int>, int> hitAt;   // gap, lead -> hit frame
		// Attack after an attack, seen by playing on without pressing anything.
		bool watched = false;
		int cancelAt = -1;          // press frame of a cancel: the last frame of the hit's hitstop
		int freeAt = -1;            // first press frame on which P1 can act again
		int backFrom = -1, backTo = -1;   // waits skipped over, tried after the others
		bool back = false;          // those are being tried now
	};

	enum class Phase { Idle, WaitingForBase, Positioning, Watching, Probing, Running, Saved };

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
	std::vector<int> g_leads;       // dash lead taken for each earlier step
	std::vector<Sample> g_samples;  // by movie frame
	std::ofstream g_csv;
	std::string g_status = "Idle.";
	int g_maxGap = 120;
	char g_combo[1024] = "";
	bool g_comboLoaded = false;

	bool g_vary = false;            // after a route is found, try every timing of every step
	bool g_varying = false;
	size_t g_varyStep = 0;
	int g_varyStart = 0;            // tries made when the timing under test started
	int g_varyWorks = 0, g_varyFails = 0;
	std::ofstream g_varyCsv;
	std::vector<int> g_firstLastHits;

	// The frame-by-frame spreadsheet: the route and one column for each kind of dead end.
	std::vector<std::vector<ComboSheet::Cell>> g_columns;
	std::set<std::string> g_columnKinds;
	std::wstring g_sheetPath;
	bool g_crouching = false;
	int g_trials = 0;
	int g_pressFrame = 0;
	int g_checkpoint = 0;           // movie frame of the savestate tries start from
	bool g_stopAtFirst = true;
	int g_routes = 0;
	std::ofstream g_routesCsv;
	bool g_turbo = false;
	bool g_turboWatch = true;
	bool g_turboFailed = false;
	bool g_inCopy = false;          // "Start hunt" runs the route in a second copy of the game
	bool g_skipDuplicates = false;
	std::vector<std::string> g_names;   // the move each step produced the last time it worked

	bool g_reuse = false;
	std::map<std::string, Verdict> g_saved;
	std::ofstream g_savedFile;
	std::string g_key;                  // identifies the try that is up

	// The rhythm chart: after a route is found, every wait of each of its steps is tried.
	std::vector<int> g_firstRoute;
	std::vector<int> g_firstLeads;
	bool g_mapping = false;
	size_t g_mapStep = 0;
	// One press that worked, from one situation: the frame it connects (or the movement starts)
	// on, and the situation it leaves for the next step. -1: none, -2: not mapped.
	struct Press { int press, result, child; };
	// A situation a step can start from, named by the previous step's result.
	struct MapState
	{
		int at = -1;
		std::vector<int> chosen, leads;
		int lastHit = -1;
		std::vector<Press> presses;
	};
	constexpr int kMaxStates = 24;   // situations mapped per step, besides the route's own
	std::vector<std::vector<MapState>> g_states;
	size_t g_mapState = 0;
	std::vector<std::string> g_firstNames;   // the move each step of the found route did

	// Every complete route of the last hunt, for all_routes_<time>.xlsx and for drawing.
	// low..high, same: the waits of a step that connect on the same frame and are listed only once.
	struct RouteRow { std::vector<int> waits, leads, hits, slack, low, high, same; };
	std::wstring g_groupedPath;
	int g_reused = 0;              // attempts answered from saved results
	constexpr size_t kMaxRows = 20000;
	std::vector<RouteRow> g_allRoutes;
	bool g_routesUnsaved = false;
	std::wstring g_allRoutesPath;
	char g_drawText[128] = "1";
	bool g_drawing = false;
	std::vector<size_t> g_drawList;
	size_t g_drawAt = 0;
	std::string g_summary;

	// The frame recorder: every played frame of both characters, as data for a simulator.
	bool g_record = false;
	std::ofstream g_trace;
	int g_run = 0;                  // playbacks written to the trace

	std::vector<scrState*> g_scripts;   // P1's moves as the game's scripts describe them
	int g_scriptsChar = -1;

	// The check run uses its own settings and chart; the user's settings come back after it.
	bool g_check = false;
	int g_keptMaxGap = 40;
	bool g_keptCrouching = false, g_keptStopAtFirst = true, g_keptSkip = true, g_keptTurbo = false, g_keptTurboWatch = true, g_keptReuse = false;
	bool g_keptRecord = false;
	bool g_keptVary = false;

	void EndCheck()
	{
		if (!g_check) return;
		g_check = false;
		g_maxGap = g_keptMaxGap;
		g_crouching = g_keptCrouching;
		g_stopAtFirst = g_keptStopAtFirst;
		g_skipDuplicates = g_keptSkip;
		g_turbo = g_keptTurbo;
		g_turboWatch = g_keptTurboWatch;
		g_reuse = g_keptReuse;
		g_record = g_keptRecord;
		g_vary = g_keptVary;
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

	// The route as typed in the panel, kept in combo.txt.
	const char* const kDefaultCombo =
		"6B > j.214C > dash 2B > 5C > sj9 > j.C > j.2C > j9 > j.2C > j.C > j.D > dash 22C > "
		"6B > j.214C > dash 3C > 214B > ~C";

	void LoadCombo()
	{
		if (g_comboLoaded) return;
		g_comboLoaded = true;
		std::string line;
		std::ifstream in(Folder() + L"combo.txt");
		if (!std::getline(in, line) || line.empty()) line = kDefaultCombo;
		if (!line.empty() && line.back() == '\r') line.pop_back();
		snprintf(g_combo, sizeof(g_combo), "%s", line.c_str());
	}

	void SaveCombo()
	{
		std::ofstream out(Folder() + L"combo.txt");
		out << g_combo << '\n';
	}

	std::string Trim(const std::string& text)
	{
		const size_t first = text.find_first_not_of(" \t\r\n");
		if (first == std::string::npos) return std::string();
		return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
	}

	// One move as a player writes it (j.2C, sj9, jc, 22C, ~C) as a step of inputs.
	bool ParseMove(std::string move, Step* step)
	{
		step->label = move;
		step->filler = "5";
		std::string lower = move;
		for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		const bool jump = lower == "jc" || (lower.size() == 2 && lower[0] == 'j' && lower[1] >= '7' && lower[1] <= '9');
		const bool superJump = lower.size() == 3 && lower.compare(0, 2, "sj") == 0 && lower[2] >= '7' && lower[2] <= '9';
		if (jump || superJump)
		{
			// Dashes are forced through the Dash Button bit; jumps are plain directions.
			const std::string direction(1, lower == "jc" ? '9' : lower.back());
			step->input = superJump ? "2" + direction : direction;
			step->mustHit = false;
			step->expect = "Jump";
			return true;
		}
		if (lower.compare(0, 2, "j.") == 0) move = move.substr(2);
		if (!move.empty() && move[0] == '~') move = "5" + move.substr(1);   // a follow-up button
		// A doubled direction needs neutral between, or it reads as one held direction.
		if (move.compare(0, 2, "22") == 0) move = "252" + move.substr(2);
		step->input = move;
		std::vector<uint16_t> parsed;
		return !move.empty() && TasManager::TryParseCommand(move, &parsed);
	}

	// Moves separated by ">"; "dash X" and "bdash X" are an attack with a dash.
	bool LoadRoute()
	{
		g_route.clear();
		if (g_check)
		{
			for (const char* input : { "5B", "5C", "3C" })
			{
				Step step;
				step.input = step.label = input;
				step.filler = "5";
				g_route.push_back(step);
			}
			return true;
		}
		LoadCombo();
		std::istringstream moves(g_combo);
		std::string token;
		while (std::getline(moves, token, '>'))
		{
			token = Trim(token);
			if (token.empty()) continue;
			std::string lower = token;
			for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			std::string dash;
			if (lower.compare(0, 5, "dash ") == 0)
			{
				dash = DashButtonOnSpecial(0) ? "sp" : "ap";
				token = Trim(token.substr(5));
			}
			else if (lower.compare(0, 6, "bdash ") == 0)
			{
				dash = "spap";
				token = Trim(token.substr(6));
			}
			Step step;
			if (!ParseMove(token, &step) || (!dash.empty() && !step.mustHit))
			{
				g_status = "Cannot read this move in the route: " + token;
				return false;
			}
			if (step.label[0] == '~' && !g_route.empty()) step.label = g_route.back().label + step.label;
			if (!dash.empty())
			{
				// The dash goes on the attack's own frame; earlier only if that never works.
				step.attack = step.input;
				step.dash = "5" + dash;
				step.between = "6";
				step.input += dash;
				step.dashAttack = true;
				step.label = "Dash + " + step.label;
			}
			g_route.push_back(step);
		}
		if (g_route.empty())
		{
			g_status = "The route is empty.";
			return false;
		}
		if (!g_route.front().mustHit)
		{
			g_status = "The route has to start with an attack.";
			return false;
		}
		SaveCombo();
		return true;
	}

	std::string SavedFileName()
	{
		// Anything outside the route that changes what a try shows. Counter hit is not readable.
		const CharData* p1 = g_interfaces.player1.GetData();
		const CharData* p2 = g_interfaces.player2.GetData();
		std::ostringstream setup;
		setup << p1->charIndex << ' ' << p2->charIndex << ' ' << p1->position_x << ' ' << p1->position_y << ' '
			<< p2->position_x << ' ' << p2->position_y << ' ' << g_crouching << ' ' << g_turbo << ' ' << g_turboWatch << ' ' << __DATE__ << __TIME__;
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

	int InputFrames(size_t step, int lead)
	{
		std::vector<uint16_t> parsed;
		TasManager::TryParseCommand(lead > 0 ? g_route[step].attack : g_route[step].input, &parsed);
		return static_cast<int>(parsed.size()) + lead;
	}

	// Frames taken by the chosen steps.
	int ChosenFrames()
	{
		int frames = 0;
		for (size_t i = 0; i < g_chosen.size(); ++i) frames += g_chosen[i] + InputFrames(i, g_leads[i]);
		return frames;
	}

	std::string WaitText(int wait, int lead)
	{
		return std::to_string(wait) + (lead > 0 ? "+dash" + std::to_string(lead) : std::string());
	}

	// The try's identity: the steps and waits up to and including this one.
	std::string Key(size_t current, const std::string& wait)
	{
		std::string key;
		for (size_t i = 0; i <= current; ++i)
		{
			const Step& step = g_route[i];
			key += step.input + "|" + step.filler + "|" + step.between + "|" + (step.mustHit ? "hit|" : "move|")
				+ step.expect + "|" + (i < current ? WaitText(g_chosen[i], g_leads[i]) : wait) + ";";
		}
		return key;
	}

	int InputFrames(size_t step, int lead);

	// One row per route: for each step its wait, dash timing, press and hit frames, and how many
	// timings of that step connect from the same earlier ones (only known when every route is searched).
	void WriteAllRoutes()
	{
		std::vector<std::vector<ComboSheet::Cell>> columns;
		auto column = [&](const std::string& title)
		{
			columns.push_back({ { title, ComboSheet::White } });
			return columns.size() - 1;
		};
		auto put = [&](size_t at, const std::string& text) { columns[at].push_back({ text, ComboSheet::White }); };
		const size_t number = column("Route"), tightest = column("Tightest slack"), waits = column("Total wait");
		struct Columns { size_t wait, dash, press, hit, slack; };
		std::vector<Columns> steps;
		for (size_t i = 0; i < g_route.size(); ++i)
		{
			const std::string name = std::to_string(i + 1) + ". " + g_route[i].label + " ";
			Columns c = {};
			c.wait = column(name + "wait");
			if (g_route[i].dashAttack) c.dash = column(name + "dash early");
			c.press = column(name + "press");
			c.hit = column(name + "hit");
			c.slack = column(name + "slack");
			steps.push_back(c);
		}
		for (size_t r = 0; r < g_allRoutes.size(); ++r)
		{
			const RouteRow& row = g_allRoutes[r];
			int press = 0, total = 0, least = 0;
			for (size_t i = 0; i < row.waits.size(); ++i)
			{
				press += row.waits[i] + InputFrames(i, row.leads[i]);
				total += row.waits[i];
				put(steps[i].wait, std::to_string(row.waits[i]));
				if (g_route[i].dashAttack) put(steps[i].dash, std::to_string(row.leads[i]));
				put(steps[i].press, std::to_string(press));
				put(steps[i].hit, row.hits[i] < 0 ? "-" : std::to_string(row.hits[i]));
				put(steps[i].slack, row.slack[i] > 0 ? std::to_string(row.slack[i]) : "not swept");
				// The first move has nothing to be late for.
				if (i > 0 && row.slack[i] > 0 && (least == 0 || row.slack[i] < least)) least = row.slack[i];
			}
			put(number, std::to_string(r + 1));
			put(tightest, least ? std::to_string(least) : "not swept");
			put(waits, std::to_string(total));
		}
		if (!ComboSheet::Write(g_allRoutesPath, columns, 16))
			g_status += " The route list could not be written.";
	}

	// The same routes, one row for each different result (the frames every move connects on).
	void WriteGroupedRoutes()
	{
		struct Group
		{
			long long ways = 0;
			size_t example = 0;
			std::vector<int> low, high, leadLow, leadHigh;
		};
		std::map<std::vector<int>, Group> groups;
		for (size_t r = 0; r < g_allRoutes.size(); ++r)
		{
			const RouteRow& row = g_allRoutes[r];
			Group& group = groups[row.hits];
			long long ways = 1;
			for (const int same : row.same)
				if (ways < 1000000000LL) ways *= same;
			if (!group.ways)
			{
				group.example = r;
				group.low = row.low;
				group.high = row.high;
				group.leadLow = group.leadHigh = row.leads;
			}
			group.ways += ways;
			for (size_t i = 0; i < row.hits.size(); ++i)
			{
				if (row.low[i] < group.low[i]) group.low[i] = row.low[i];
				if (row.high[i] > group.high[i]) group.high[i] = row.high[i];
				if (row.leads[i] < group.leadLow[i]) group.leadLow[i] = row.leads[i];
				if (row.leads[i] > group.leadHigh[i]) group.leadHigh[i] = row.leads[i];
			}
		}
		// Most forgiving first.
		std::vector<std::pair<const std::vector<int>*, const Group*>> order;
		for (const auto& g : groups) order.push_back({ &g.first, &g.second });
		std::stable_sort(order.begin(), order.end(),
			[](const auto& a, const auto& b) { return a.second->ways > b.second->ways; });

		std::vector<std::vector<ComboSheet::Cell>> columns;
		auto column = [&](const std::string& title)
		{
			columns.push_back({ { title, ComboSheet::White } });
			return columns.size() - 1;
		};
		auto put = [&](size_t at, long long value) { columns[at].push_back({ std::to_string(value), ComboSheet::White }); };
		const size_t number = column("Result"), ways = column("Ways"), example = column("Example route to draw");
		struct Columns { size_t hit, low, high, dashLow, dashHigh; };
		std::vector<Columns> steps;
		for (size_t i = 0; i < g_route.size(); ++i)
		{
			const std::string name = std::to_string(i + 1) + ". " + g_route[i].label + " ";
			Columns c = {};
			c.hit = column(name + "hit");
			c.low = column(name + "wait from");
			c.high = column(name + "wait to");
			if (g_route[i].dashAttack)
			{
				c.dashLow = column(name + "dash early from");
				c.dashHigh = column(name + "dash early to");
			}
			steps.push_back(c);
		}
		for (size_t n = 0; n < order.size(); ++n)
		{
			const std::vector<int>& hits = *order[n].first;
			const Group& group = *order[n].second;
			put(number, static_cast<long long>(n + 1));
			put(ways, group.ways);
			put(example, static_cast<long long>(group.example + 1));
			for (size_t i = 0; i < hits.size(); ++i)
			{
				if (hits[i] < 0) columns[steps[i].hit].push_back({ "-", ComboSheet::White });
				else put(steps[i].hit, hits[i]);
				put(steps[i].low, group.low[i]);
				put(steps[i].high, group.high[i]);
				if (!g_route[i].dashAttack) continue;
				put(steps[i].dashLow, group.leadLow[i]);
				put(steps[i].dashHigh, group.leadHigh[i]);
			}
		}
		if (!ComboSheet::Write(g_groupedPath, columns, 16))
			g_status += " The grouped route list could not be written.";
	}

	void Finish(const std::string& status)
	{
		g_status = status;
		g_phase = Phase::Idle;
		if (g_csv.is_open()) g_csv.close();
		if (g_routesCsv.is_open()) g_routesCsv.close();
		if (g_savedFile.is_open()) g_savedFile.close();
		if (g_trace.is_open()) g_trace.close();
		if (g_varyCsv.is_open()) g_varyCsv.close();
		if (!g_columns.empty() && !ComboSheet::Write(g_sheetPath, g_columns))
			g_status += " The spreadsheet could not be written.";
		g_columns.clear();
		if (g_routesUnsaved)
		{
			WriteAllRoutes();
			WriteGroupedRoutes();
		}
		if (!g_drawing && g_trials > 0)
		{
			g_status += " Total attempts: " + std::to_string(g_trials);
			if (g_reused) g_status += " (" + std::to_string(g_reused) + " of them read from saved results)";
			g_status += ".";
		}
		g_routesUnsaved = false;
		g_drawing = false;
		g_varying = false;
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
		// A frozen opponent (j.D) stays caught after the hitstun counter has run out.
		s.stunned = s.hitstun > 0 || ActionName(p2->currentAction).find("CmnActFreeze") != std::string::npos;
		auto observe = [](const CharData* c)
		{
			return Sample::CharacterState{
				c->position_x, c->position_y, c->facingLeft, c->frameCounterCurrentSprite, c->actionTime,
				c->hitstop, c->hitstun, c->hitCount, ActionName(c->currentAction), ActionName(c->currentSprite)
			};
		};
		s.p1 = observe(p1);
		s.p2 = observe(p2);
	}

	const scrState* Script(const std::string& action)
	{
		for (const scrState* state : g_scripts)
			if (state && state->name == action) return state;
		return nullptr;
	}

	bool Attacks(const scrState& state, size_t from)
	{
		for (size_t i = from; i < state.frame_activity_status.size(); ++i)
			if ((static_cast<int>(state.frame_activity_status[i]) & 0x0F) == static_cast<int>(FrameActivity::Active))
				return true;
		return false;
	}

	// Frames from a move's press to the first frame it can be active on, or -1 when not known.
	int Startup(const std::string& action)
	{
		const scrState* state = Script(action);
		if (!state) return -1;
		for (size_t i = 0; i < state->frame_activity_status.size(); ++i)
			if ((static_cast<int>(state->frame_activity_status[i]) & 0x0F) == static_cast<int>(FrameActivity::Active))
				return static_cast<int>(i);
		return -1;
	}

	// True unless it is certain that no earlier step can hit again after `press`: if one can,
	// pressing later may let it, and the opponent stays stunned longer.
	bool EarlierCanStillHit(size_t current, int press)
	{
		for (size_t i = 0; i < current; ++i)
		{
			const scrState* state = Script(g_names[i]);
			if (!state) continue;   // a jump or a dash
			for (const auto& spawned : state->frame_EA_effect_pairs)
				if (Attacks(spawned.second, 0)) return true;   // a projectile may still be out
		}
		const std::string& previous = g_names[current - 1];
		const scrState* state = Script(previous);
		if (!state) return true;
		// Still in the previous move at the press? Then count how far into it, leaving out the
		// frames frozen by hitstop (the opponent's hitstun does not move on them).
		if (g_samples[press].action != previous) return false;
		int elapsed = 0;
		for (int f = press; f > 0; --f)
		{
			const Sample& s = g_samples[f];
			const Sample& before = g_samples[f - 1];
			if (!s.valid || !before.valid) return true;
			if (!(s.stunned && s.hitstun == before.hitstun)) ++elapsed;
			if (before.action != previous) return Attacks(*state, static_cast<size_t>(elapsed > 0 ? elapsed - 1 : 0));
		}
		return true;
	}

	// No later press of this step can work: even the move's fastest active frame comes after the
	// opponent is free. Whether it became active in this try does not matter.
	bool TooLate(size_t current, const std::string& action)
	{
		const int startup = Startup(action);
		if (current == 0 || startup < 0) return false;
		for (int f = g_checkpoint + 1; f < static_cast<int>(g_samples.size()); ++f)
		{
			if (!g_samples[f - 1].valid || !g_samples[f].valid) continue;
			if (g_samples[f - 1].stunned && !g_samples[f].stunned)
				return g_pressFrame + startup >= f && !EarlierCanStillHit(current, g_pressFrame);
		}
		return false;
	}

	void TraceCharacter(const CharData* c)
	{
		g_trace << ',' << c->position_x << ',' << c->position_y << ',' << (c->facingLeft ? 1 : 0) << ','
			<< ActionName(c->currentAction) << ',' << ActionName(c->currentSprite) << ','
			<< c->frameCounterCurrentSprite << ',' << c->actionTime << ',' << c->hitstop << ','
			<< c->hitstun << ',' << c->hitCount;
	}

	void Trace(size_t frame)
	{
		const CharData* p1 = g_interfaces.player1.GetData();
		const CharData* p2 = g_interfaces.player2.GetData();
		if (!g_trace.is_open() || !p1 || !p2) return;
		g_trace << g_run << ',' << frame;
		TraceCharacter(p1);
		TraceCharacter(p2);
		g_trace << '\n';
	}

	// Says what the following frames play: `p1` is the input of every frame after `from`.
	void TraceRun(int from, const std::string& p1)
	{
		if (!g_trace.is_open()) return;
		std::string before;
		for (size_t i = 0; i < g_chosen.size() && from > 0; ++i)
			before += WaitText(g_chosen[i], g_leads[i]) + " ";
		g_trace << "#run," << ++g_run << ",from," << from << ",earlier_waits," << before << ",input," << p1 << '\n';
		Trace(from);
	}

	std::string MoveName(const std::string& action)
	{
		for (size_t i = 0; i < g_route.size() && i < g_names.size(); ++i)
			if (!action.empty() && g_names[i] == action)
				return g_route[i].dashAttack ? g_route[i].label.substr(7) : g_route[i].label;
		if (action.find("JumpPre") != std::string::npos) return "Prejump";
		if (action.find("Jump") != std::string::npos) return "Jump";
		if (action.find("Dash") != std::string::npos) return action.find("BDash") != std::string::npos ? "Backdash" : "Dash";
		if (action.find("Walk") != std::string::npos) return "Walk";
		return action;
	}

	// One column of the spreadsheet: what each frame of the try that just ran was.
	std::vector<ComboSheet::Cell> Column(size_t current, const std::string& action, bool route)
	{
		std::vector<ComboSheet::Cell> cells;
		std::string move, phaseName;
		int moveFrame = 0, phaseCount = 0, hitstop = 0;
		bool combo = false, dashed = false;
		for (size_t f = 1; f < g_samples.size(); ++f)
		{
			const Sample& s = g_samples[f];
			const Sample& before = g_samples[f - 1];
			if (!s.valid) break;
			if (before.valid && before.stunned && !s.stunned)
			{
				cells.push_back({ route ? "Opponent Recovers" : "Combo Dropped (opp: Hitstun 0)", ComboSheet::White });
				break;
			}
			combo = combo || s.stunned;
			// The opponent's hitstun does not count down during hitstop. It shows up one sample
			// late, so a frame is judged by the next one while the same move goes on.
			const size_t at = f + 1 < g_samples.size() && g_samples[f + 1].valid && g_samples[f + 1].action == s.action ? f + 1 : f;
			const bool frozen = g_samples[at - 1].valid && g_samples[at].hitstun > 0
				&& g_samples[at].hitstun == g_samples[at - 1].hitstun && g_samples[at].action == g_samples[at - 1].action;
			// Neutral frames before the first move are not part of the combo.
			if (cells.empty() && s.action.find("_NEUTRAL") != std::string::npos) continue;
			const bool started = cells.empty() || !before.valid || s.action != before.action;
			if (started)
			{
				moveFrame = phaseCount = hitstop = 0;
				phaseName.clear();
				dashed = before.valid && before.action.find("Dash") != std::string::npos;
				move = MoveName(s.action);
				if (s.action == action && current < g_route.size())
					move = g_route[current].dashAttack ? g_route[current].label.substr(7) : g_route[current].label;
			}
			const std::string left = combo && s.hitstun > 0 && s.hitstun <= 3 && f + 3 >= g_samples.size() - kTailFrames
				? " (Hitstun Left: " + std::to_string(s.hitstun) + ")" : std::string();
			if (frozen)
			{
				cells.push_back({ move + ", Hitstop " + std::to_string(++hitstop) + left, ComboSheet::Hitstop });
				continue;
			}
			hitstop = 0;
			++moveFrame;
			const scrState* script = Script(s.action);
			std::string phase;
			ComboSheet::Color color = ComboSheet::White;
			if (s.action.find("StiffLoop") != std::string::npos) color = ComboSheet::Landing;
			else if (s.action.find("Jump") != std::string::npos || s.action.find("Dash") != std::string::npos
				|| s.action.find("Walk") != std::string::npos) color = ComboSheet::Movement;
			else if (script && Attacks(*script, 0))
			{
				const size_t index = static_cast<size_t>(moveFrame - 1);
				const bool active = index < script->frame_activity_status.size() &&
					(static_cast<int>(script->frame_activity_status[index]) & 0x0F) == static_cast<int>(FrameActivity::Active);
				const bool startup = !active && static_cast<int>(index) < Startup(s.action);
				phase = active ? "Active" : startup ? "Startup" : "Recovery";
				color = active ? ComboSheet::Active : startup ? ComboSheet::Startup : ComboSheet::Recovery;
			}
			if (phase != phaseName) phaseCount = 0;
			phaseName = phase;
			std::string text = move + ", " + (phase.empty() ? std::to_string(moveFrame) : phase + " " + std::to_string(++phaseCount));
			// A dash on the attack's own frame: no dash frames came before it.
			bool dashAttack = false;
			for (const Step& step : g_route)
				dashAttack = dashAttack || (step.dashAttack && step.label.substr(7) == move);
			if (moveFrame == 1 && phase == "Startup" && dashAttack && !dashed) text = "Dash + " + text;
			cells.push_back({ text + left, color });
		}
		return cells;
	}

	void KeepColumn(size_t current, const std::string& action, const std::string& kind)
	{
		if (g_check || g_mapping || g_columns.size() >= kSheetColumns) return;
		if (!g_columnKinds.insert(std::to_string(current) + " " + kind).second) return;
		g_columns.push_back(Column(current, action, kind == "route"));
	}

	// Numpad text for `waits` frames of the step's filler and then its input. With a lead, the
	// dash comes first and the attack that many frames later.
	std::string StepText(const Step& step, int wait, int lead, int* frames)
	{
		std::string text;
		for (int f = 0; f < wait; ++f) text += step.filler + " ";
		if (lead > 0)
		{
			text += step.dash + " ";
			for (int f = 1; f < lead; ++f) text += step.between + " ";
		}
		const std::string& input = lead > 0 ? step.attack : step.input;
		std::vector<uint16_t> parsed;
		TasManager::TryParseCommand(input, &parsed);
		text += input + " ";
		*frames += wait + lead + static_cast<int>(parsed.size());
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
		for (size_t i = 0; i < g_chosen.size(); ++i) p1 += StepText(g_route[i], g_chosen[i], g_leads[i], &frames);

		g_samples.assign(frames + 1, Sample());
		if (!tas.LoadBaseSnapshot())
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		Record(0);
		g_checkpoint = frames;
		TraceRun(0, p1);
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
				p1 += StepText(g_route[current], 0, 0, &frames) + "5 ";
				++frames;
			}
		}
		else
		{
			p1 = StepText(g_route[current], g_levels[current].gap, g_levels[current].lead, &frames);
		}
		g_pressFrame = prefix + frames - 1;
		g_key = Key(current, probe ? "probe" + std::to_string(g_maxGap)
			: WaitText(g_levels[current].gap, g_levels[current].lead));

		const bool watch = g_stopAtFirst && !g_drawing && current > 0 && g_route[current].mustHit
			&& g_route[current - 1].mustHit && !g_levels[current].watched && g_levels[current].lastHit >= 0;
		if (watch)
		{
			frames = g_maxGap;
			p1.clear();
			for (int f = 0; f < frames; ++f) p1 += "5 ";
		}

		if (g_reuse && !watch && !g_drawing && g_saved.count(g_key))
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
		TraceRun(g_checkpoint, p1);
		if (!Play(p1, frames))
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		g_phase = watch ? Phase::Watching : probe ? Phase::Probing : Phase::Running;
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
		// An attack can already show on the frame of its press (seen with j.C out of a jump).
		const int from = step.mustHit && g_pressFrame > 0 ? g_pressFrame - 1 : g_pressFrame;
		const Sample& before = g_samples[from];
		if (!before.valid)
		{
			*reason = "no data";
			return false;
		}
		// The opponent left hitstun before this press: no press this late can continue the combo.
		for (int f = g_checkpoint + 1; !firstStep && f <= g_pressFrame; ++f)
		{
			if (g_samples[f - 1].valid && g_samples[f].valid && g_samples[f - 1].stunned && !g_samples[f].stunned)
			{
				*reason = "combo dropped";
				return false;
			}
		}

		int started = -1;
		for (int f = from + 1; f < static_cast<int>(g_samples.size()); ++f)
		{
			const Sample& s = g_samples[f];
			// Common actions (the parts of a jump, landing, standing) are never an attack.
			if (step.mustHit && s.action.compare(0, 6, "CmnAct") == 0) continue;
			// Falling back to neutral is the previous move ending, not this one coming out.
			if (!s.valid || s.action == before.action || s.action.find("_NEUTRAL") != std::string::npos) continue;
			// Nor is landing or standing up again.
			if (s.action == "CmnActStand" || s.action.find("Landing") != std::string::npos) continue;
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
			// After a jump step the jump has to come out first: an early button can cancel
			// into another attack instead.
			if (index > 0 && g_route[index - 1].expect == "Jump" && step.expect != "Jump")
			{
				bool jumped = false;
				for (int j = ChosenFrames(); j <= f && !jumped; ++j)
					jumped = g_samples[j].valid && g_samples[j].action.find("Jump") != std::string::npos;
				if (!jumped)
				{
					*action = s.action;
					*reason = "jump did not come out";
					return false;
				}
			}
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
			const bool newHit = s.hits > previous.hits || (!previous.stunned && s.stunned);
			if (!newHit) continue;
			*hitFrame = f;
			if (!firstStep && !previous.stunned)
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

	// The frame the found route presses a step's attack on.
	int RoutePress(size_t step)
	{
		int press = 0;
		for (size_t i = 0; i <= step; ++i) press += g_firstRoute[i] + InputFrames(i, g_firstLeads[i]);
		return press - 1;
	}

	// The chart: the route's steps, then every mapped situation with the presses that work in it.
	void WriteChart()
	{
		std::ofstream out(Folder() + (g_check ? L"check_chart.txt" : L"chart.txt"));
		out << "chart2\n";
		int situations = 0;
		for (size_t i = 0; i < g_route.size(); ++i)
		{
			const Step& step = g_route[i];
			const int lead = g_firstLeads[i];
			std::vector<uint16_t> parsed;
			TasManager::TryParseCommand(lead > 0 ? step.attack : step.input, &parsed);
			const char kind = step.mustHit ? 'A' : step.expect == "Jump" ? 'J' : 'D';
			// step|index|label|buttons|kind|route press|dash frames ahead|move name
			out << "step|" << i << '|' << step.label << '|' << (parsed.back() & 0x3F0) << '|' << kind << '|'
				<< RoutePress(i) << '|' << lead << '|' << (i < g_firstNames.size() ? g_firstNames[i] : std::string()) << '\n';
		}
		// The first move is where the chart's clock starts.
		out << "first|" << (g_firstLastHits.size() > 1 ? g_firstLastHits[1] : -1) << '\n';
		for (size_t i = 1; i < g_states.size(); ++i)
			for (size_t n = 0; n < g_states[i].size(); ++n)
			{
				// state|step|index|previous result|press:result:next,...
				out << "state|" << i << '|' << n << '|' << g_states[i][n].at << '|';
				for (const Press& p : g_states[i][n].presses) out << p.press << ':' << p.result << ':' << p.child << ',';
				out << '\n';
				++situations;
			}
		Finish(g_summary + " Rhythm chart saved (" + std::to_string(situations) + " situations).");
	}

	// A press that worked while mapping: note it, and keep the situation it leads to.
	void MapPress(size_t current, const Level& level, const std::string& action, int hitFrame)
	{
		const bool mustHit = g_route[current].mustHit;
		int result = hitFrame;
		if (!mustHit)
		{
			// A movement: the frame it starts on. Saved results keep no frames.
			result = g_pressFrame;
			for (int f = g_pressFrame + 1; f < static_cast<int>(g_samples.size()); ++f)
				if (g_samples[f].valid && g_samples[f].action == action) { result = f; break; }
		}
		int child = -1;
		if (current + 1 < g_route.size())
		{
			std::vector<MapState>& next = g_states[current + 1];
			for (size_t n = 0; n < next.size() && child < 0; ++n)
				if (next[n].at == result) child = static_cast<int>(n);
			if (child < 0 && (static_cast<int>(next.size()) < kMaxStates || g_pressFrame == RoutePress(current)))
			{
				MapState state;
				state.at = result;
				state.chosen = g_chosen;
				state.chosen.push_back(level.gap);
				state.leads = g_leads;
				state.leads.push_back(level.lead);
				state.lastHit = mustHit ? hitFrame : level.lastHit;
				child = static_cast<int>(next.size());
				next.push_back(state);
			}
			if (child < 0) child = -2;
		}
		g_states[current][g_mapState].presses.push_back({ g_pressFrame, result, child });
		// A button pressed during the hitstop comes out as that same cancel: no need to try each.
		if (level.watched && g_pressFrame == level.cancelAt)
			for (int press = level.lastHit; press < level.cancelAt; ++press)
				g_states[current][g_mapState].presses.push_back({ press, result, child });
	}

	// Tries every press of one step from one situation.
	void MapStep()
	{
		while (g_mapStep < g_states.size() && g_mapState >= g_states[g_mapStep].size())
		{
			++g_mapStep;
			g_mapState = 0;
		}
		if (g_mapStep >= g_states.size())
		{
			WriteChart();
			return;
		}
		const MapState& state = g_states[g_mapStep][g_mapState];
		g_chosen = state.chosen;
		g_leads = state.leads;
		g_levels.assign(g_mapStep + 1, Level());
		g_levels.back().probed = true;
		g_levels.back().lead = g_firstLeads[g_mapStep];
		g_levels.back().lastHit = state.lastHit;
		EnterLevel();
	}

	void MapRoute()
	{
		g_varying = false;
		g_mapping = true;
		g_states.assign(g_route.size(), {});
		if (g_route.size() > 1)
		{
			MapState state;
			state.at = g_firstLastHits[1];
			state.chosen.assign(1, g_firstRoute[0]);
			state.leads.assign(1, g_firstLeads[0]);
			state.lastHit = g_firstLastHits[1];
			g_states[1].push_back(state);
		}
		g_mapStep = 1;
		g_mapState = 0;
		MapStep();
	}

	int FirstGap(size_t step, int lead, int lastHit);
	bool NextTry(bool dropped);

	// Every timing of one step: the earlier steps as in the found route.
	void VaryStep()
	{
		if (g_varyStep >= g_route.size())
		{
			g_summary += " Every timing tried: " + std::to_string(g_varyWorks) + " work, "
				+ std::to_string(g_varyFails) + " do not.";
			MapRoute();
			return;
		}
		g_chosen.assign(g_firstRoute.begin(), g_firstRoute.begin() + g_varyStep);
		g_leads.assign(g_firstLeads.begin(), g_firstLeads.begin() + g_varyStep);
		g_levels.assign(g_varyStep + 1, Level());
		Level& level = g_levels.back();
		level.probed = true;
		level.lastHit = g_firstLastHits[g_varyStep];
		level.gap = FirstGap(g_varyStep, 0, level.lastHit);
		g_varyStart = g_trials;
		EnterLevel();
	}

	void Variant(const std::string& outcome, bool works)
	{
		const Level& level = g_levels[g_varyStep];
		g_varyCsv << g_varyStep + 1 << ',' << g_route[g_varyStep].label << ',' << level.gap << ',' << level.lead << ','
			<< outcome << '\n';
		g_varyCsv.flush();
		++(works ? g_varyWorks : g_varyFails);
	}

	// Back to the step being varied, on to its next timing.
	void NextVariant(bool dropped)
	{
		g_levels.resize(g_varyStep + 1);
		g_chosen.resize(g_varyStep);
		g_leads.resize(g_varyStep);
		g_varyStart = g_trials;
		if (NextTry(dropped))
		{
			EnterLevel();
			return;
		}
		++g_varyStep;
		VaryStep();
	}

	// The search is over: the other timings if asked for, then the rhythm chart.
	void SearchDone(const std::string& summary)
	{
		g_summary = summary;
		if (g_firstRoute.empty())
		{
			Finish(summary);
			return;
		}
		if (g_vary && g_stopAtFirst && g_route.size() > 1)
		{
			g_varying = true;
			g_varyStep = 1;
			g_varyWorks = g_varyFails = 0;
			VaryStep();
			return;
		}
		MapRoute();
	}

	void RouteFound(int lastWait, int lastLead)
	{
		if (g_firstRoute.empty())
		{
			g_firstRoute = g_chosen;
			g_firstRoute.push_back(lastWait);
			g_firstLeads = g_leads;
			g_firstLeads.push_back(lastLead);
			g_firstNames = g_names;
			g_firstLastHits.clear();
			for (const Level& level : g_levels) g_firstLastHits.push_back(level.lastHit);
		}
		for (size_t i = 0; i < g_chosen.size(); ++i) g_routesCsv << WaitText(g_chosen[i], g_leads[i]) << ' ';
		g_routesCsv << WaitText(lastWait, lastLead) << '\n';
		g_routesCsv.flush();
		if (!g_check && g_allRoutes.size() < kMaxRows && g_levels.size() == g_route.size())
		{
			RouteRow row;
			row.waits = g_chosen;
			row.waits.push_back(lastWait);
			row.leads = g_leads;
			row.leads.push_back(lastLead);
			for (size_t i = 0; i < g_levels.size(); ++i)
			{
				const auto hit = g_levels[i].hitAt.find({ row.waits[i], row.leads[i] });
				row.hits.push_back(hit == g_levels[i].hitAt.end() || !g_route[i].mustHit ? -1 : hit->second);
				row.slack.push_back(g_stopAtFirst ? 0 : g_levels[i].ok);
				int low = row.waits[i], high = row.waits[i], same = 1;
				if (g_skipDuplicates && !g_stopAtFirst && g_route[i].mustHit && i + 1 < g_levels.size())
				{
					same = 0;
					for (const auto& other : g_levels[i].hitAt)
					{
						if (other.first.second != row.leads[i] || other.second != row.hits[i]) continue;
						++same;
						if (other.first.first < low) low = other.first.first;
						if (other.first.first > high) high = other.first.first;
					}
					if (!same) same = 1;
				}
				row.low.push_back(low);
				row.high.push_back(high);
				row.same.push_back(same);
			}
			g_allRoutes.push_back(row);
			g_routesUnsaved = true;
		}
		++g_routes;
	}

	// The first wait of a step: one-route mode starts pressing the attack on the frame the earlier
	// hit lands, not before.
	int FirstGap(size_t step, int lead, int lastHit)
	{
		if (!g_stopAtFirst || lastHit < 0) return 0;
		const int first = lastHit - ChosenFrames() - InputFrames(step, lead) + 1;
		return first < 0 ? 0 : (first > g_maxGap ? g_maxGap : first);
	}

	// The wait that puts a step's button on a given frame.
	int GapFor(size_t step, int lead, int press)
	{
		const int gap = press - ChosenFrames() - InputFrames(step, lead) + 1;
		return gap < 0 ? 0 : (gap > g_maxGap ? g_maxGap : gap);
	}

	// The wait a step's sweep starts from.
	int EarliestGap(size_t step, const Level& level, int lead)
	{
		if (!level.watched) return FirstGap(step, lead, level.lastHit);
		return GapFor(step, lead, level.backFrom >= 0 ? level.freeAt : level.cancelAt);
	}

	// The next wait with the same dash timing: one frame later, then the skipped ones.
	bool NextWait(Level& level, int limit, bool dropped)
	{
		if (!dropped && level.gap < (level.back ? level.backTo : limit))
		{
			++level.gap;
			return true;
		}
		if (level.back || level.backFrom < 0) return false;
		level.back = true;
		level.gap = level.backFrom;
		return true;
	}

	// Nothing came out on the cancel frame: this move cannot cancel there, so go on from the
	// frame P1 can act again. The frames between are kept for afterwards.
	void SkipToFree(size_t step, Level& level, bool works, const std::string& reason, const std::string& action, int early)
	{
		if (!level.watched || works || level.back || level.backFrom >= 0 || reason == "combo dropped") return;
		if (level.gap != GapFor(step, level.lead, level.cancelAt)) return;
		if (!action.empty() && action.compare(0, 6, "CmnAct") != 0) return;
		const int target = GapFor(step, level.lead, level.freeAt - early);
		if (target <= level.gap + 1) return;
		level.backFrom = level.gap + 1;
		level.backTo = target - 1;
		level.gap = target - 1;
	}

	// The watch has played: find where the hitstop ends and where P1 is free again.
	void FinishWatch()
	{
		const size_t current = g_levels.size() - 1;
		Level& level = g_levels[current];
		const int size = static_cast<int>(g_samples.size());
		auto frozen = [&](int f)
		{
			return f > 0 && f < size && g_samples[f].valid && g_samples[f - 1].valid && g_samples[f].hitstun > 0
				&& g_samples[f].hitstun == g_samples[f - 1].hitstun && g_samples[f].action == g_samples[f - 1].action;
		};
		int cancel = level.lastHit;
		// The freeze shows one sample late.
		while (frozen(cancel + 2)) ++cancel;
		int free = cancel + 1;
		for (int f = cancel + 1; f < size; ++f)
		{
			const std::string& action = g_samples[f].action;
			if (action.find("_NEUTRAL") != std::string::npos || action == "CmnActStand" || action.find("StiffEnd") != std::string::npos
				|| action.find("LandingEnd") != std::string::npos || action.find("CmnActJump") != std::string::npos)
			{
				free = f - 1;
				break;
			}
		}
		level.watched = true;
		level.cancelAt = cancel;
		level.freeAt = free;
		level.gap = GapFor(current, level.lead, cancel);
		for (size_t i = 0; i < g_chosen.size(); ++i) g_csv << WaitText(g_chosen[i], g_leads[i]) << ' ';
		g_csv << ',' << current + 1 << ',' << g_route[current].input << ",watch,0,,ok,hitstop ends on frame "
			<< cancel + 1 << " and P1 is free on frame " << free + 1 << ",," << -1 << '\n';
		g_csv.flush();
		++g_trials;
		StartTrial();
	}

	// Moves the top step to its next try: a later wait, then, for a dash attack, the dash one
	// more frame ahead. False when there is none.
	bool NextTry(bool dropped)
	{
		const size_t current = g_levels.size() - 1;
		Level& level = g_levels.back();
		// The first step has nothing before it, so waiting changes nothing.
		const int lastGap = current == 0 ? 0 : g_maxGap;
		int limit = lastGap;
		if (g_varying && current == g_varyStep)
		{
			const int most = EarliestGap(current, level, level.lead) + kVaryWaits;
			if (most < limit) limit = most;
		}
		// Once the combo has dropped before the press, later waits are no use either.
		if (NextWait(level, limit, dropped)) return true;
		if (!g_route[current].dashAttack || level.lead >= kMaxDashLead) return false;
		++level.lead;
		level.backFrom = level.backTo = -1;
		level.back = false;
		level.gap = EarliestGap(current, level, level.lead);
		return true;
	}

	// Goes on to the next step with `wait` chosen for the current one, which hit on `hitFrame`.
	void Descend(int wait, int lead, int hitFrame = -1)
	{
		Level next;
		next.lastHit = hitFrame >= 0 ? hitFrame : g_levels.back().lastHit;
		g_chosen.push_back(wait);
		g_leads.push_back(lead);
		next.gap = FirstGap(g_levels.size(), 0, next.lastHit);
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
				const std::pair<int, int> wait = top.working[top.follow++];
				Descend(wait.first, wait.second);
				return;
			}
			g_levels.pop_back();
			if (!g_chosen.empty()) { g_chosen.pop_back(); g_leads.pop_back(); }

			// The rest of the combo cannot be finished from the timing under test.
			if (g_varying && g_levels.size() == g_varyStep + 1)
			{
				Variant("works but the combo cannot be finished", false);
				NextVariant(false);
				return;
			}

			// One-route mode: a step followed as soon as it worked carries on from its next wait.
			// Movement steps too: a later dash can connect when the earliest one does not.
			if (g_stopAtFirst && g_levels.size() > 1 && NextTry(false))
			{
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
			++g_reused;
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

		for (size_t i = 0; i < g_chosen.size(); ++i) g_csv << WaitText(g_chosen[i], g_leads[i]) << ' ';
		g_csv << ',' << current + 1 << ',' << step.input << ",probe,0," << first << ','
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

	// Plays one route of the list again, to draw it frame by frame.
	void DrawNext()
	{
		if (g_drawAt >= g_drawList.size())
		{
			Finish("Drew " + std::to_string(g_drawList.size()) + " routes.");
			return;
		}
		const RouteRow& row = g_allRoutes[g_drawList[g_drawAt]];
		g_chosen.assign(row.waits.begin(), row.waits.end() - 1);
		g_leads.assign(row.leads.begin(), row.leads.end() - 1);
		g_levels.assign(row.waits.size(), Level());
		g_levels.back().gap = row.waits.back();
		g_levels.back().lead = row.leads.back();
		g_levels.back().probed = true;
		EnterLevel();
	}

	void DrawRoutes()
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
		g_drawList.clear();
		std::string text = g_drawText;
		for (char& c : text) if (c < '0' || c > '9') c = ' ';
		std::istringstream numbers(text);
		for (size_t n = 0; numbers >> n && g_drawList.size() < 50;)
			if (n >= 1 && n <= g_allRoutes.size()) g_drawList.push_back(n - 1);
		if (g_drawList.empty())
		{
			g_status = "Type route numbers from the all_routes file, such as 1, 5, 12.";
			return;
		}
		if (!tas.SaveBaseSnapshot())
		{
			g_status = "Stopped: " + tas.GetError();
			return;
		}
		g_drawing = true;
		g_drawAt = 0;
		g_checkpoint = 0;
		g_columns.clear();
		g_sheetPath = Folder() + L"drawn_" + std::to_wstring(std::time(nullptr)) + L".xlsx";
		g_status = "Drawing routes...";
		g_phase = Phase::WaitingForBase;
	}

	void Advance()
	{
		const size_t current = g_levels.size() - 1;
		Level& level = g_levels[current];
		if (g_drawing)
		{
			std::vector<ComboSheet::Cell> column = Column(current, g_names[current], true);
			column.insert(column.begin(), { "Route " + std::to_string(g_drawList[g_drawAt] + 1), ComboSheet::White });
			g_columns.push_back(column);
			++g_drawAt;
			DrawNext();
			return;
		}
		Verdict v;
		if (g_phase == Phase::Saved)
		{
			v = g_saved[g_key];
			++g_reused;
		}
		else
		{
			v.works = Judge(g_route[current], current == 0, &v.reason, &v.action, &v.hit);
			if (!v.works && !g_mapping && v.reason != "combo dropped" && TooLate(current, v.action))
				v.reason = "too late";
			Save(v);
		}
		std::string reason = v.reason;
		const std::string action = v.action;
		const int hitFrame = v.hit;
		bool works = v.works;
		// Once a route is known, another move that happens to hit is not a success.
		if (works && (g_mapping || g_varying) && current < g_firstNames.size()
			&& !g_firstNames[current].empty() && action != g_firstNames[current])
		{
			works = false;
			reason = "wrong move";
		}
		++g_trials;
		if (works) g_names[current] = action;
		if (works && !g_mapping)
		{
			++level.ok;
			level.hitAt[{ level.gap, level.lead }] = hitFrame;
		}

		// Keep separate timings by default: equal hit frames do not prove equal spacing or state.
		// Optional deduplication only groups identical observable states at the hit frame.
		bool duplicate = false;
		if (works && !g_mapping && g_skipDuplicates && g_route[current].mustHit && current + 1 < g_route.size()
			&& hitFrame >= 0 && hitFrame < static_cast<int>(g_samples.size())
			&& g_samples[hitFrame].valid)
		{
			const Sample& hit = g_samples[hitFrame];
			const auto seen = level.hits.emplace(std::make_tuple(hitFrame, level.lead, hit.p1, hit.p2), level.gap);
			duplicate = !seen.second;
			if (duplicate) reason = "same as wait " + std::to_string(seen.first->second);
		}

		for (size_t i = 0; i < g_chosen.size(); ++i) g_csv << WaitText(g_chosen[i], g_leads[i]) << ' ';
		g_csv << ',' << current + 1 << ',' << g_route[current].input << ',' << level.gap << ',' << level.lead << ','
			<< g_pressFrame + 1 << ',' << (works ? "works" : "fails") << ',' << reason << ','
			<< action << ',' << hitFrame << '\n';
		g_csv.flush();
		if (works && !duplicate) level.working.push_back({ level.gap, level.lead });

		if (g_mapping)
		{
			if (works) MapPress(current, level, action, hitFrame);
			// Past the end of the opponent's hitstun no later press can work.
			const bool over = !works && (reason == "combo dropped"
				|| (g_phase != Phase::Saved && TooLate(current, action)));
			// A few frames before P1 is free, in case the game buffers the press.
			SkipToFree(current, level, works, reason, action, 5);
			if (NextWait(level, g_maxGap, over))
			{
				StartTrial();
				return;
			}
			++g_mapState;
			MapStep();
			return;
		}

		const bool last = current + 1 == g_route.size();
		if (!works && g_phase != Phase::Saved) KeepColumn(current, action, reason);
		SkipToFree(current, level, works, reason, action, 0);
		if (g_varying && current == g_varyStep)
		{
			if (works && !duplicate && !last)
			{
				g_varyStart = g_trials;
				Descend(level.gap, level.lead, hitFrame);
				return;
			}
			Variant(works && !duplicate ? "combo works" : reason, works);
			NextVariant(reason == "combo dropped" || reason == "too late");
			return;
		}
		if (g_varying && (works && last))
		{
			Variant("combo works", true);
			NextVariant(false);
			return;
		}
		if (g_varying && g_trials - g_varyStart > kVaryTries)
		{
			Variant("not settled", false);
			NextVariant(false);
			return;
		}
		if (works && !duplicate && g_stopAtFirst)
		{
			if (last)
			{
				if (g_phase != Phase::Saved) KeepColumn(current, action, "route");
				RouteFound(level.gap, level.lead);
				SearchDone("Route found.");
				return;
			}
			Descend(level.gap, level.lead, hitFrame);
			return;
		}

		if (NextTry(reason == "combo dropped" || reason == "too late"))
		{
			StartTrial();
			return;
		}

		if (last && !g_stopAtFirst)
		{
			for (const auto& wait : level.working) RouteFound(wait.first, wait.second);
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
		g_allRoutes.clear();
		g_routesUnsaved = false;
		g_trials = 0;
		g_reused = 0;
		if (!LoadRoute()) return;
		// Parsed once per character; an empty list only means nothing is cut early.
		if (g_scriptsChar != p1->charIndex || g_scripts.empty())
		{
			g_scripts = parse_scr_guarded(GetBbcfBaseAdress(), 1);
			g_scriptsChar = p1->charIndex;
		}

		const std::wstring stamp = std::to_wstring(std::time(nullptr)) + L".csv";
		g_csv.open(Folder() + L"results_" + stamp);
		g_routesCsv.open(Folder() + L"routes_" + stamp);
		if (!g_csv || !g_routesCsv)
		{
			g_status = "Could not write the results file.";
			return;
		}
		g_csv << "earlier_gaps,step,input,gap,dash_lead,press_frame,result,reason,action,hit_frame\n";
		g_routesCsv << "wait_before_each_step\n";

		if (!tas.SaveBaseSnapshot())
		{
			Finish("Stopped: " + tas.GetError());
			return;
		}
		g_levels.assign(1, Level());
		g_chosen.clear();
		g_leads.clear();
		g_run = 0;
		if (g_record)
		{
			g_trace.open(Folder() + L"trace_" + stamp);
			if (!g_trace)
			{
				Finish("Could not write the trace file.");
				return;
			}
			const char* const columns[] = { "x", "y", "facing_left", "action", "sprite", "sprite_frame",
				"action_time", "hitstop", "hitstun", "hits" };
			g_trace << "#chars," << p1->charIndex << ',' << g_interfaces.player2.GetData()->charIndex
				<< ",p2_crouches," << (g_crouching ? 1 : 0) << "\nrun,frame";
			for (const char* player : { "p1_", "p2_" })
				for (const char* column : columns) g_trace << ',' << player << column;
			g_trace << '\n';
		}
		g_trials = 0;
		g_routes = 0;
		g_checkpoint = 0;
		g_firstRoute.clear();
		g_firstLeads.clear();
		g_mapping = false;
		g_varying = false;
		g_columns.clear();
		g_columnKinds.clear();
		g_sheetPath = Folder() + L"sheet_" + std::to_wstring(std::time(nullptr)) + L".xlsx";
		g_allRoutesPath = Folder() + L"all_routes_" + std::to_wstring(std::time(nullptr)) + L".xlsx";
		g_groupedPath = Folder() + L"grouped_routes_" + std::to_wstring(std::time(nullptr)) + L".xlsx";
		if (g_vary)
		{
			g_varyCsv.open(Folder() + L"variations_" + stamp);
			g_varyCsv << "step,move,wait,dash_ahead,outcome\n";
		}
		OpenSaved();
		g_names.assign(g_route.size(), std::string());
		g_phase = Phase::WaitingForBase;
		g_status = "Saving the start position...";
	}
}

void ComboHunt::OnGameFrame()
{
	ComboRhythm::OnGameFrame();
	// The steps before the savestate are only played here: the move before the next step
	// starts in them, and they go to the trace too.
	if (g_phase == Phase::Positioning && TasManager::Instance().IsPlaybackRunning())
	{
		Record(TasManager::Instance().GetCursor());
		Trace(TasManager::Instance().GetCursor());
	}
	if (g_phase != Phase::Running && g_phase != Phase::Probing && g_phase != Phase::Watching) return;
	Record(TasManager::Instance().GetCursor());
	Trace(TasManager::Instance().GetCursor());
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
			const bool works = Judge(g_route[current], current == 0, &reason, &action, &hitFrame);
			// The last step plays out, so the spreadsheet shows the whole of it.
			if ((works && (g_mapping || current + 1 < g_route.size())) || reason == "combo dropped")
				tas.StopPlayback();
		}
		return;
	}

	if (g_phase == Phase::WaitingForBase)
	{
		if (!tas.HasBaseSnapshot()) Finish("The start position could not be saved.");
		else if (g_drawing) DrawNext();
		else EnterLevel();
		return;
	}
	if (g_phase == Phase::Positioning)
	{
		if (!tas.SaveCheckpoint()) Finish("Stopped: could not save the step's savestate.");
		else StartTrial();
		return;
	}
	if (g_phase == Phase::Watching)
	{
		FinishWatch();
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
	g_keptTurboWatch = g_turboWatch;
	g_keptReuse = g_reuse;
	g_keptRecord = g_record;
	g_keptVary = g_vary;
	g_check = true;
	g_maxGap = 40;
	g_crouching = crouching;
	g_stopAtFirst = true;
	g_skipDuplicates = true;
	g_turbo = false;
	g_reuse = false;
	g_record = false;
	g_vary = false;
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
	g_turboWatch = settings.turboWatch;
	g_reuse = settings.reuse;
	g_record = settings.record;
	g_vary = settings.vary;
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
	const bool watching = g_phase == Phase::Watching && g_turboWatch;
	return g_turbo && !g_turboFailed && (playing || watching) && TasManager::Instance().IsPlaybackRunning() ? 12 : 0;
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

	ImGui::TextWrapped("Stand at the start position with P1 facing right. Results are in BBCF_IM\\ComboHunt.");
	if (g_phase == Phase::Idle)
	{
		LoadCombo();
		ImGui::InputText("Route", g_combo, sizeof(g_combo));
		ImGui::TextWrapped("Moves separated by >. dash 2B, sj9 (super jump), j9, j.C, 22C, ~C (follow-up).");
		if (ImGui::Button("Use the Jin vs Litchi route")) snprintf(g_combo, sizeof(g_combo), "%s", kDefaultCombo);
		ImGui::SliderInt("Max wait (frames)", &g_maxGap, 5, 120);
		ImGui::Checkbox("P2 holds crouch", &g_crouching);
		ImGui::Checkbox("Stop at first full route", &g_stopAtFirst);
		if (g_stopAtFirst) ImGui::Checkbox("Then try every timing (long)", &g_vary);
		ImGui::Checkbox("Skip equivalent observed states (approximate)", &g_skipDuplicates);
		if (ImGui::Checkbox("Turbo (experimental)", &g_turbo)) g_turboFailed = false;
		if (g_turbo)
		{
			ImGui::Indent();
			ImGui::Checkbox("Turbo during watch phases", &g_turboWatch);
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("Fast-forward the hitstop and recovery observation too. Turn off to watch those phases at normal speed.");
			ImGui::Unindent();
		}
		ImGui::Checkbox("Reuse saved results", &g_reuse);
		if (ImGui::Button("Clear saved results")) ClearSaved();
		ImGui::Checkbox("Record frames (trace_<time>.csv)", &g_record);
		if (!ComboCopy::IsCopy()) ImGui::Checkbox("Hunt in a second copy", &g_inCopy);
		if (ImGui::Button("Start hunt"))
		{
			if (g_inCopy)
			{
				SaveCombo();
				ComboCopy::StartHunt({ g_maxGap, g_crouching, g_stopAtFirst, g_skipDuplicates, g_turbo, g_turboWatch, g_reuse, g_record, g_vary });
			}
			else Start();
		}
		if (!g_allRoutes.empty())
		{
			ImGui::InputText("Route numbers to draw", g_drawText, sizeof(g_drawText));
			if (ImGui::Button("Draw these routes")) DrawRoutes();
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
		if (g_mapping) ImGui::Text("Mapping the rhythm chart: step %d of %d, situation %d.", static_cast<int>(g_mapStep) + 1,
			static_cast<int>(g_route.size()), static_cast<int>(g_mapState) + 1);
		if (g_varying) ImGui::Text("Every timing of step %d: %d work, %d do not",
			static_cast<int>(g_varyStep) + 1, g_varyWorks, g_varyFails);
		ImGui::Text("Step %d of %d, wait %d, dash %d ahead, %d attempts so far",
			static_cast<int>(g_levels.size()), static_cast<int>(g_route.size()),
			g_levels.empty() ? 0 : g_levels.back().gap, g_levels.empty() ? 0 : g_levels.back().lead, g_trials);
	}
	ImGui::TextWrapped("%s", g_status.c_str());
	if (g_turboFailed) ImGui::TextWrapped("Turbo is off: an extra tick did not advance the game.");
}
