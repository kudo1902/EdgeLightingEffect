#ifndef _EDGE_LIGHTING_DEMO_COMMON_SLIDER_CONTROLS_H_
#define _EDGE_LIGHTING_DEMO_COMMON_SLIDER_CONTROLS_H_

// Slider + typed-entry-box helpers shared by the table-driven panel and the
// hand-written tools of both demos. ImGui and the standard library only.

#include "imgui.h"

#include <algorithm>
#include <cstring>

namespace DemoCommon
{
    /// Width of the typed-entry box that sits beside every slider.
    constexpr float INPUT_FIELD_WIDTH = 62.0f;

    /// Draw the trailing label, stopping at ImGui's "##" id separator so
    /// "Glow Radius##Neon" renders as "Glow Radius".
    inline void DrawSliderLabel(const char *label)
    {
        const char *sep = std::strstr(label, "##");
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        if (sep != nullptr)
        {
            ImGui::TextUnformatted(label, sep);
        }
        else
        {
            ImGui::TextUnformatted(label);
        }
    }

    /// Split the usual item width into "slider | entry box", leaving the label
    /// to be drawn afterwards by DrawSliderLabel.
    inline float SliderPartWidth()
    {
        const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
        return std::max(ImGui::CalcItemWidth() - INPUT_FIELD_WIDTH - spacing, 1.0f);
    }

    /// Slider whose knob shows @p shown (the animated value, where there is
    /// one) while it is not being dragged, and whose edits land in @p value.
    /// The slider spans [lo, hi] but a typed value (ctrl-click, or the entry
    /// box beside it) may leave that span; every edit is clamped to
    /// [clampLo, clampHi] before it is returned, so the caller never holds a
    /// value the field refuses. The "was dragged last frame" bit lives in
    /// ImGui's state storage under the slider's id.
    /// @return true when the user edited the value; @p value then holds it.
    inline bool SliderFloatWithEntry(const char *label, float &value, float shown,
                                     float lo, float hi, float clampLo, float clampHi,
                                     const char *fmt)
    {
        ImGuiStorage *storage = ImGui::GetStateStorage();
        const ImGuiID id = ImGui::GetID(label);
        const bool wasDragging = storage->GetBool(id, false);
        float display = wasDragging ? value : shown;

        ImGui::PushID(label);
        ImGui::SetNextItemWidth(SliderPartWidth());
        bool changed = ImGui::SliderFloat("##slider", &display, lo, hi, fmt);
        storage->SetBool(id, ImGui::IsItemActive());
        if (changed)
        {
            value = std::clamp(display, clampLo, clampHi);
        }

        // The entry box shows what the slider shows and commits on Enter or
        // when focus leaves: an explicit set, the same thing a drag does.
        float typed = display;
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::SetNextItemWidth(INPUT_FIELD_WIDTH);
        bool commit = ImGui::InputFloat("##entry", &typed, 0.0f, 0.0f, fmt,
                                        ImGuiInputTextFlags_EnterReturnsTrue);
        commit = commit || ImGui::IsItemDeactivatedAfterEdit();
        if (commit)
        {
            value = std::clamp(typed, clampLo, clampHi);
            changed = true;
        }
        DrawSliderLabel(label);
        ImGui::PopID();
        return changed;
    }

    /// Plain slider + entry box over [lo, hi] with no animated display.
    inline bool SliderWithInput(const char *label, float &value, float lo, float hi,
                                const char *fmt = "%.2f")
    {
        return SliderFloatWithEntry(label, value, value, lo, hi, lo, hi, fmt);
    }

    /// Integer flavour of SliderFloatWithEntry (no animated display).
    inline bool SliderIntWithEntry(const char *label, int &value, int lo, int hi,
                                   int clampLo, int clampHi)
    {
        ImGui::PushID(label);
        ImGui::SetNextItemWidth(SliderPartWidth());
        bool changed = ImGui::SliderInt("##slider", &value, lo, hi);
        if (changed)
        {
            value = std::clamp(value, clampLo, clampHi);
        }
        int typed = value;
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::SetNextItemWidth(INPUT_FIELD_WIDTH);
        bool commit = ImGui::InputInt("##entry", &typed, 0, 0,
                                      ImGuiInputTextFlags_EnterReturnsTrue);
        commit = commit || ImGui::IsItemDeactivatedAfterEdit();
        if (commit)
        {
            value = std::clamp(typed, clampLo, clampHi);
            changed = true;
        }
        DrawSliderLabel(label);
        ImGui::PopID();
        return changed;
    }

    inline bool SliderIntWithInput(const char *label, int &value, int lo, int hi)
    {
        return SliderIntWithEntry(label, value, lo, hi, lo, hi);
    }
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_COMMON_SLIDER_CONTROLS_H_
