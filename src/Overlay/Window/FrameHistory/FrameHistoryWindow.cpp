#include "FrameHistoryWindow.h"
#include "Overlay/Window/FrameAdvantage/FrameAdvantage.h"
#include "Game/gamestates.h"

#include "Core/interfaces.h"
#include "Core/Localization.h"
#include "Core/Settings.h"
#include "Game/gamestates.h"
#include "imgui_internal.h"
#include "Core/utils.h"
#include "Game/Playbacks/DummyActionManager.h"
#include "Game/Playbacks/UnlimitedPlaybackManager.h"
#include "Game/TrainingSide.h"
#include "Overlay/Window/FrameAdvantage/FrameAdvantage.h"

#include <array>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdio>

#define FH_MAX(a,b) (((a) > (b)) ? (a) : (b))
#define FH_MIN(a,b) (((a) > (b)) ? (b) : (a))


static void DrawBox(ImDrawList* dl, ImVec2 pos, float w, float h, ImColor col) {
	dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), (ImU32)col);
}

// How long the current run of one state is, as a number on the run's newest square (UNI2 style):
// 5 green squares end in a 5, the 4 red squares after them end in a 4, and so on. Idle (black)
// squares are not counted. The 0x40 "no fixed length" flag and the hard-landing flag do not
// split a run, they only change the shade.
static FrameKind RunKind(FrameKind kind) {
	return kind & ~(static_cast<FrameKind>(0x40) | FrameKind::HardLanding);
}

// For each column of `queue` (oldest first), the number to print on it, or 0 for none.
static std::vector<int> RunNumbers(const StatePairQueue& queue, int player) {
	const size_t n = queue.size();
	std::vector<int> run(n, 0), out(n, 0);
	std::vector<size_t> real;
	for (size_t i = 0; i < n; ++i)
		if (!queue[i][player].isFlash) real.push_back(i);
	for (size_t j = 0; j < real.size(); ++j) {
		const size_t i = real[j];
		const FrameKind k = RunKind(queue[i][player].kind);
		if (k == FrameKind::Idle) continue;
		run[i] = (j > 0 && RunKind(queue[real[j - 1]][player].kind) == k) ? run[real[j - 1]] + 1 : 1;
	}
	for (size_t j = 0; j < real.size(); ++j) {
		const size_t i = real[j];
		if (run[i] == 0) continue;
		const bool last = (j + 1 == real.size()) || RunKind(queue[real[j + 1]][player].kind) != RunKind(queue[i][player].kind);
		if (last) out[i] = run[i];
	}
	return out;
}

// "Startup 9F / Current 4F / Total 53F / Advantage +1F  CmnActStand", the numbers the UNI2
// meter shows. A move is a string of attack frames (startup, active, recovery, specials) with
// no idle or stun frame in between, so 5B into 5C is one move and the count stops at the
// first gap. All three numbers are live from the first frame of the string:
//   Startup = the latest attack's; counts up while it is in startup, stops at its first active frame.
//   Current = the player's animation frame now (actionTime), "--" once the animation is over.
//   Total   = frames in the string so far; never lower than Current. It stays after the string
//             ends and only starts over when a new string begins.
struct LastMove {
	bool valid = false;   // a finished (or running) string that had an active frame
	int startup = 0;
	int total = 0;
};
static LastMove s_lastMove[2];   // the last string that had an active frame
static LastMove s_liveMove[2];   // the string running now (may still turn out not to attack)
static bool s_stringRunning[2] = { false, false };
static int s_currentFrame[2] = { -1, -1 };

static bool IsAttackFrame(FrameKind kind) {
	const FrameKind k = RunKind(kind);
	return static_cast<int>(k & (FrameKind::Offense | FrameKind::Special)) != 0 &&
	       static_cast<int>(k & FrameKind::Defense) == 0;
}

// Reads the string that ends at the newest column of `player`. While it runs, the numbers are
// live; when it ends the last string that had an active frame keeps the display.
static void UpdateMove(const StatePairQueue& queue, int player) {
	std::vector<const PlayerFrameState*> frames;
	for (const StatePair& column : queue)
		if (!column[player].isFlash)
			frames.push_back(&column[player]);
	const int n = static_cast<int>(frames.size());
	s_currentFrame[player] = -1;
	if (n > 0 && IsAttackFrame(frames[n - 1]->kind)) {
		int begin = n - 1;
		while (begin > 0 && IsAttackFrame(frames[begin - 1]->kind)) --begin;
		const int len = n - begin;
		// Startup is the latest attack's: a new state that opens with startup, after the one
		// before it already went active, starts the count again (5B cancelled into a super).
		int moveBegin = begin;
		int activeAt = -1;
		int earlierStartup = 0; // of the attack before, if any
		for (int i = begin; i < n; ++i) {
			if (activeAt > 0 && frames[i]->is_new &&
			    static_cast<int>(RunKind(frames[i]->kind) & FrameKind::Startup) != 0) {
				earlierStartup = activeAt;
				moveBegin = i;
				activeAt = -1;
			}
			if (activeAt < 0 && static_cast<int>(RunKind(frames[i]->kind) & FrameKind::Active) != 0)
				activeAt = i - moveBegin + 1;
		}
		const int current = frames[n - 1]->actionTime;
		s_currentFrame[player] = current >= 0 ? current : -1;
		LastMove& live = s_liveMove[player];
		live.valid = true;
		live.startup = activeAt > 0 ? activeAt : n - moveBegin; // counts up until the first active frame
		live.total = (std::max)(len, s_currentFrame[player]); // Current never passes Total
		s_stringRunning[player] = true;
		if (activeAt > 0)
			s_lastMove[player] = live;
		else if (earlierStartup > 0) {
			// Not (yet) an attack: if the string ends here, the attack before it stays shown.
			s_lastMove[player] = live;
			s_lastMove[player].startup = earlierStartup;
		}
		return;
	}
	// not attacking now: Current is "--"; Total / Startup stay as they were
	s_stringRunning[player] = false;
}

