#include "MainMenuPages.h"

#include "Core/HotkeyManager.h"
#include "Core/interfaces.h"
#include "Core/Localization.h"
#include "Core/Settings.h"
#include "Core/utils.h"
#include "Game/gamestates.h"
#include "Overlay/imgui_utils.h"
#include "Overlay/WindowContainer/WindowContainer.h"
#include "Overlay/Window/FrameAdvantage/FrameAdvantage.h"
#include "Overlay/Window/FrameHistory/FrameHistoryWindow.h"
#include "Overlay/Window/HitboxOverlay.h"
#include "Overlay/Window/ScrWindow.h"

#include "imgui.h"

namespace MainMenu
{
	namespace
	{
		void DrawHitboxes(const PageContext& ctx)
		{
			if (!isHitboxOverlayEnabledInCurrentState())
			{
				Unavailable(Messages.YOU_ARE_NOT_IN_TRAINING_VERSUS_OR_REPLAY());
				return;
			}

			HitboxOverlay* overlay = ctx.container->GetWindow<HitboxOverlay>(WindowType_HitboxOverlay);
			// Read the window's actual open state each frame (rather than a local static
			// defaulting to false) and only push a change back when the checkbox is
			// actually clicked. Keeps this in sync with the ToggleHitboxOverlay hotkey (H)
			// instead of force-closing the overlay on every draw of this page.
			bool isOpen = overlay->IsOpen();

			ImGui::HorizontalSpacing();
			const bool toggled = ImGui::CheckboxWrapped(Messages.Enable_hitbox_overlay_section(), &isOpen);
			ImGui::ShowHelpMarkerSameLine(FormatText(
				(Messages.Enable_hitbox_overlay_tooltip() + std::string(" Hotkey: %s.")).c_str(),
				HotkeyManager::DisplayString(HotkeyManager::GetBinding(HotkeyManager::Hotkey_ToggleHitboxOverlay)).c_str()).c_str());
			if (toggled)
			{
				if (isOpen)
				{
					overlay->Open();
				}
				else
				{
					g_gameVals.isFrameFrozen = false;
					overlay->Close();
				}
			}

			if (!isOpen)
				return;

			ImGui::VerticalSpacing(10);

			if (!g_interfaces.player1.IsCharDataNullPtr() && !g_interfaces.player2.IsCharDataNullPtr())
			{
				ImGui::HorizontalSpacing();
				ImGui::CheckboxWrapped(Messages.Player1(), &overlay->drawCharacterHitbox[0]);
				ImGui::HoverTooltip(getCharacterNameByIndexA(g_interfaces.player1.GetData()->charIndex).c_str());
				ImGui::SameLine(); ImGui::HorizontalSpacing();
				ImGui::TextUnformatted(g_interfaces.player1.GetData()->currentAction);

				ImGui::HorizontalSpacing();
				ImGui::CheckboxWrapped(Messages.Player2(), &overlay->drawCharacterHitbox[1]);
				ImGui::HoverTooltip(getCharacterNameByIndexA(g_interfaces.player2.GetData()->charIndex).c_str());
				ImGui::SameLine(); ImGui::HorizontalSpacing();
				ImGui::TextUnformatted(g_interfaces.player2.GetData()->currentAction);
			}

			ImGui::VerticalSpacing(10);

			ImGui::HorizontalSpacing();
			overlay->DrawRectThicknessSlider();
			ImGui::HorizontalSpacing();
			overlay->DrawRectFillTransparencySlider();

			ImGui::HorizontalSpacing();
			ImGui::CheckboxWrapped(Messages.Draw_hitbox_hurtbox(), &overlay->drawHitboxHurtbox);
			ImGui::ShowHelpMarkerSameLine(Messages.Draw_hitbox_hurtbox_tooltip());

			ImGui::HorizontalSpacing();
			ImGui::CheckboxWrapped(Messages.Draw_origin(), &overlay->drawOriginLine);
			ImGui::ShowHelpMarkerSameLine(Messages.Origin_point_note());

			ImGui::HorizontalSpacing();
			ImGui::CheckboxWrapped(Messages.Draw_collision(), &overlay->drawCollisionBoxes);
			ImGui::ShowHelpMarkerSameLine(Messages.Collision_box_note());

			ImGui::HorizontalSpacing();
			ImGui::CheckboxWrapped(Messages.Draw_throw_range_boxes(), &overlay->drawRangeCheckBoxes);
			ImGui::ShowHelpMarkerSameLine(Messages.Throw_range_help());
		}

