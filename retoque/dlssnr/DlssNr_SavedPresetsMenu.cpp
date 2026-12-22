#include "pch.h"

#include "DlssNr_MenuLayout.h"
#include "DlssNr_SavedPresets.h"

#include <misc/Localization.h>

#include <imgui/imgui.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace DlssNr::SavedPresets
{
void RenderMenu(Config* config)
{
    if (!ImGui::TreeNode(Localization::Label("Saved presets###nrSavedPresets")))
        return;

    static std::vector<std::string> names;
    static std::string selected;
    static const char* message = nullptr;
    static char typed[65] {}; // 64 bytes of UTF-8, the longest name
    static double listedAt = -10.0;
    static bool deleting = false;

    const auto list = [&]
    {
        names = List();
        listedAt = ImGui::GetTime();
        if (std::ranges::find(names, selected) == names.end())
        {
            selected = names.empty() ? std::string {} : names.front();
            deleting = false;
        }
    };
    // Files can come and go outside the menu
    if (ImGui::GetTime() - listedAt > 2.0)
        list();

    if (ImGui::BeginCombo(Localization::Label("Preset###nrSavedPreset"),
                          selected.empty() ? Localization::Tr("None saved") : selected.c_str()))
    {
        for (const auto& name : names)
        {
            ImGui::PushID(name.c_str());
            // The name is drawn apart: "##" in it would be an ImGui ID
            if (ImGui::Selectable("##name", name == selected))
            {
                selected = name;
                message = nullptr;
                deleting = false;
            }
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::TextUnformatted(name.c_str());
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", Localization::Tr("(?)"));
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(
            "%s",
            Localization::Tr("Named sets of the settings that decide NR's picture and cost: the model and its passes,"
                             "\nresolution, cadence, strengths, stability, picture adjustments and white point."
                             "\n\nThe rest stays as it is when one is loaded: whether NR is on, where it runs, frame"
                             "\ngeneration, the game's exposure anchors, comparison and diagnostics."
                             "\n\nFiles: the nr-presets folder beside OptiScaler. Loading changes the running settings;"
                             "\nSave Settings keeps them for the next start."));

    ImGui::BeginDisabled(selected.empty());
    if (ImGui::Button(Localization::Label("Load###nrPresetLoad")))
    {
        const char* problem = Load(selected, *config);
        message = problem != nullptr ? problem : "Preset loaded.";
        deleting = false;
    }
    ImGui::SameLine();
    if (ImGui::Button(Localization::Label("Overwrite###nrPresetOverwrite")))
    {
        const char* problem = Save(selected, *config);
        message = problem != nullptr ? problem : "The preset now holds the current settings.";
        deleting = false;
    }
    ImGui::SameLine();
    if (!deleting)
    {
        if (ImGui::Button(Localization::Label("Delete###nrPresetDelete")))
            deleting = true;
    }
    else
    {
        if (ImGui::Button(Localization::Label("Delete it###nrPresetDeleteYes")))
        {
            const char* problem = Delete(selected);
            message = problem != nullptr ? problem : "Preset deleted.";
            deleting = false;
            list();
        }
        ImGui::SameLine();
        if (ImGui::Button(Localization::Label("Keep it###nrPresetDeleteNo")))
            deleting = false;
    }
    ImGui::EndDisabled();

    // A free name, so that one can be saved without a keyboard
    char suggested[32] {};
    for (int i = 1; suggested[0] == '\0' || std::ranges::find(names, std::string(suggested)) != names.end(); ++i)
        std::snprintf(suggested, sizeof(suggested), "Preset %d", i);
    ImGui::InputTextWithHint(Localization::Label("Name###nrPresetName"), suggested, typed, sizeof(typed));

    if (ImGui::Button(Localization::Label("Save as new###nrPresetSave")))
    {
        const auto name = Cleaned(typed[0] != '\0' ? typed : suggested);
        const char* problem = Exists(name) ? "A preset with that name already exists." : Save(name, *config);
        message = problem != nullptr ? problem : "Preset saved.";
        deleting = false;
        if (problem == nullptr)
        {
            typed[0] = '\0';
            selected = name;
            list();
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(selected.empty() || typed[0] == '\0');
    if (ImGui::Button(Localization::Label("Rename###nrPresetRename")))
    {
        const char* problem = Rename(selected, typed);
        message = problem != nullptr ? problem : "Preset renamed.";
        deleting = false;
        if (problem == nullptr)
        {
            selected = Cleaned(typed);
            typed[0] = '\0';
            list();
        }
    }
    ImGui::EndDisabled();

    if (message != nullptr)
    {
        MenuLayout::WrapText wrap;
        ImGui::TextUnformatted(Localization::Tr(message));
    }
    ImGui::TreePop();
}
} // namespace DlssNr::SavedPresets