static void DrawFrameDataLine(ImDrawList* dl, ImVec2 pos, int player, int advantage) {
	// The running string is shown while it runs; once it is over, the last string that had an
	// active frame stays.
	const LastMove& lm = s_stringRunning[player] ? s_liveMove[player] : s_lastMove[player];
	char startupText[16] = "--", totalText[16] = "--", currentText[16] = "--";
	if (lm.valid) {
		snprintf(startupText, sizeof(startupText), "%dF", lm.startup);
		snprintf(totalText, sizeof(totalText), "%dF", lm.total);
	}
	if (s_currentFrame[player] >= 0)
		snprintf(currentText, sizeof(currentText), "%dF", s_currentFrame[player]);
	char left[96];
	snprintf(left, sizeof(left), "Startup %s / Current %s / Total %s / Advantage ", startupText, currentText, totalText);
	char adv[16];
	snprintf(adv, sizeof(adv), "%+dF", advantage);
	const ImU32 advColor = advantage > 0 ? IM_COL32(110, 230, 120, 255)
	                     : advantage < 0 ? IM_COL32(255, 110, 100, 255)
	                     :                 IM_COL32(255, 255, 255, 255);
	dl->AddText(ImVec2(pos.x + 1.f, pos.y + 1.f), IM_COL32(0, 0, 0, 255), left);
	dl->AddText(pos, IM_COL32(255, 255, 255, 255), left);
	const float used = ImGui::CalcTextSize(left).x;
	dl->AddText(ImVec2(pos.x + used + 1.f, pos.y + 1.f), IM_COL32(0, 0, 0, 255), adv);
	dl->AddText(ImVec2(pos.x + used, pos.y), advColor, adv);

	// The name of the animation the player is in, about ten digits to the right of the number
	// so the two are easy to tell apart.
	// The game only sets the character data pointer up once the match has initialised, and this
	// window already draws during the first frames of a match. GetData() on a pointer that is not
	// set yet crashed the game (read at address 0), so ask first and skip the name until it is.
	Player& shownPlayer = player == 0 ? g_interfaces.player1 : g_interfaces.player2;
	CharData* data = shownPlayer.IsCharDataNullPtr() ? nullptr : shownPlayer.GetData();
	if (data && data->currentAction[0]) {
		// Fixed column: just past the widest the numbers normally get, so it does not move
		// when they change width.
		const float column = ImGui::CalcTextSize("Startup 999F / Current 999F / Total 999F / Advantage +999F00").x;
		const float x = pos.x + (std::max)(column, used + ImGui::CalcTextSize(adv).x + ImGui::CalcTextSize("0").x);
		dl->AddText(ImVec2(x + 1.f, pos.y + 1.f), IM_COL32(0, 0, 0, 255), data->currentAction);
		dl->AddText(ImVec2(x, pos.y), IM_COL32(210, 210, 210, 255), data->currentAction);
	}
}

// Length of the player's newest stun run in the history bar (blockstun or hitstun), 0 if the
// bar holds none. `blocked` says which kind it was; `startIndex` is the queue index of its
// first column. UNI2 shows the same figure as "blockstun 22".
static int LastStunRun(const StatePairQueue& queue, int player, bool& blocked, int& startIndex) {
	blocked = false;
	startIndex = -1;
	int i = static_cast<int>(queue.size()) - 1;
	while (i >= 0 && (queue[i][player].isFlash || static_cast<int>(queue[i][player].kind & FrameKind::Defense) == 0)) --i;
	if (i < 0) return 0;
	blocked = static_cast<int>(queue[i][player].kind & FrameKind::Blockstun) != 0;
	int len = 0;
	startIndex = i;
	while (i >= 0) {
		if (queue[i][player].isFlash) { --i; continue; }
		const FrameKind k = queue[i][player].kind;
		if (static_cast<int>(k & FrameKind::Defense) == 0) break;
		if ((static_cast<int>(k & FrameKind::Blockstun) != 0) != blocked) break;
		++len;
		startIndex = i;
		--i;
	}
	return len;
}

// "flash 19  hitstop 11  blockstun 22  gap 8  damage 1734  chip 1012". The order is fixed
// (FrameDataStats::Slot); a figure that is not showing is skipped and the rest move over.
// Each stays on screen for 5 seconds after it last changed. damage is what this player dealt;
// the others are what this player went through.
static void DrawStatsLine(ImDrawList* dl, ImVec2 pos, int player, const FrameDataStats& stats) {
	char text[200];
	int at = 0;
	for (int slot = 0; slot < FrameDataStats::Slot_Count; ++slot) {
		int value = 0;
		bool blocked = false;
		if (!stats.Visible(player, static_cast<FrameDataStats::Slot>(slot), value, &blocked))
			continue;
		// Hitstop and blockstun / hitstun are not listed in the stats row. To bring them back, delete
		// the next line.
		if (slot == FrameDataStats::Slot_Hitstop || slot == FrameDataStats::Slot_Stun) continue;
		const char* label = "";
		switch (slot) {
		case FrameDataStats::Slot_Flash:   label = "flash"; break;
		case FrameDataStats::Slot_Hitstop: label = "hitstop"; break;
		case FrameDataStats::Slot_Stun:    label = blocked ? "blockstun" : "hitstun"; break;
		case FrameDataStats::Slot_Gap:     label = "gap"; break;
		case FrameDataStats::Slot_Damage:  label = "damage"; break;
		case FrameDataStats::Slot_Chip:    label = "chip"; break;
		}
		if (at >= static_cast<int>(sizeof(text)) - 1) break;
		at += snprintf(text + at, sizeof(text) - at, "%s%s %d", at > 0 ? "  " : "", label, value);
	}
	if (at == 0) return;
	text[sizeof(text) - 1] = 0;
	dl->AddText(ImVec2(pos.x + 1.f, pos.y + 1.f), IM_COL32(0, 0, 0, 255), text);
	dl->AddText(pos, IM_COL32(255, 255, 255, 255), text);
}