		// How many frames one press of the step hotkey (or the button) moves forward. File
		// scope rather than a static inside the draw function, because the hotkeys are
		// polled from WindowManager whether this page is on screen or not.
		int g_framesToStep = 1;

		// Freezing and stepping used to be buried at the bottom of the hitbox section, which
		// is why so few people knew the mod could pause a match at all. It is its own thing:
		// it works anywhere the hitbox overlay does, with or without boxes drawn.
		void DrawFreezeAndStep()
		{
			if (!isHitboxOverlayEnabledInCurrentState())
			{
				Unavailable(Messages.YOU_ARE_NOT_IN_TRAINING_VERSUS_OR_REPLAY());
				return;
			}

			ImGui::HorizontalSpacing();
			ImGui::CheckboxWrapped(Messages.Freeze_frame(), &g_gameVals.isFrameFrozen);
			ImGui::ShowHelpMarkerSameLine(Messages.Freeze_frame_tooltip());

			// The hotkeys themselves are NOT read here. They used to be, which made freezing
			// work only while the mod menu happened to be open on this page. They are polled
			// from WindowManager::HandleButtons now - see TickFreezeAndStepHotkeys below.

			if (g_gameVals.pFrameCount)
			{
				ImGui::SameLineOrWrap(ImGui::CalcTextSize("000000").x);
				ImGui::Text("%d", *g_gameVals.pFrameCount);
				ImGui::SameLineOrWrap(ImGui::ButtonWidth(Messages.Reset()));
				if (ImGui::Button(Messages.Reset()))
				{
					*g_gameVals.pFrameCount = 0;
					g_gameVals.framesToReach = 0;
				}
				ImGui::ShowHelpMarkerSameLine(Messages.Reset_frame_counter_tooltip());
			}

			// Always shown. Pressing the button while the game is running freezes it first, so
			// stepping works from either state.
			{
				ImGui::HorizontalSpacing();
				if (ImGui::Button(Messages.Step_frames()) && g_gameVals.pFrameCount)
				{
					g_gameVals.isFrameFrozen = true;
					g_gameVals.framesToReach = *g_gameVals.pFrameCount + g_framesToStep;
				}
				ImGui::ShowHelpMarkerSameLine(Messages.Step_frames_tooltip());

				ImGui::SameLineOrWrap(160.0f);
				ImGui::SetNextItemWidth(160.0f);
				ImGui::SliderInt("##framestostep", &g_framesToStep, 1, 60);
				ImGui::ShowHelpMarkerSameLine(Messages.Step_frames_count_tooltip());
			}

			Hint(FormatText(L("Hotkeys: %s pauses, %s steps forward.").c_str(),
				HotkeyManager::DisplayString(HotkeyManager::GetBinding(HotkeyManager::Hotkey_FreezeFrame)).c_str(),
				HotkeyManager::DisplayString(HotkeyManager::GetBinding(HotkeyManager::Hotkey_StepFrames)).c_str()));
			Hint(FormatText(L("Hotkey: %s resets the frame counter.").c_str(),
				HotkeyManager::DisplayString(HotkeyManager::GetBinding(HotkeyManager::Hotkey_ResetFrameCounter)).c_str()));
		}

