#include "ComboRhythm.h"

#include "Core/interfaces.h"
#include "Core/utils.h"
#include "Hooks/hooks_battle_input.h"

#include <imgui.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace
{
	constexpr int kLanes = 6;
	const char* const kLaneName[kLanes] = { "A", "B", "C", "D", "AP", "SP" };
	// Bits of the packed battle input. SP (0x200) is a guess: the raw value is shown to check it.
	const int kLaneBit[kLanes] = { 16, 32, 64, 128, 256, 512 };

	struct Note
	{
		std::string input;
		int buttons = 0;
		int press = 0;              // frame of the press in the route the hunt found
		int hit = -1;
		std::map<int, int> ok;      // press frame that worked -> its hit frame
		std::string verdict;
		ImU32 color = 0;
	};

	std::vector<Note> g_notes;
	size_t g_next = 0;
	int g_clock = 0;
	unsigned g_start = 0;           // game frame matching clock 0
	unsigned g_lastFrame = 0;
	bool g_on = false;
	bool g_started = false;
	uint16_t g_previous = 0;
	uint16_t g_raw = 0;
	std::string g_message;
	bool g_startRequest = false;

	const ImU32 kGreen = IM_COL32(60, 210, 90, 255);
	const ImU32 kYellow = IM_COL32(235, 200, 50, 255);
	const ImU32 kRed = IM_COL32(225, 70, 70, 255);

	void Restart()
	{
		g_next = 0;
		g_started = false;
		g_clock = g_notes.empty() ? 0 : g_notes.front().press;
		for (Note& note : g_notes) { note.verdict.clear(); note.color = 0; }
	}

	// chart.txt: input|buttons|route press|route hit|press:hit,press:hit,
	bool Load()
	{
		g_notes.clear();
		std::ifstream in(GamePathW(L"BBCF_IM\\ComboHunt\\chart.txt"));
		std::string line;
		while (std::getline(in, line))
		{
			std::istringstream fields(line);
			Note note;
			std::string buttons, press, hit, window;
			std::getline(fields, note.input, '|');
			std::getline(fields, buttons, '|');
			std::getline(fields, press, '|');
			std::getline(fields, hit, '|');
			if (hit.empty()) continue;
			note.buttons = std::atoi(buttons.c_str());
			note.press = std::atoi(press.c_str());
			note.hit = std::atoi(hit.c_str());
			while (std::getline(fields, window, ','))
			{
				const size_t colon = window.find(':');
				if (colon != std::string::npos)
					note.ok[std::atoi(window.c_str())] = std::atoi(window.c_str() + colon + 1);
			}
			g_notes.push_back(note);
		}
		Restart();
		g_message = g_notes.empty() ? "No chart yet: run the combo hunt until it finds a route." : "";
		return !g_notes.empty();
	}

	void Judge(Note& note, int clock)
	{
		const int offset = clock - note.press;
		const auto found = note.ok.find(clock);
		const bool first = g_next == 0;
		if (!first && found == note.ok.end()) note.color = kRed;
		// Works, but hits on another frame than in the route: what follows may move.
		else if (!first && found->second != note.hit) note.color = kYellow;
		else note.color = kGreen;
		note.verdict = (offset > 0 ? "+" : "") + std::to_string(offset);
		++g_next;
	}
}

void ComboRhythm::OnGameFrame()
{
	if (!g_on || !g_gameVals.pFrameCount) return;
	const unsigned frame = *g_gameVals.pFrameCount;
	if (frame == g_lastFrame) return;
	g_lastFrame = frame;

	g_raw = GetLastObservedBattleInputPacked(0);
	const uint16_t pressed = static_cast<uint16_t>(g_raw & ~g_previous & 0x3F0);
	g_previous = g_raw;
	if (g_next >= g_notes.size())
	{
		// Finished: a few seconds, then ready again.
		if (g_started && static_cast<int>(frame - g_start) > g_clock + 240) Restart();
		return;
	}

	Note& note = g_notes[g_next];
	if (!g_started)
	{
		if (note.buttons && (pressed & note.buttons))
		{
			g_started = true;
			g_start = frame - note.press;
			g_clock = note.press;
			Judge(note, g_clock);
		}
		return;
	}

	g_clock = static_cast<int>(frame - g_start);
	// A movement such as a dash has no button: it only shows as a marker.
	if (!note.buttons)
	{
		if (g_clock >= note.press) ++g_next;
		return;
	}
	if (pressed & note.buttons)
	{
		Judge(note, g_clock);
		return;
	}
	const int last = note.ok.empty() ? note.press : note.ok.rbegin()->first;
	if (g_clock > last + 15)
	{
		note.verdict = "missed";
		note.color = kRed;
		++g_next;
	}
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

	ImGui::SetNextWindowSize(ImVec2(360.0f, 520.0f), ImGuiCond_FirstUseEver);
	if (ImGui::Begin("Combo rhythm", &g_on))
	{
		ImGui::Text("Press the first move to start. Buttons now: 0x%03X", g_raw);
		if (ImGui::Button("Restart")) Restart();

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
		for (const Note& note : g_notes)
		{
			const float y = height_of(note.press);
			if (!note.buttons)
			{
				draw->AddLine(ImVec2(top.x, y), ImVec2(top.x + kLanes * laneWidth, y), IM_COL32(90, 150, 255, 255), 2.0f);
				draw->AddText(ImVec2(top.x + 2.0f, y - 16.0f), IM_COL32_WHITE, note.input.c_str());
				continue;
			}
			for (int lane = 0; lane < kLanes; ++lane)
			{
				if (!(note.buttons & kLaneBit[lane])) continue;
				const float x = top.x + lane * laneWidth;
				// The frames that work, then the note itself on the route's frame.
				for (const auto& w : note.ok)
					draw->AddRectFilled(ImVec2(x + 14.0f, height_of(w.first) - 2.0f), ImVec2(x + laneWidth - 16.0f, height_of(w.first) + 2.0f),
						w.second == note.hit ? IM_COL32(60, 210, 90, 110) : IM_COL32(235, 200, 50, 110));
				draw->AddRectFilled(ImVec2(x + 3.0f, y - 6.0f), ImVec2(x + laneWidth - 5.0f, y + 6.0f),
					note.color ? note.color : IM_COL32(230, 230, 240, 255));
				draw->AddText(ImVec2(x + 4.0f, y - 22.0f), IM_COL32_WHITE, note.input.c_str());
				if (!note.verdict.empty())
					draw->AddText(ImVec2(x + 4.0f, line + 42.0f), note.color, note.verdict.c_str());
			}
		}
		draw->PopClipRect();
		ImGui::Dummy(ImVec2(kLanes * laneWidth, height));
	}
	ImGui::End();
}