// The run length, right-aligned on the run's newest square (so it always stays on squares of the
// same run, since a two-digit run is at least ten squares long), bold: white with a black outline.
static void DrawRunNumber(ImDrawList* dl, ImVec2 pos, float w, float h, int number) {
	if (number <= 0) return;
	char text[12];
	snprintf(text, sizeof(text), "%d", number);
	// The text follows the Box width and Box height sliders; 12 x 20 is the normal font size.
	ImFont* font = ImGui::GetFont();
	const float scale = (std::min)(w / 12.f, h / 20.f);
	const float size = (std::max)(4.f, ImGui::GetFontSize() * scale);
	const ImVec2 sz = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
	const ImVec2 tp(pos.x + w - sz.x + 1.f, pos.y + (h - sz.y) * 0.5f);
	const float edge = (std::max)(1.f, scale);
	for (int dx = -1; dx <= 1; ++dx)
		for (int dy = -1; dy <= 1; ++dy)
			if (dx || dy)
				dl->AddText(font, size, ImVec2(tp.x + dx * edge, tp.y + dy * edge), IM_COL32(0, 0, 0, 255), text);
	dl->AddText(font, size, tp, IM_COL32(255, 255, 255, 255), text);
	dl->AddText(font, size, ImVec2(tp.x + 0.6f * edge, tp.y), IM_COL32(255, 255, 255, 255), text); // a touch bolder
}

// How many frames the bar remembers. Only about as many as fit in the window are drawn; the rest
// can be reached with Shift+mouse wheel. (The Xrd mod keeps 200 as well.)
static const int kStoredFrames = 200;

// Hatch pattern for the colorblind option, drawn over a square in a darker line. One pattern per
// kind, same order of checks as kindToString: blockstun vertical lines, hitstun a cross, active
// diagonal lines, recovery horizontal lines, special dots. Startup and idle stay plain.
static void DrawHatch(ImDrawList* dl, ImVec2 pos, float w, float h, FrameKind kind) {
	const ImU32 col = IM_COL32(0, 0, 0, 150);
	const ImVec2 hi(pos.x + w, pos.y + h);
	if (static_cast<int>(kind & FrameKind::Blockstun) != 0) {
		for (int i = 1; i < 3; ++i) { const float x = pos.x + w * i / 3.f; dl->AddLine(ImVec2(x, pos.y), ImVec2(x, hi.y), col, 1.f); }
	} else if (static_cast<int>(kind & FrameKind::Hitstun) != 0) {
		dl->AddLine(pos, hi, col, 1.f);
		dl->AddLine(ImVec2(hi.x, pos.y), ImVec2(pos.x, hi.y), col, 1.f);
	} else if (static_cast<int>(kind & FrameKind::Active) != 0) {
		for (int i = 0; i < 3; ++i) {
			const float o = h * i / 3.f;
			dl->AddLine(ImVec2(pos.x, pos.y + h - o), ImVec2(pos.x + w, pos.y + h - o - w), col, 1.f);
		}
	} else if (static_cast<int>(kind & FrameKind::Startup) != 0) {
		return;
	} else if (static_cast<int>(kind & FrameKind::Recovery) != 0) {
		for (int i = 1; i < 4; ++i) { const float y = pos.y + h * i / 4.f; dl->AddLine(ImVec2(pos.x, y), ImVec2(hi.x, y), col, 1.f); }
	} else if (static_cast<int>(kind & FrameKind::Special) != 0) {
		for (int i = 1; i < 4; ++i)
			dl->AddRectFilled(ImVec2(pos.x + w * 0.5f - 1.f, pos.y + h * i / 4.f - 1.f), ImVec2(pos.x + w * 0.5f + 1.f, pos.y + h * i / 4.f + 1.f), col);
	}
}

static bool IsHovering(ImVec2 pos, float w, float h) {
	return ImGui::IsMouseHoveringRect(pos, ImVec2(pos.x + w, pos.y + h));
}

void FrameHistoryWindow::ResetView() {
	scrollBack = 0;
	selecting = false;
	hasSelection = false;
	lastPushed = 0;
}

bool FrameHistoryWindow::hasWorldTimeMoved() {
	bool res = *g_gameVals.pFrameCount > last_frame;
	last_frame = *g_gameVals.pFrameCount;
	return res;
}

bool FrameHistoryWindow::WantsMouseCursor() const
{
	return m_windowOpen && isFrameHistoryEnabledInCurrentState();
}

void FrameHistoryWindow::Update()
{
	// The trigger markers need the timing model running whether or not anything is armed,
	// which it only does while someone asks.
	UnlimitedPlaybackManager::Instance().SetTimingEventsWanted(m_windowOpen && isFrameHistoryEnabledInCurrentState());

	if (!m_windowOpen || !isFrameHistoryEnabledInCurrentState())
	{
		history.clear();
		stats.Reset();
		ResetView();
		return;
	}

	// Frame advantage and gaps (the old Frame advantage window's numbers), worked out here
	// whether or not that window is open. Safe to run twice a frame: it acts once per game frame.
	if (Settings::settingsIni.frameHistoryShowAdvantage)
		computeFramedataInteractions();

	if (!g_interfaces.player1.IsCharDataNullPtr() &&
		!g_interfaces.player2.IsCharDataNullPtr()) {
		const bool worldMoved = hasWorldTimeMoved();
		// The gap values are refreshed by the Frame Advantage code; ask it to run here too so
		// they exist with that window closed (a second call in the same frame does nothing).
		computeFramedataInteractions();
		stats.Update(g_interfaces.player1.GetData(), g_interfaces.player2.GetData(),
			static_cast<int>(*g_gameVals.pFrameCount), worldMoved,
			playersInteraction.p1GapDisplay, playersInteraction.p2GapDisplay);
		if (worldMoved)
			history.updateHistory(resetting, countEmptyFrames, (std::max)(maxHistoryFrames, kStoredFrames), stats.FlashMask());
	}

	BeforeDraw();

	// Enforce minimum window size: padding + P1 block + padding + P2 block + padding
	// padding = height * 0.5, each player block = 2*height + spacing
	{
		ImGuiStyle& style = ImGui::GetStyle();
		float pad = height * 0.5f;
		float block_h = 2.f * height + spacing;
		// the gap between the bars also holds the selection / scroll text
		float gap_min = FH_MAX(pad, ImGui::GetTextLineHeight() + 2.f);
		float min_inner_h = 2.f * pad + gap_min + 2.f * block_h;
		if (Settings::settingsIni.frameHistoryShowFrameData)
			min_inner_h += 4.f * (ImGui::GetTextLineHeight() + 2.f);
		// label col ~22px, at least 1 frame col, X button ~20px
		float min_inner_w = 22.f + (width + spacing) + 20.f;
		ImGui::SetNextWindowSizeConstraints(
			ImVec2(min_inner_w + style.WindowPadding.x * 2.f, min_inner_h + style.WindowPadding.y * 2.f),
			ImVec2(FLT_MAX, FLT_MAX));
	}

	ImGui::Begin("##FrameHistory", nullptr, m_windowFlags);
	Draw();
	ImGui::End();

	// Close requested via the in-window X button
	if (!m_windowOpen) {
		Settings::settingsIni.frameHistoryEnabled = false;
		Settings::changeSetting("FrameHistoryEnabled", "0");
	}

	AfterDraw();
}