		void DrawFrameAdvantage(const PageContext& ctx)
		{
			if (!isInMatch())
			{
				Unavailable(Messages.YOU_ARE_NOT_IN_MATCH());
				return;
			}
			if (!(*g_gameVals.pGameMode == GameMode_Training || *g_gameVals.pGameMode == GameMode_ReplayTheater))
			{
				Unavailable(Messages.YOU_ARE_NOT_IN_TRAINING_MODE_OR_REPLAY_THEATER());
				return;
			}
			if (!g_gameVals.pEntityList)
				return;

			static bool isFrameAdvantageOpen = false;
			ImGui::HorizontalSpacing();
			ImGui::CheckboxWrapped(Messages.Enable_framedata_section(), &isFrameAdvantageOpen);
			ImGui::ShowHelpMarkerSameLine(Messages.Enable_framedata_tooltip());

			ImGui::HorizontalSpacing();
			ImGui::CheckboxWrapped(Messages.Advantage_on_stagger_hit(), &idleActionToggles.ukemiStaggerHit);
			ImGui::ShowHelpMarkerSameLine(Messages.Advantage_stagger_hit_tooltip());

			if (isFrameAdvantageOpen)
				ctx.container->GetWindow(WindowType_FrameAdvantage)->Open();
			else
				ctx.container->GetWindow(WindowType_FrameAdvantage)->Close();
		}

