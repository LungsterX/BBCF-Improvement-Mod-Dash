#include "MainMenuPages.h"

#include "Core/Localization.h"
#include "Hooks/Patches.h"
#include "Overlay/imgui_utils.h"

#include "imgui.h"

namespace MainMenu
{
	// Direct byte-patches against the base game's own code (not mod behaviour toggles),
	// ported from BBCF-Improvement-Mod 3.110's standalone Patches window. See
	// Hooks/Patches.cpp for what each one actually overwrites.
	void DrawPatchesPage(const PageContext& ctx)
	{
		(void)ctx;

		GroupLabel(Patches_List);

		ImGui::HorizontalSpacing();
		ImGui::TextDisabledWrapped("%s",
			L("These directly overwrite a few bytes of the game's own code. Leave them off unless you know why you want them.").c_str());
		ImGui::VerticalSpacing(6);

		for (Patch& patch : PatchManager::GetPatches())
		{
			ImGui::HorizontalSpacing();
			ImGui::Checkbox(L(patch.name).c_str(), patch.enabledSetting);
			ImGui::ShowHelpMarkerSameLine(L(patch.tooltip).c_str());
		}

		ImGui::VerticalSpacing(8);
		ImGui::HorizontalSpacing();
		if (ImGui::Button(L("Apply").c_str()))
		{
			PatchManager::ApplyPatches();
		}
		ImGui::ShowHelpMarkerSameLine(
			L("Enables or disables every patch above to match the checkboxes and saves the choice to settings.ini.").c_str());
	}
}