void FrameHistoryWindow::BeforeDraw() {}
void FrameHistoryWindow::AfterDraw() {}

void FrameHistoryWindow::Draw()
{
	ImDrawList* dl = ImGui::GetWindowDrawList();

	// --- Layout constants ---
	const float pad        = height * 0.5f;   // half box height, used as top/bottom/mid padding
	const float block_h    = 2.f * height + spacing;  // one player's two-row block height
	const float label_w    = ImGui::CalcTextSize("P1").x + 8.f;
	const float btn_size   = 12.f;
	const float btn_margin = 4.f;
	const float gap_min    = FH_MAX(pad, ImGui::GetTextLineHeight() + 2.f);
	// Squares sit close together side by side (the Undernight look) so the run numbers read
	// clearly; the Spacing setting still sets the gap between a player's two rows.
	const float colGap     = (std::min)(spacing, 2.f);

	// Available content area
	const ImVec2 content_start = ImGui::GetCursorScreenPos();
	const float avail_w = ImGui::GetContentRegionAvail().x;
	const float avail_h = ImGui::GetContentRegionAvail().y;

	// Advantage and gaps: a narrow column at the right end (two short lines per player, in the
	// player's own two-row block), so the bar never gets taller (Kam 2026-12-15).
	// Gap only appears once "Stagger hits too" is ticked; otherwise the column holds Adv alone
	// and is only as wide as that (Kam 2026-12-18).
	const bool showAdv = Settings::settingsIni.frameHistoryShowAdvantage;
	const bool showGap = showAdv && idleActionToggles.ukemiStaggerHit;
	const float stats_w = !showAdv ? 0.f
		: ImGui::CalcTextSize(showGap ? "Adv -88  Gap 88" : "Adv -88").x + 16.f;

	// Bars area: content minus label column, the advantage column and X button column
	const float bars_w = avail_w - label_w - stats_w - btn_size - btn_margin * 2.f;

	// Update max frames dynamically from window width (used next Update tick)
	{
		int newMax = (int)(bars_w / (width + colGap));
		if (newMax < 1) newMax = 1;
		if (newMax > HISTORY_DEPTH_DEFAULT) newMax = HISTORY_DEPTH_DEFAULT;
		maxHistoryFrames = newMax;
	}

	// Room for the text rows: two above the P1 block (stats, then frame data) and two below
	// the P2 block (frame data, then stats), like the UNI2 meter.
	const bool showFrameData = Settings::settingsIni.frameHistoryShowFrameData;
	const float text_line = ImGui::GetTextLineHeight() + 2.f;
	const float text_h = showFrameData ? 2.f * text_line : 0.f;

	// --- Anchor positions ---
	// P1: top-anchored with half-box padding
	const float p1_y = content_start.y + text_h + pad;
	// P2: bottom-anchored with half-box padding
	float p2_y = content_start.y + avail_h - text_h - pad - block_h;
	// Guard against overlap when window is too small
	p2_y = FH_MAX(p2_y, p1_y + block_h + gap_min);

	const float bars_x = content_start.x + label_w;

	// Divider line extents: slightly beyond P1 top and P2 bottom
	const float div_top    = p1_y - height * 0.25f;
	const float div_bottom = p2_y + block_h + height * 0.25f;

	// --- Reserve content area for ImGui layout ---
	ImGui::Dummy(ImVec2(avail_w, avail_h));

	// --- Draw P1 / P2 labels (vertically centered in their respective blocks) ---
	{
		ImVec2 sz = ImGui::CalcTextSize("P1");
		dl->AddText(ImVec2(content_start.x + (label_w - sz.x) * 0.5f,
		                   p1_y + (block_h - sz.y) * 0.5f),
		            IM_COL32(255, 255, 255, 255), "P1");
	}
	{
		ImVec2 sz = ImGui::CalcTextSize("P2");
		dl->AddText(ImVec2(content_start.x + (label_w - sz.x) * 0.5f,
		                   p2_y + (block_h - sz.y) * 0.5f),
		            IM_COL32(255, 255, 255, 255), "P2");
	}

	// --- Advantage and gaps column ---
	if (showAdv)
	{
		const float sx = content_start.x + avail_w - btn_size - btn_margin * 2.f - stats_w + 6.f;
		const float lh = ImGui::GetTextLineHeight();
		const int adv = playersInteraction.frameAdvantageToDisplay;
		// One line per player, in the middle of its block: "Adv +3" (and "Gap 2" with stagger hits on).
		auto part = [&](float x, float y, const char* tag, const std::string& value, ImU32 col, const char* tip) {
			const float tagW = ImGui::CalcTextSize(tag).x + 4.f;
			const float w = tagW + ImGui::CalcTextSize("-88").x;
			dl->AddText(ImVec2(x, y), IM_COL32(160, 160, 170, 255), tag);
			dl->AddText(ImVec2(x + tagW, y), col, value.c_str());
			if (ImGui::IsMouseHoveringRect(ImVec2(x, y), ImVec2(x + w, y + lh)))
				ImGui::SetTooltip("%s", tip);
			return w;
		};
		const char* advTip = "Adv: frame advantage after the last exchange - how many frames sooner (+) or later (-) this player could act than the other once both were free.";
		const char* gapTip = "Gap: the frames between two blocked or hit moves of the last string (30 at most). Small gaps are frame traps; a gap lets the defender act.";
		for (int pl = 0; pl < 2; ++pl)
		{
			const float by = pl == 0 ? p1_y : p2_y;
			const float y = by + (block_h - lh) * 0.5f;
			const int a = pl == 0 ? adv : -adv;
			const std::string av = a > 0 ? "+" + std::to_string(a) : std::to_string(a);
			const float w = part(sx, y, "Adv", av, a > 0 ? IM_COL32(110, 220, 120, 255) : a < 0 ? IM_COL32(235, 95, 95, 255) : IM_COL32(230, 230, 230, 255), advTip);
			if (!showGap)
				continue;
			const int gap = pl == 0 ? playersInteraction.p1GapDisplay : playersInteraction.p2GapDisplay;
			part(sx + w + 8.f, y, "Gap", gap >= 0 ? std::to_string(gap) : std::string("-"), IM_COL32(230, 230, 230, 255), gapTip);
		}
	}

	// --- Frame counter: the same number as in F1 > Overlays (reset with its Reset button or the
	// reset hotkey). With the text rows on it sits at the top right, in the empty space after the
	// stats row; without them it sits in the gap between the two bars, against the right edge.
	if (g_gameVals.pFrameCount) {
		char counterText[48];
		snprintf(counterText, sizeof(counterText), "Frame Counter: %u", static_cast<unsigned>(*g_gameVals.pFrameCount));
		const ImVec2 sz = ImGui::CalcTextSize(counterText);
		if (showFrameData) {
			const ImVec2 tpos(bars_x + bars_w - sz.x - 2.f, content_start.y + 1.f);
			dl->AddText(ImVec2(tpos.x + 1.f, tpos.y + 1.f), IM_COL32(0, 0, 0, 255), counterText);
			dl->AddText(tpos, IM_COL32(255, 255, 255, 255), counterText);
		} else {
			const float gap_top = p1_y + block_h;
			const float gap_mid = (gap_top + p2_y) * 0.5f;
			const ImVec2 tpos(bars_x + bars_w - sz.x - 2.f, gap_mid - sz.y * 0.5f);
			dl->AddRectFilled(ImVec2(tpos.x - 3.f, tpos.y - 1.f), ImVec2(tpos.x + sz.x + 3.f, tpos.y + sz.y + 1.f),
			                  IM_COL32(0, 0, 0, 170), 2.f);
			dl->AddText(tpos, IM_COL32(255, 255, 255, 255), counterText);
		}
	}

	// --- X (close) button, right-aligned, vertically centered ---
	{
		ImVec2 btn_min = ImVec2(content_start.x + avail_w - btn_margin - btn_size,
		                        content_start.y + (avail_h - btn_size) * 0.5f);
		ImVec2 btn_max = ImVec2(btn_min.x + btn_size, btn_min.y + btn_size);

		bool hovered = ImGui::IsMouseHoveringRect(btn_min, btn_max);
		ImU32 bg_col = hovered ? IM_COL32(180, 50, 50, 220) : IM_COL32(120, 120, 120, 150);
		dl->AddRectFilled(btn_min, btn_max, bg_col, 2.f);

		float xm = 2.5f;
		dl->AddLine(ImVec2(btn_min.x + xm, btn_min.y + xm),
		            ImVec2(btn_max.x - xm, btn_max.y - xm),
		            IM_COL32(255, 255, 255, 255), 1.5f);
		dl->AddLine(ImVec2(btn_max.x - xm, btn_min.y + xm),
		            ImVec2(btn_min.x + xm, btn_max.y - xm),
		            IM_COL32(255, 255, 255, 255), 1.5f);

		if (hovered && ImGui::IsMouseClicked(0)) {
			m_windowOpen = false;
		}
	}

	// --- Frame columns ---
	StatePairQueue& queue = history.read();
	const std::vector<int> runs1 = RunNumbers(queue, 0);
	const std::vector<int> runs2 = RunNumbers(queue, 1);

	if (showFrameData) {
		// The advantage figure is normally refreshed by the Frame Advantage window; ask for it
		// here too so this line works with that window closed (a second call in the same
		// frame does nothing).
		computeFramedataInteractions();
		UpdateMove(queue, 0);
		UpdateMove(queue, 1);
		// The stun run (blockstun / hitstun) is read off the bar; the stats keep it on screen.
		for (int player = 0; player < 2; ++player) {
			bool blocked = false;
			int startIndex = -1;
			const int stun = LastStunRun(queue, player, blocked, startIndex);
			if (stun > 0) {
				const long long runKey = static_cast<long long>(history.TotalPushed()) - static_cast<long long>(queue.size()) + startIndex;
				stats.NoteStun(player, stun, blocked, runKey);
			}
		}
		// frameAdvantageToDisplay is P1's advantage; P2's is its negative.
		const int adv1 = playersInteraction.frameAdvantageToDisplay;
		DrawStatsLine(dl, ImVec2(bars_x, content_start.y + 1.f), 0, stats);
		DrawFrameDataLine(dl, ImVec2(bars_x, content_start.y + text_line + 1.f), 0, adv1);
		DrawFrameDataLine(dl, ImVec2(bars_x, content_start.y + avail_h - 2.f * text_line + 1.f), 1, -adv1);
		DrawStatsLine(dl, ImVec2(bars_x, content_start.y + avail_h - text_line + 1.f), 1, stats);
	}

	const ImColor color_inv(255, 255, 255);
	const ImColor color_gp(122, 85, 61);

	// Which way time runs. The queue's newest entry is at its back and the walk below is in
	// reverse, so the first column drawn is the newest frame. Default (0): it goes at the
	// left edge and older frames walk right, so the bar fills from the left as a match
	// starts - how it has always looked. Option (1): the newest frame is pinned to the right
	// edge and older ones walk left, so the bar reads like a timeline, oldest first.
	// enum: 0 = newest on the left, 1 = newest on the right (settings.def).
	const bool newestOnRight = Settings::settingsIni.frameHistoryTimeDirection == 1;
	const float col_step = width + colGap;

	// --- Which part of the stored history is on screen, the Shift+wheel scroll and the frame selection ---
	// frame_idx below counts back from the newest frame (0 = newest). A column's id is
	// TotalPushed() - 1 - frame_idx, which does not change when newer frames arrive.
	ImGuiIO& io = ImGui::GetIO();
	const int stored = static_cast<int>(queue.size());
	const int visibleCols = (std::max)(1, maxHistoryFrames);
	const long long pushed = static_cast<long long>(history.TotalPushed());
	const int maxScroll = (std::max)(0, stored - visibleCols);

	// A new frame was added (or the bar started over): show the newest frames again, and drop the
	// selection unless the mouse is still held on it.
	if (static_cast<unsigned long long>(pushed) != lastPushed) {
		// While the mouse is held on the bar the view stays on the same frames (it follows the
		// new ones by the number that arrived) so selecting and scrolling work together.
		if (selecting && lastPushed != 0)
			scrollBack += static_cast<int>((std::min)(static_cast<unsigned long long>(pushed) - lastPushed, 1000ull));
		else
			scrollBack = 0;
		lastPushed = static_cast<unsigned long long>(pushed);
		if (!selecting && Settings::settingsIni.frameHistoryClearSelectionOnAdvance)
			hasSelection = false;
	}
	// Frames that fell out of the history cannot stay selected.
	if (hasSelection) {
		const long long oldestId = pushed - stored;
		const long long newestId = pushed - 1;
		if (stored == 0 || (std::max)(selAnchor, selEnd) < oldestId || (std::min)(selAnchor, selEnd) > newestId) {
			hasSelection = false;
			selecting = false;
		} else {
			selAnchor = (std::min)((std::max)(selAnchor, oldestId), newestId);
			selEnd = (std::min)((std::max)(selEnd, oldestId), newestId);
		}
	}

	// Shift + wheel over the window moves back and forth through the history, 5 frames per notch.
	// Wheel up scrolls left: toward older frames when the newest is on the right, toward newer
	// ones when the newest is on the left.
	// AllowWhenBlockedByActiveItem: the bar is the active item while the mouse button is held
	// on it, and without the flag the window would count as not hovered, so the wheel did nothing
	// in the middle of a drag.
	if (maxScroll > 0 && io.KeyShift && io.MouseWheel != 0.f &&
		ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
		const int dir = io.MouseWheel > 0.f ? 1 : -1;
		scrollBack += (newestOnRight ? dir : -dir) * 5;
	}
	scrollBack = (std::min)((std::max)(scrollBack, 0), maxScroll);

	const int first = scrollBack;
	const int last = (std::min)(stored, scrollBack + visibleCols);  // one past the oldest drawn
	const int drawnCount = (std::max)(0, last - first);

	// The columns are an item, so a click on them selects frames instead of dragging the window.
	// The window can still be moved by its label column, its padding and the text rows.
	ImGui::SetCursorScreenPos(ImVec2(bars_x, div_top));
	ImGui::InvisibleButton("##FrameHistoryBars",
		ImVec2(col_step * static_cast<float>((std::max)(1, drawnCount)), div_bottom - div_top));
	if (drawnCount > 0) {
		auto frameIdxAtMouse = [&]() {
			int k = static_cast<int>(std::floor((io.MousePos.x - bars_x) / col_step));
			k = (std::min)((std::max)(k, 0), drawnCount - 1);
			return first + (newestOnRight ? drawnCount - 1 - k : k);
		};
		if (ImGui::IsItemActivated()) {
			selecting = true;
			hasSelection = true;
			selAnchor = selEnd = pushed - 1 - frameIdxAtMouse();
		} else if (selecting && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
			// keeps following the mouse even after it leaves the bar sideways
			selEnd = pushed - 1 - frameIdxAtMouse();
		}
		if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
			hasSelection = false;
			selecting = false;
		}
	}
	if (selecting && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
		selecting = false;

	float col_x = newestOnRight
		? bars_x + col_step * static_cast<float>((std::max)(0, drawnCount - 1))
		: bars_x;
	int frame_idx = first;
	// Run numbers are drawn after all the squares so a square drawn later (to the left, as the walk
	// goes from the newest frame back) can never paint over a number.
	struct PendingNumber { ImVec2 pos; int number; };
	std::vector<PendingNumber> numbers;

	for (StatePairQueue::reverse_iterator elem = queue.rbegin() + first;
	     elem != queue.rend() && frame_idx < last; ++elem) {
		const PlayerFrameState& p1s = elem->front();
		const PlayerFrameState& p2s = elem->back();

		// Colors for main state row
		std::array<float, 3> c1 = kindtoColor(p1s.kind);
		std::array<float, 3> c2 = kindtoColor(p2s.kind);
		if (p1s.isFlash)
			c1 = c2 = { 0.85f, 0.85f, 0.85f };

		ImColor inv_p1 = bool(p1s.invul & Attribute::GP) ? color_gp : color_inv;
		ImColor inv_p2 = bool(p2s.invul & Attribute::GP) ? color_gp : color_inv;

		// --- P1 row 1: main state ---
		{
			ImVec2 pos = ImVec2(col_x, p1_y);
			DrawBox(dl, pos, width, height, ImColor(c1[0], c1[1], c1[2]));
			if (Settings::settingsIni.frameHistoryColorblindHatches)
				DrawHatch(dl, pos, width, height, p1s.kind);
			numbers.push_back({ pos, runs1[queue.size() - 1 - frame_idx] });
			if (IsHovering(pos, width, height))
			{
					if (p1s.isFlash)
					ImGui::SetTooltip("Super flash");
				else
					ImGui::SetTooltip("P1: %s (actionTime %d)\n%s", kindToString(p1s.kind), p1s.actionTime, p1s.stateName);
			}
		}

		// --- P1 row 2: invul ---
		{
			ImVec2 pos = ImVec2(col_x, p1_y + height + spacing);
			DrawBox(dl, pos, width, height, ImColor(0, 0, 0));
			if (IsHovering(pos, width, height)) {
				std::string s = attributeToString(p1s.invul);
				ImGui::SetTooltip("P1 invul: %s\n%s", s.c_str(), p1s.stateName);
			}
			if (bool(p1s.invul & Attribute::T))
				DrawBox(dl, ImVec2(pos.x + width - width/5.f, pos.y), width/5.f, height, inv_p1);
			if (bool(p1s.invul & Attribute::P))
				DrawBox(dl, pos, width/5.f, height, inv_p1);
			if (bool(p1s.invul & Attribute::H))
				DrawBox(dl, pos, width, height/5.f, inv_p1);
			if (bool(p1s.invul & Attribute::B))
				DrawBox(dl, ImVec2(pos.x, pos.y + height/2.f - height/10.f), width, height/5.f, inv_p1);
			if (bool(p1s.invul & Attribute::F))
				DrawBox(dl, ImVec2(pos.x, pos.y + height - height/5.f), width, height/5.f, inv_p1);
		}

		// --- P2 row 1: main state ---
		{
			ImVec2 pos = ImVec2(col_x, p2_y);
			DrawBox(dl, pos, width, height, ImColor(c2[0], c2[1], c2[2]));
			if (Settings::settingsIni.frameHistoryColorblindHatches)
				DrawHatch(dl, pos, width, height, p2s.kind);
			numbers.push_back({ pos, runs2[queue.size() - 1 - frame_idx] });
			if (IsHovering(pos, width, height))
			{
					if (p2s.isFlash)
						ImGui::SetTooltip("Super flash");
					else
						ImGui::SetTooltip("P2: %s (actionTime %d)\n%s", kindToString(p2s.kind), p2s.actionTime, p2s.stateName);
			}
		}

		// --- P2 row 2: invul ---
		{
			ImVec2 pos = ImVec2(col_x, p2_y + height + spacing);
			DrawBox(dl, pos, width, height, ImColor(0, 0, 0));
			if (IsHovering(pos, width, height)) {
				std::string s = attributeToString(p2s.invul);
				ImGui::SetTooltip("P2 invul: %s\n%s", s.c_str(), p2s.stateName);
			}
			if (bool(p2s.invul & Attribute::T))
				DrawBox(dl, ImVec2(pos.x + width - width/5.f, pos.y), width/5.f, height, inv_p2);
			if (bool(p2s.invul & Attribute::P))
				DrawBox(dl, pos, width/5.f, height, inv_p2);
			if (bool(p2s.invul & Attribute::H))
				DrawBox(dl, pos, width, height/5.f, inv_p2);
			if (bool(p2s.invul & Attribute::B))
				DrawBox(dl, ImVec2(pos.x, pos.y + height/2.f - height/10.f), width, height/5.f, inv_p2);
			if (bool(p2s.invul & Attribute::F))
				DrawBox(dl, ImVec2(pos.x, pos.y + height - height/5.f), width, height/5.f, inv_p2);
		}

		// --- Trigger markers: small triangles above the dummy's block, centred on the
		// square of the frame they belong to:
		//   window began  - the frame the watched state / countdown began;
		//   actionable    - the first frame a move can START;
		//   detected      - the frame the trigger's code ran and decided to go;
		//   fired         - the first frame the action's inputs are applied on, which is
		//                   the frame after the code ran (FrameHistory::updateHistory).
		// So with a -N delay the fired marker sits on a square N steps earlier in time than
		// the actionable one (to its left or right per the time-direction setting), and the
		// move starts on the actionable square when it comes out as early as the game allows. Edge placement was tried first and read as off-by-one
		// either way; a marker on the square itself is what people count.
		{
			const int dummyIndex = TrainingSide::DummyIndex();
			const PlayerFrameState& ds = dummyIndex == 0 ? p1s : p2s;
			if (Settings::settingsIni.frameHistoryShowTriggerMarkers && ds.HasTriggerMarks()) {
				const float block_top = dummyIndex == 0 ? p1_y : p2_y;
				const float tri_h = FH_MAX(4.f, height * 0.28f);
				const float tri_w = FH_MAX(4.f, tri_h);
				const float centre_x = col_x + width * 0.5f;
				const float tip_y = block_top - 1.f;
				int drawn = 0;
				std::string tip;
				for (int t = 0; t < UnlimitedPlaybackManager::Trigger_Count; ++t) {
					const unsigned char mark = ds.triggerMarks[t];
					if (!mark) continue;
					const char* triggerName = L(DummyActionManager::TriggerLabel(
						static_cast<UnlimitedPlaybackManager::TriggerType>(t))).c_str();
					struct MarkStyle { unsigned char bit; ImU32 color; const char* what; };
					const MarkStyle styles[] = {
						{ PlayerFrameState::Mark_WindowStart, IM_COL32(235, 235, 235, 230), "window began" },
						{ PlayerFrameState::Mark_Actionable,  IM_COL32(255, 210,  60, 240), "first actionable frame" },
						{ PlayerFrameState::Mark_Detected,    IM_COL32( 90, 220,  90, 240), "condition detected" },
						{ PlayerFrameState::Mark_Fired,       IM_COL32( 80, 200, 255, 240), "inputs start (action fired)" },
					};
					for (const MarkStyle& st : styles) {
						if (!(mark & st.bit)) continue;
						// Several on one frame walk right from the edge, so they never overlap.
						const float cx = centre_x + drawn * (tri_w * 0.6f);
						const ImVec2 a(cx - tri_w * 0.5f, tip_y - tri_h);
						const ImVec2 b(cx + tri_w * 0.5f, tip_y - tri_h);
						const ImVec2 c(cx, tip_y);
						dl->AddTriangleFilled(a, b, c, st.color);
						if (ImGui::IsMouseHoveringRect(ImVec2(a.x, a.y - 1.f), ImVec2(b.x, c.y + 1.f))) {
							if (!tip.empty()) tip += "\n";
							tip += triggerName;
							tip += ": ";
							tip += L(st.what);
							if (st.bit == PlayerFrameState::Mark_WindowStart && ds.triggerState) {
								tip += " (";
								tip += ds.triggerState;
								tip += ")";
							}
						}
						++drawn;
					}
				}
				if (!tip.empty()) {
					tip += "\n";
					tip += FormatText(L(newestOnRight
						? "On this frame: actionTime %d. Time runs left to right and each marker sits on its own frame's square. Fired is the first frame the inputs are applied; with a -N delay the first actionable square is N squares to its right."
						: "On this frame: actionTime %d. Newest frame on the left, and each marker sits on its own frame's square. Fired is the first frame the inputs are applied; with a -N delay the first actionable square is N squares to its left.").c_str(),
						ds.actionTime);
					ImGui::SetTooltip("%s", tip.c_str());
				}
			}
		}

		// --- Where the older neighbour starts: the edge between this column and the next older one ---
		{
			const float edge_x = newestOnRight ? col_x - colGap * 0.5f : col_x + width + colGap * 0.5f;
			// White tick on a player's own row where that player's new animation starts: it sits on the
			// edge before the first square of the animation. (Xrd draws these as a white ')
			if (Settings::settingsIni.frameHistoryShowAnimStartTicks) {
				if (p1s.is_new)
					dl->AddLine(ImVec2(edge_x, p1_y - 1.f), ImVec2(edge_x, p1_y + height + 1.f), IM_COL32(255, 255, 255, 255), 2.f);
				if (p2s.is_new)
					dl->AddLine(ImVec2(edge_x, p2_y - 1.f), ImVec2(edge_x, p2_y + height + 1.f), IM_COL32(255, 255, 255, 255), 2.f);
			}
		}

		// --- Dividers every 5 frames (major every 25) ---
		if ((frame_idx + 1) % 5 == 0) {
			float div_x = newestOnRight ? col_x - colGap * 0.5f : col_x + width + colGap * 0.5f;
			bool major = (frame_idx + 1) % 25 == 0;
			ImU32 div_col  = major ? IM_COL32(255, 255, 255, 210) : IM_COL32(255, 255, 255, 90);
			float div_thick = major ? 1.5f : 1.0f;
			dl->AddLine(ImVec2(div_x, div_top), ImVec2(div_x, div_bottom), div_col, div_thick);
		}

		col_x += newestOnRight ? -col_step : col_step;
		++frame_idx;
	}

	if (Settings::settingsIni.frameHistoryShowNumbers)
	for (const PendingNumber& n : numbers)
		DrawRunNumber(dl, n.pos, width, height, n.number);

	// Text in the gap between the two bars: how far back the view is, and the selection.
	{
		const float gap_mid = (p1_y + block_h + p2_y) * 0.5f;
		auto gapText = [&](float x, const char* text) {
			const ImVec2 sz = ImGui::CalcTextSize(text);
			const float tx = (std::min)((std::max)(x - sz.x * 0.5f, bars_x), bars_x + bars_w - sz.x);
			dl->AddRectFilled(ImVec2(tx - 3.f, gap_mid - sz.y * 0.5f - 1.f),
			                  ImVec2(tx + sz.x + 3.f, gap_mid + sz.y * 0.5f + 1.f), IM_COL32(0, 0, 0, 190), 2.f);
			dl->AddText(ImVec2(tx, gap_mid - sz.y * 0.5f), IM_COL32(255, 255, 255, 255), text);
		};
		if (scrollBack > 0) {
			char text[48];
			snprintf(text, sizeof(text), "%d frames back (Shift+wheel)", scrollBack);
			const ImVec2 sz = ImGui::CalcTextSize(text);
			gapText(bars_x + sz.x * 0.5f + 3.f, text);
		}

		if (hasSelection && drawnCount > 0) {
			const long long fa = pushed - 1 - selAnchor;
			const long long fb = pushed - 1 - selEnd;
			const int lo = static_cast<int>((std::min)(fa, fb));
			const int hi = static_cast<int>((std::max)(fa, fb));
			const int visLo = (std::max)(lo, first);
			const int visHi = (std::min)(hi, last - 1);
			if (visLo <= visHi) {
				const int sLow = visLo - first;
				const int sHigh = visHi - first;
				float x0, x1;
				if (newestOnRight) {
					x0 = bars_x + col_step * static_cast<float>(drawnCount - 1 - sHigh);
					x1 = bars_x + col_step * static_cast<float>(drawnCount - 1 - sLow) + width;
				} else {
					x0 = bars_x + col_step * static_cast<float>(sLow);
					x1 = bars_x + col_step * static_cast<float>(sHigh) + width;
				}
				x0 -= colGap * 0.5f;
				x1 += colGap * 0.5f;
				const ImVec2 a(x0, div_top), b(x1, div_bottom);
				dl->AddRectFilled(a, b, IM_COL32(0, 130, 216, 50));
				dl->AddRect(a, b, IM_COL32(0, 130, 216, 255));
				dl->AddRect(ImVec2(a.x - 1.f, a.y - 1.f), ImVec2(b.x + 1.f, b.y + 1.f), IM_COL32(255, 255, 255, 255));
				char text[40];
				snprintf(text, sizeof(text), hi == lo ? "1 frame selected" : "%d frames selected", hi - lo + 1);
				gapText((x0 + x1) * 0.5f, text);
			}
		}
	}
}
