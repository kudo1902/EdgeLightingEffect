#include "layer-order-panel.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace DemoCommon
{
    namespace
    {
        std::string LayerName(uint32_t layer)
        {
            switch (layer)
            {
            case LayerBit::NEON:
            {
                return "Neon";
            }
            case LayerBit::DROPLETS:
            {
                return "Droplets";
            }
            case LayerBit::LENS_FLARE:
            {
                return "Lens flare";
            }
            case LayerBit::SPOTLIGHT:
            {
                return "Spotlight";
            }
            case LayerBit::DEBUG_OVERLAYS:
            {
                return "Debug overlays";
            }
            default:
            {
                // A renderer the host registered itself: only its id is known
                // here (bit 31 set), so show that.
                char buffer[32];
                std::snprintf(buffer, sizeof(buffer), "Custom 0x%x", layer);
                return buffer;
            }
            }
        }
    } // namespace

    bool DrawLayerOrderPanel(std::vector<uint32_t> &order, const std::vector<uint32_t> &defaultOrder)
    {
        if (!ImGui::CollapsingHeader("Layer order"))
        {
            return false;
        }

        ImGui::TextDisabled("Top of the list draws last, over everything below it.");

        const int count = static_cast<int>(order.size());
        int swapAt = -1;
        int swapWith = -1;

        // Listed TOP first, the way a layer stack reads; the order itself is
        // bottom first, so row r shows index count - 1 - r.
        for (int row = 0; row < count; row++)
        {
            const int i = count - 1 - row;
            ImGui::PushID(i);
            ImGui::BeginDisabled(i == count - 1);
            if (ImGui::ArrowButton("##Up", ImGuiDir_Up))
            {
                swapAt = i;
                swapWith = i + 1;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(i == 0);
            if (ImGui::ArrowButton("##Down", ImGuiDir_Down))
            {
                swapAt = i;
                swapWith = i - 1;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::Text("%d  %s%s", i, LayerName(order[static_cast<size_t>(i)]).c_str(),
                        i == 0 ? "  (bottom)" : (i == count - 1 ? "  (top)" : ""));
            ImGui::PopID();
        }

        bool changed = false;
        // Applied after the loop so the rows above all read the same order.
        // Swapping two neighbours always leaves a valid order to hand back whole.
        if (swapAt >= 0)
        {
            std::swap(order[static_cast<size_t>(swapAt)], order[static_cast<size_t>(swapWith)]);
            changed = true;
        }

        if (ImGui::Button("Default##LayerOrder"))
        {
            order = defaultOrder;
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Spotlight at bottom##LayerOrder"))
        {
            // The spotlight first, everything else in its current order. Nothing
            // to do if the spotlight layer is not registered.
            auto spot = std::find(order.begin(), order.end(), LayerBit::SPOTLIGHT);
            if (spot != order.end())
            {
                std::rotate(order.begin(), spot, spot + 1);
                changed = true;
            }
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Draws the cones first, so the neon composites over them by its own\n"
                              "coverage instead of the cones adding onto the neon. The neon's opaque\n"
                              "fill, if on, then covers any cone inside the rect.");
        }
        return changed;
    }
} // namespace DemoCommon
