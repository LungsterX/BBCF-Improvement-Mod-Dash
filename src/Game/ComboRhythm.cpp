#include "ComboRhythm.h"

#include "Core/interfaces.h"
#include "Core/utils.h"
#include "Hooks/hooks_battle_input.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace
{
	// Six button lanes and one for jumps and dashes.
	constexpr int kLanes = 7;
	const char* const kLaneName[kLanes] = { "A", "B", "C", "D", "AP", "SP", "Move" };
	// Bits of the packed battle input. SP (0x200) is a guess: the raw value is shown to check it.
	const int kLaneBit[kLanes - 1] = { 16, 32, 64, 128, 256, 512 };
	constexpr uint16_t kSpecial = 0x200;
	constexpr int kGiveUp = 60;   // frames past the expected press before a move counts as missed

	const ImU32 kGreen = IM_COL32(60, 210, 90, 255);
	const ImU32 kDarkGreen = IM_COL32(20, 125, 60, 255);
	const ImU32 kYellow = IM_COL32(235, 200, 50, 255);
	const ImU32 kRed = IM_COL32(225, 70, 70, 255);
	const ImU32 kWhite = IM_COL32(230, 230, 240, 255);

	// One step of the route the hunt found, and what the player did with it.
	struct Note
	{
		std::string label;
		int buttons = 0;
		char kind = 'A';            // A attack, J jump, D dash or other movement
		int press = 0;              // frame of the press in the route
		int lead = 0;               // frames a separate dash is pressed ahead of the attack
		std::string move;           // the move's internal name
		int result = -1;            // frame the route's press connects or the movement starts on

		int pressed = -10000;       // the player's press, on the chart's clock
		bool started = false;
		std::string verdict;
		ImU32 color = 0;
	};

	// The hunt's map: for each step, the situations it can start from and the presses that
	// work in each. next: the situation left for the following step, -1 none, -2 not mapped.
	struct Press { int press, result, next; };
	struct Situation
	{
		int at = -1;
		std::vector<Press> presses;
		bool viable = false;        // the combo can still be finished from here
		std::vector<int> sizes;     // working presses for this step and each later one
		int best = -1;              // the press nearest the route's timing
	};

	std::vector<Note> g_notes;
	std::vector<std::vector<Situation>> g_steps;
	size_t g_next = 0;              // next note waiting for its outcome
	size_t g_nextPress = 0;         // next note waiting for its press
	int g_situation = 0;            // of step g_next
	int g_shift = 0;                // how far the player has moved the rest of the chart
	int g_clock = 0;
	unsigned g_start = 0;           // game frame matching clock 0
	unsigned g_lastFrame = 0;
	bool g_on = false;
	bool g_started = false;
	bool g_over = false;
	int g_overAt = 0;
	uint16_t g_previous = 5;
	uint16_t g_raw = 5;
	std::string g_action;
	int g_hits = 0;
	bool g_stunned = false;
	std::string g_message;
	std::string g_last;             // the latest verdict, kept on screen
	ImU32 g_lastColor = 0;
	bool g_startRequest = false;

	void Restart()
	{
		g_next = g_nextPress = 0;
		g_situation = g_shift = 0;
		g_started = g_over = false;
		g_clock = g_notes.empty() ? 0 : g_notes.front().press;
		for (Note& note : g_notes)
		{
			note.pressed = -10000;
			note.started = false;
			note.verdict.clear();
			note.color = 0;
		}
	}

	// Where the route's press for a step falls inside a situation of that step.
	int Target(size_t step, const Situation& s)
	{
		return s.at + g_notes[step].press - g_notes[step - 1].result;
	}

	bool Viable(size_t step, const Press& p)
	{
		if (step + 1 == g_notes.size() || p.next == -2) return true;
		return p.next >= 0 && g_steps[step + 1][p.next].viable;
	}

	// Last step first: which situations can still finish, and how wide each later window is.
	void Solve()
	{
		for (size_t i = g_steps.size(); i-- > 1;)
			for (Situation& s : g_steps[i])
			{
				int working = 0;
				s.best = -1;
				for (size_t n = 0; n < s.presses.size(); ++n)
				{
					if (!Viable(i, s.presses[n])) continue;
					++working;
					if (s.best < 0 || std::abs(s.presses[n].press - Target(i, s)) < std::abs(s.presses[s.best].press - Target(i, s)))
						s.best = static_cast<int>(n);
				}
				s.viable = working > 0;
				s.sizes.assign(1, working);
				if (s.best >= 0 && i + 1 < g_steps.size() && s.presses[s.best].next >= 0)
				{
					const Situation& child = g_steps[i + 1][s.presses[s.best].next];
					s.sizes.insert(s.sizes.end(), child.sizes.begin(), child.sizes.end());
				}
			}
	}

	// The route's own path: each step's result, and the window sizes to compare against.
	std::vector<std::vector<int>> g_routeSizes;
	void FollowRoute()
	{
		g_routeSizes.assign(g_notes.size(), {});
		int n = 0;
		for (size_t i = 1; i < g_notes.size() && n >= 0 && n < static_cast<int>(g_steps[i].size()); ++i)
		{
			const Situation& s = g_steps[i][n];
			g_routeSizes[i] = s.sizes;
			n = -1;
			for (const Press& p : s.presses)
				if (p.press == g_notes[i].press)
				{
					g_notes[i].result = p.result;
					n = p.next;
				}
		}
	}

	// Green: as the route. Dark green: shifted, nothing later gets tighter. Yellow: a later
	// window gets smaller. Red: the combo cannot be finished any more.
	ImU32 Grade(size_t step, const Press& p)
	{
		if (!Viable(step, p)) return kRed;
		if (step + 1 < g_notes.size() && p.next >= 0)
		{
			const std::vector<int>& mine = g_steps[step + 1][p.next].sizes;
			const std::vector<int>& route = g_routeSizes[step + 1];
			for (size_t k = 0; k < mine.size() && k < route.size(); ++k)
				if (mine[k] < route[k]) return kYellow;
		}
		return p.result == g_notes[step].result ? kGreen : kDarkGreen;
	}

	// chart.txt, written by the combo hunt.
	bool Load()
	{
		g_notes.clear();
		g_steps.clear();
		std::ifstream in(GamePathW(L"BBCF_IM\\ComboHunt\\chart.txt"));
		std::string line;
		int firstResult = -1;
		if (std::getline(in, line) && line.compare(0, 6, "chart2") == 0)
			while (std::getline(in, line))
			{
				std::istringstream fields(line);
				std::vector<std::string> f;
				for (std::string part; std::getline(fields, part, '|');) f.push_back(part);
				if (f.size() >= 7 && f[0] == "step")
				{
					Note note;
					note.label = f[2];
					note.buttons = std::atoi(f[3].c_str());
					note.kind = f[4].empty() ? 'A' : f[4][0];
					note.press = std::atoi(f[5].c_str());
					note.lead = std::atoi(f[6].c_str());
					if (f.size() > 7) note.move = f[7];
					g_notes.push_back(note);
				}
				else if (f.size() >= 2 && f[0] == "first") firstResult = std::atoi(f[1].c_str());
				else if (f.size() >= 4 && f[0] == "state")
				{
					g_steps.resize(g_notes.size());
					const size_t step = std::atoi(f[1].c_str());
					if (step >= g_steps.size()) continue;
					Situation s;
					s.at = std::atoi(f[3].c_str());
					std::istringstream list(f.size() > 4 ? f[4] : std::string());
					for (std::string entry; std::getline(list, entry, ',');)
					{
						Press p;
						if (std::sscanf(entry.c_str(), "%d:%d:%d", &p.press, &p.result, &p.next) == 3) s.presses.push_back(p);
					}
					g_steps[step].push_back(s);
				}
			}
		g_steps.resize(g_notes.size());
		for (size_t i = 0; i + 1 < g_steps.size(); ++i)
			for (Situation& s : g_steps[i + 1])
				for (Press& p : s.presses)
					if (i + 2 >= g_steps.size() || p.next >= static_cast<int>(g_steps[i + 2].size())) p.next = i + 2 >= g_steps.size() ? -1 : -2;
		if (!g_notes.empty()) g_notes[0].result = firstResult;
		// Results of later steps follow from the route's presses, one step after another.
		for (int pass = 0; pass < 2; ++pass)
		{
			Solve();
			FollowRoute();
		}
		Restart();
		g_last.clear();
		g_message = g_notes.empty() ? "No chart yet: run the combo hunt until it finds a route." : "";
		return !g_notes.empty();
	}

	void Say(Note& note, ImU32 color, const std::string& extra = std::string())
	{
		std::string text;
		if (note.pressed > -10000)
		{
			const int offset = note.pressed - (note.press + g_shift);
			text = (offset > 0 ? "+" : "") + std::to_string(offset);
		}
		if (!extra.empty()) text += (text.empty() ? "" : " ") + extra;
		note.verdict = text;
		note.color = color;
		g_last = note.label + "  " + text;
		g_lastColor = color;
	}

	void Stop(unsigned frame)
	{
		g_over = true;
		g_overAt = static_cast<int>(frame - g_start);
	}

	// The move of the next note came out and, for an attack, hit: colour it and move the chart.
	void Resolve(unsigned frame, int result)
	{
		Note& note = g_notes[g_next];
		if (g_next == 0)
		{
			// The chart's clock is set by where the first move connects.
			if (note.result >= 0)
			{
				const int adjust = note.result - result;
				g_start -= adjust;
				for (Note& n : g_notes)
					if (n.pressed > -10000) n.pressed += adjust;
			}
			Say(note, kGreen);
			note.pressed = note.press;
			note.verdict = "0";
			g_situation = 0;
			g_shift = 0;
			++g_next;
			return;
		}
		if (g_situation < 0 || g_situation >= static_cast<int>(g_steps[g_next].size()))
		{
			Say(note, kRed, "not mapped");
			Stop(frame);
			return;
		}
		const Situation& s = g_steps[g_next][g_situation];
		// The press leading to this result; frames are allowed to differ by one.
		const Press* found = nullptr;
		for (int slack = 0; slack <= 1 && !found; ++slack)
			for (const Press& p : s.presses)
				if (std::abs(p.result - result) <= slack
					&& (!found || std::abs(p.press - note.pressed) < std::abs(found->press - note.pressed)))
					found = &p;
		if (!found)
		{
			Say(note, kRed, "off the chart");
			Stop(frame);
			return;
		}
		Say(note, Grade(g_next, *found));
		++g_next;
		if (g_next >= g_notes.size()) Stop(frame);
		else if (found->next >= 0)
		{
			g_situation = found->next;
			g_shift = g_steps[g_next][g_situation].at - g_notes[g_next - 1].result;
		}
		else
		{
			Say(note, found->next == -2 ? kYellow : kRed, found->next == -2 ? "(not mapped further)" : "");
			Stop(frame);
		}
	}

	bool Movement(const std::string& action)
	{
		for (const char* word : { "Jump", "Dash", "Walk", "Landing", "StiffLoop", "_NEUTRAL", "Stand", "Crouch" })
			if (action.find(word) != std::string::npos) return true;
		return false;
	}

	// Watches what the character does and matches it against the next note.
	void Watch(unsigned frame, const std::string& action, int hits, bool stunned)
	{
		const bool changed = action != g_action;
		const bool newHit = hits > g_hits || (stunned && !g_stunned);
		const bool dropped = g_stunned && !stunned;
		g_action = action;
		g_hits = hits;
		g_stunned = stunned;
		if (g_over || g_next >= g_notes.size()) return;

		Note& note = g_notes[g_next];
		if (changed && action == note.move)
		{
			note.started = true;
			if (note.kind != 'A') { Resolve(frame, g_clock + 1); return; }
		}
		else if (changed && !note.started && action.find("_NEUTRAL") == std::string::npos)
		{
			bool earlier = false;
			for (size_t i = 0; i < g_next; ++i) earlier = earlier || g_notes[i].move == action;
			// An attack where another was expected, or in place of a jump.
			const bool wrong = !earlier && !Movement(action);
			if (wrong && g_next > 0)
			{
				// A button that cancelled before the jump belongs to the note after it.
				const bool after = note.kind == 'J' && g_next + 1 < g_notes.size() && g_notes[g_next + 1].pressed > -10000;
				Say(g_notes[after ? g_next + 1 : g_next], kRed, "got " + action);
				Stop(frame);
				return;
			}
		}
		if (note.kind == 'A' && note.started && newHit) { Resolve(frame, g_clock + 1); return; }
		const bool attackInFlight = note.kind == 'A' && note.started;
		if (g_next > 0 && dropped && !attackInFlight)
		{
			Say(note, kRed, "combo dropped");
			Stop(frame);
		}
		else if (!stunned && g_clock > note.press + g_shift + kGiveUp
			&& !(attackInFlight && g_clock < note.press + g_shift + 3 * kGiveUp))
		{
			Say(note, kRed, note.started ? "missed" : "did not come out");
			Stop(frame);
		}
	}

	// Gives this frame's press to the next note that is waiting for one.
	void TakePress(uint16_t raw)
	{
		const int direction = raw & 0x0F, before = g_previous & 0x0F;
		const uint16_t buttons = static_cast<uint16_t>(raw & ~g_previous & 0x3F0);
		const bool jump = direction >= 7 && before < 7;
		// The dash button, or a tap forward.
		const bool dash = (buttons & kSpecial) || (direction == 6 && before != 6);
		while (g_nextPress < g_notes.size())
		{
			Note& note = g_notes[g_nextPress];
			// Its outcome has been seen without a press being matched: skip it.
			if (g_nextPress < g_next) { ++g_nextPress; continue; }
			const int wanted = (note.buttons & ~kSpecial) ? (note.buttons & ~kSpecial) : note.buttons;
			const bool match = note.kind == 'J' ? jump : note.kind == 'D' ? dash : (buttons & wanted) != 0;
			if (match)
			{
				note.pressed = g_clock;
				++g_nextPress;
			}
			return;
		}
	}
}