		void DrawFrameHistory(const PageContext& ctx)
		{
			if (!isFrameHistoryEnabledInCurrentState())
			{
				Unavailable(Messages.YOU_ARE_NOT_IN_A_MATCH_IN_TRAINING_MODE_OR_REPLAY_THEATER());
				return;
			}
			if (g_interfaces.player1.IsCharDataNullPtr() || g_interfaces.player2.IsCharDataNullPtr())
			{
				Unavailable(Messages.THERE_WAS_AN_ERROR_LOADING_ONE_BOTH_OF_THE_CHARACTERS());
				return;
			}

			FrameHistoryWindow* frameHistWin = ctx.container->GetWindow<FrameHistoryWindow>(WindowType_FrameHistory);

			ImGui::HorizontalSpacing();
			bool isOpen = Settings::settingsIni.frameHistoryEnabled;
			if (ImGui::CheckboxWrapped(Messages.Enable_framehistory_section(), &isOpen))
			{
				Settings::settingsIni.frameHistoryEnabled = isOpen;
				Settings::changeSetting("FrameHistoryEnabled", isOpen ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(Messages.FrameHistory_help());
			if (isOpen)
				frameHistWin->Open();
			else
				frameHistWin->Close();

			ImGui::HorizontalSpacing();
			if (ImGui::CheckboxWrapped(Messages.Auto_Reset_Reset_after_each_idle_frame(), &frameHistWin->resetting))
			{
				Settings::settingsIni.frameHistoryAutoReset = frameHistWin->resetting;
				Settings::changeSetting("FrameHistoryAutoReset", frameHistWin->resetting ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(Messages.FrameHistory_auto_reset_help());

			ImGui::HorizontalSpacing();
			if (ImGui::CheckboxWrapped(Messages.Count_empty_frames_framehistory(), &frameHistWin->countEmptyFrames))
			{
				Settings::settingsIni.frameHistoryCountEmptyFrames = frameHistWin->countEmptyFrames;
				Settings::changeSetting("FrameHistoryCountEmptyFrames", frameHistWin->countEmptyFrames ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(Messages.FrameHistory_count_empty_frames_help());

			ImGui::HorizontalSpacing();
			bool showFrameData = Settings::settingsIni.frameHistoryShowFrameData;
			if (ImGui::CheckboxWrapped(L("Show Startup / Current / Total / Advantage and Extra Information").c_str(), &showFrameData))
			{
				Settings::settingsIni.frameHistoryShowFrameData = showFrameData;
				Settings::changeSetting("FrameHistoryShowFrameData", showFrameData ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(L("Draws a line of numbers above the P1 bar and below the P2 bar. Startup counts up from the first frame of an attack and stops at the first active frame. Current is the frame of the animation the player is in now (-- when it is over). Total is the whole string of attacks with no idle frame in between (5B into 5C, specials); it is never lower than Current and stays until a new string starts. Advantage is the frame advantage of the last exchange, seen from that player, followed by the name of the animation the player is in. Another row next to the bars shows flash, hitstop, blockstun / hitstun, gap, damage dealt and chip taken, in that order. Each number stays for 5 seconds after it last changed.").c_str());

			ImGui::HorizontalSpacing();
			bool clearSel = Settings::settingsIni.frameHistoryClearSelectionOnAdvance;
			if (ImGui::CheckboxWrapped(L("Clear Frame Selection When The Bar Advances").c_str(), &clearSel))
			{
				Settings::settingsIni.frameHistoryClearSelectionOnAdvance = clearSel;
				Settings::changeSetting("FrameHistoryClearSelectionOnAdvance", clearSel ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(L("Click and drag over the squares to select a range of frames; the box shows how many are selected. Right-click the bar to clear it. When more frames are stored than fit in the window, hold Shift and turn the mouse wheel over the bar to look back at them. With this on, the selection is dropped, and the view snaps back to the newest frame, when a new frame is added (the bar only advances while something is happening, unless Count Empty Frames is on).").c_str());

			ImGui::HorizontalSpacing();
			bool animTicks = Settings::settingsIni.frameHistoryShowAnimStartTicks;
			if (ImGui::CheckboxWrapped(L("Mark Where A New Animation Starts").c_str(), &animTicks))
			{
				Settings::settingsIni.frameHistoryShowAnimStartTicks = animTicks;
				Settings::changeSetting("FrameHistoryShowAnimStartTicks", animTicks ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(L("A short white line on the player's bar before the first square of each new animation (a new move, the start of hitstun, and so on).").c_str());

			ImGui::HorizontalSpacing();
			bool showMarkers = Settings::settingsIni.frameHistoryShowTriggerMarkers;
			if (ImGui::CheckboxWrapped(L("Show Trigger Markers").c_str(), &showMarkers))
			{
				Settings::settingsIni.frameHistoryShowTriggerMarkers = showMarkers;
				Settings::changeSetting("FrameHistoryShowTriggerMarkers", showMarkers ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(L("Small triangles on the dummy's side of the bar: when a dummy-action window began, the first actionable frame, and when a trigger fired. Hover one to see which.").c_str());

			ImGui::HorizontalSpacing();
			bool hatches = Settings::settingsIni.frameHistoryColorblindHatches;
			if (ImGui::CheckboxWrapped(L("Hatch Patterns On The Squares").c_str(), &hatches))
			{
				Settings::settingsIni.frameHistoryColorblindHatches = hatches;
				Settings::changeSetting("FrameHistoryColorblindHatches", hatches ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(L("Adds a pattern on top of each color so the states can be told apart without relying on color: vertical lines blockstun, a cross hitstun, diagonal lines active, horizontal lines recovery, dots special. Startup stays plain.").c_str());

			ImGui::HorizontalSpacing();
			bool showNumbers = Settings::settingsIni.frameHistoryShowNumbers;
			if (ImGui::CheckboxWrapped(L("Show Numbers").c_str(), &showNumbers))
			{
				Settings::settingsIni.frameHistoryShowNumbers = showNumbers;
				Settings::changeSetting("FrameHistoryShowNumbers", showNumbers ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(L("Prints how long each run of one state is on its newest square. The text size follows Box width and Box height.").c_str());

			ImGui::VerticalSpacing(6);
			ImGui::HorizontalSpacing();
			if (ImGui::TreeNode(L("Size and spacing").c_str()))
			{
				if (ImGui::SliderFloat(Messages.Box_width(), &frameHistWin->width, 1., 100.))
					Settings::changeSetting("FrameHistoryWidth", std::to_string(frameHistWin->width));
				if (ImGui::SliderFloat(Messages.Box_height(), &frameHistWin->height, 1., 100.))
					Settings::changeSetting("FrameHistoryHeight", std::to_string(frameHistWin->height));
				if (ImGui::SliderFloat(Messages.spacing(), &frameHistWin->spacing, 1., 100.))
					Settings::changeSetting("FrameHistorySpacing", std::to_string(frameHistWin->spacing));
				ImGui::TreePop();
			}
		}
	}

	// Freezing and frame-stepping, polled once a frame from WindowManager::HandleButtons.
	//
	// This is deliberately not read from DrawFreezeAndStep: that runs only while the mod
	// menu is open on the Overlays page, so the freeze hotkey silently did nothing for
	// anyone playing with the menu shut - which is everyone. The same gate the section
	// draws under still applies, so the key is inert outside training/versus/replay.
	void TickFreezeAndStepHotkeys()
	{
		if (!g_gameVals.pGameMode || !g_gameVals.pGameState)
		{
			return;
		}
		if (!isHitboxOverlayEnabledInCurrentState())
		{
			return;
		}

		// No Ctrl check needed: HotkeyManager matches modifiers exactly, so a plain "C"
		// freeze binding does not also fire on the Ctrl+C room-link shortcut.
		if (HotkeyManager::WasPressed(HotkeyManager::Hotkey_FreezeFrame))
		{
			g_gameVals.isFrameFrozen ^= 1;
		}

		if (g_gameVals.isFrameFrozen && g_gameVals.pFrameCount &&
			HotkeyManager::WasPressedOrRepeated(HotkeyManager::Hotkey_StepFrames))
		{
			g_gameVals.framesToReach = *g_gameVals.pFrameCount + g_framesToStep;
		}

		// Same as the Reset button next to the frame number. Works with the menu closed, like
		// the freeze and step keys above.
		if (g_gameVals.pFrameCount && HotkeyManager::WasPressed(HotkeyManager::Hotkey_ResetFrameCounter))
		{
			*g_gameVals.pFrameCount = 0;
			g_gameVals.framesToReach = 0;
		}
	}

	void DrawOverlaysPage(const PageContext& ctx)
	{
		ScrWindow* scr = ctx.container->GetWindow<ScrWindow>(WindowType_Scr);

		const bool overlaysUsable = isHitboxOverlayEnabledInCurrentState();
		const bool frameToolsUsable = isInMatch() && g_gameVals.pGameMode
			&& (*g_gameVals.pGameMode == GameMode_Training || *g_gameVals.pGameMode == GameMode_ReplayTheater);

		// Narrower than the others on purpose: the HP figure is drawn in training only.
		const bool hpNumbersUsable = isInMatch() && g_gameVals.pGameMode
			&& *g_gameVals.pGameMode == GameMode_Training;

		if (BeginSection(Overlays_Hitboxes, overlaysUsable))
			DrawHitboxes(ctx);

		GroupLabel(Overlays_FrameStep, overlaysUsable);
		DrawFreezeAndStep();

		ImGui::VerticalSpacing(4);
		GroupLabel(Overlays_FrameAdvantage, frameToolsUsable);
		DrawFrameAdvantage(ctx);

		ImGui::VerticalSpacing(4);
		GroupLabel(Overlays_FrameHistory, isFrameHistoryEnabledInCurrentState());
		DrawFrameHistory(ctx);

		ImGui::VerticalSpacing(4);
		// Greyed on the same terms as the blocks above: this only does anything in a training
		// match, so say so the way Frame history and Frame advantage do. The checkbox itself
		// stays live either way - it writes a setting, which is worth being able to set before
		// loading in.
		GroupLabel(Overlays_HpNumbers, hpNumbersUsable);
		{
			static bool showHpNumbers = Settings::settingsIni.showHpNumbers;
			if (ImGui::CheckboxWrapped(L("Show the exact HP over the health bars").c_str(), &showHpNumbers))
			{
				Settings::settingsIni.showHpNumbers = showHpNumbers;
				Settings::changeSetting("ShowHpNumbers", showHpNumbers ? "1" : "0");
			}
			ImGui::ShowHelpMarkerSameLine(L("Abyss mode draws the remaining HP as a number over each health bar; this turns the same display on in training. It stays off in every other mode.").c_str());
		}

		ImGui::VerticalSpacing(8);
		ImGui::Separator();
		ImGui::VerticalSpacing(4);

		// Three buttons that each open a window. They do not need a heading between them.
		if (scr)
		{
			Anchor(Overlays_InputDisplay);
			scr->DrawInputBufferButton();
			ImGui::SameLineOrWrap(ImGui::ButtonWidth("Combo Data"));
			Anchor(Overlays_ComboData);
			scr->DrawComboDataButton();
		}
	}
}
