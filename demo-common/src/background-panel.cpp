#include "background-panel.h"

#include "slider-controls.h"

#include "imgui.h"

namespace DemoCommon
{
    void DrawBackgroundPanel(BackgroundSettings &settings)
    {
        if (!ImGui::CollapsingHeader("Background (debug)", ImGuiTreeNodeFlags_DefaultOpen))
        {
            return;
        }

        ImGui::Checkbox("Show Checker##Bg", &settings.show);
        ImGui::TextDisabled("Toggle Neon > 'Opaque' to see blend vs occlude.");
        if (!settings.show)
        {
            return;
        }

        SliderWithInput("Checker Size##Bg", settings.checkerSize, 4.0f, 128.0f, "%.0f");
        ImGui::ColorEdit3("Color A##Bg", settings.colorA, ImGuiColorEditFlags_NoInputs);
        ImGui::ColorEdit3("Color B##Bg", settings.colorB, ImGuiColorEditFlags_NoInputs);
    }
} // namespace DemoCommon