void ComboRhythm::OnGameFrame()
{
	if (!g_on || !g_gameVals.pFrameCount || g_notes.empty()) return;
	const unsigned frame = *g_gameVals.pFrameCount;
	if (frame == g_lastFrame) return;
	g_lastFrame = frame;

	CharData* p1 = g_interfaces.player1.GetData();
	CharData* p2 = g_interfaces.player2.GetData();
	if (!p1 || !p2) return;
	const std::string action(p1->currentAction, strnlen(p1->currentAction, sizeof(p1->currentAction)));
	const std::string defenderAction(p2->currentAction, strnlen(p2->currentAction, sizeof(p2->currentAction)));
	// Freeze remains a lockout even after the hitstun counter reaches zero. Observe its exit
	// directly instead of estimating remaining frames from the hitstun value.
	const bool stunned = p2->hitstun > 0 || defenderAction == "CmnActFreeze";

	g_raw = GetLastObservedBattleInputPacked(0);
	if (g_over)
	{
		// Finished: a few seconds, then ready again.
		if (static_cast<int>(frame - g_start) > g_overAt + 240) Restart();
	}
	else if (!g_started)
	{
		const Note& first = g_notes.front();
		const uint16_t buttons = static_cast<uint16_t>(g_raw & ~g_previous & 0x3F0);
		if (buttons & first.buttons)
		{
			g_started = true;
			g_start = frame - first.press;
			g_clock = first.press;
			g_action = action;
			g_hits = p2->hitCount;
			g_stunned = stunned;
			TakePress(g_raw);
		}
	}
	else
	{
		g_clock = static_cast<int>(frame - g_start);
		TakePress(g_raw);
		Watch(frame, action, p2->hitCount, stunned);
	}
	g_previous = g_raw;
}

void ComboRhythm::DrawButton()
{
	if (ImGui::Button(g_on ? "Close rhythm practice" : "Rhythm practice (leaves TAS mode)"))
	{
		g_on = !g_on && Load();
		g_startRequest = g_on;
	}
	if (!g_message.empty()) ImGui::TextWrapped("%s", g_message.c_str());
}

bool ComboRhythm::TakeStartRequest()
{
	const bool requested = g_startRequest;
	g_startRequest = false;
	return requested;
}

void ComboRhythm::DrawWindow()
{
	if (!g_on) return;

	ImGui::SetNextWindowSize(ImVec2(420.0f, 540.0f), ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Combo rhythm", &g_on))
	{
		ImGui::Text("Press the first move to start. Buttons now: 0x%03X", g_raw);
		if (ImGui::Button("Restart")) Restart();
		ImGui::SameLine();
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(g_lastColor ? g_lastColor : kWhite), "%s", g_last.c_str());

		const float laneWidth = 54.0f, height = 400.0f, pixelsPerFrame = 4.0f;
		const ImVec2 top = ImGui::GetCursorScreenPos();
		const float line = top.y + height - 60.0f;
		ImDrawList* draw = ImGui::GetWindowDrawList();
		for (int lane = 0; lane < kLanes; ++lane)
		{
			const float x = top.x + lane * laneWidth;
			draw->AddRectFilled(ImVec2(x, top.y), ImVec2(x + laneWidth - 2.0f, top.y + height), IM_COL32(20, 20, 30, 220));
			draw->AddText(ImVec2(x + 8.0f, line + 24.0f), IM_COL32_WHITE, kLaneName[lane]);
		}
		draw->AddLine(ImVec2(top.x, line), ImVec2(top.x + kLanes * laneWidth, line), IM_COL32_WHITE, 2.0f);
		draw->PushClipRect(top, ImVec2(top.x + kLanes * laneWidth, top.y + height), true);

		auto height_of = [&](int frame) { return line - (frame - g_clock) * pixelsPerFrame; };
		// The situation each coming note is expected to start from.
		int situation = g_situation, shift = g_shift;
		for (size_t i = 0; i < g_notes.size(); ++i)
		{
			const Note& note = g_notes[i];
			const bool coming = i >= g_next;
			const int press = coming ? note.press + shift : (note.pressed > -10000 ? note.pressed : note.press);
			const float y = height_of(press);
			const Situation* s = nullptr;
			if (coming && i > 0 && situation >= 0 && situation < static_cast<int>(g_steps[i].size()))
				s = &g_steps[i][situation];

			auto draw_note = [&](int lane)
			{
				const float x = top.x + lane * laneWidth;
				if (s)
					for (const Press& p : s->presses)
						draw->AddRectFilled(ImVec2(x + 14.0f, height_of(p.press) - 2.0f), ImVec2(x + laneWidth - 16.0f, height_of(p.press) + 2.0f),
							(Grade(i, p) & 0x00FFFFFF) | 0x80000000);
				// A thin tail: about where a motion input starts.
				size_t digits = 0;
				for (const char c : note.label) digits += c >= '1' && c <= '9';
				if (note.kind == 'A' && digits >= 3)
					draw->AddLine(ImVec2(x + laneWidth / 2.0f, y + 6.0f), ImVec2(x + laneWidth / 2.0f, y + 6.0f + 8.0f * pixelsPerFrame),
						IM_COL32(200, 200, 220, 150), 2.0f);
				draw->AddRectFilled(ImVec2(x + 3.0f, y - 6.0f), ImVec2(x + laneWidth - 5.0f, y + 6.0f), note.color ? note.color : kWhite);
				draw->AddText(ImVec2(x + 4.0f, y - 22.0f), IM_COL32_WHITE, note.label.c_str());
				if (!note.verdict.empty())
					draw->AddText(ImVec2(x + 4.0f, y + 7.0f), note.color, note.verdict.c_str());
			};
			if (note.kind != 'A' || !note.buttons) draw_note(kLanes - 1);
			else
				for (int lane = 0; lane < kLanes - 1; ++lane)
					if (note.buttons & kLaneBit[lane]) draw_note(lane);
			if (note.lead > 0)
			{
				const float x = top.x + (kLanes - 1) * laneWidth;
				const float dashY = height_of(note.press + shift - note.lead);
				draw->AddRectFilled(ImVec2(x + 3.0f, dashY - 3.0f), ImVec2(x + laneWidth - 5.0f, dashY + 3.0f), IM_COL32(90, 150, 255, 255));
				draw->AddText(ImVec2(x + 4.0f, dashY - 18.0f), IM_COL32_WHITE, "Dash");
			}

			if (!coming || i == 0) continue;
			// Follow the best press to the next note.
			const Press* best = s && s->best >= 0 ? &s->presses[s->best] : nullptr;
			if (best && best->next >= 0 && i + 1 < g_notes.size())
			{
				situation = best->next;
				shift = g_steps[i + 1][situation].at - note.result;
			}
			else situation = -1;
		}
		draw->PopClipRect();
		ImGui::Dummy(ImVec2(kLanes * laneWidth, height));
	}
	ImGui::End();
}
