#include "panel-widgets.h"

#include "panel-labels.h"
#include "slider-controls.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <climits>

namespace DemoCommon
{
    namespace
    {
        /// Width of the compact (one row) widgets.
        constexpr float COMPACT_SLIDER_WIDTH = 120.0f;
        /// Wrap width of a field's tooltip, in font heights.
        constexpr float TOOLTIP_WRAP_EM = 30.0f;

        void ClampComponents(const PanelField &field, FieldValue &value)
        {
            const float lo = ToFloat(field.min);
            const float hi = ToFloat(field.max);
            const int n = ComponentCount(field.type);
            for (int c = 0; c < n; ++c)
            {
                value.f[c] = std::clamp(value.f[c], lo, hi);
            }
        }

        bool IsColorHint(const PanelField &field)
        {
            return field.hint == PanelHint::COLOR || field.hint == PanelHint::COLOR_HDR;
        }

        bool DrawEnum(const WidgetSpec &spec, FieldValue &edited)
        {
            const PanelField &field = *spec.field;
            int selected = std::clamp(edited.i, 0, std::max(field.enumCount - 1, 0));
            if (!ImGui::Combo(spec.label, &selected, spec.enumItems->data(),
                              static_cast<int>(spec.enumItems->size())))
            {
                return false;
            }
            edited.i = selected;
            return true;
        }

        bool DrawInteger(const WidgetSpec &spec, FieldValue &edited)
        {
            const PanelField &field = *spec.field;
            const int lo = std::min(ToInt(field.softMin), edited.i);
            const int hi = std::max(ToInt(field.softMax), edited.i);
            return SliderIntWithEntry(spec.label, edited.i, lo, hi, ToInt(field.min), ToInt(field.max));
        }

        bool DrawScalar(const WidgetSpec &spec, FieldValue &edited, const FieldValue &shown)
        {
            const PanelField &field = *spec.field;
            const float lo = std::min(ToFloat(field.softMin), shown.f[0]);
            const float hi = std::max(ToFloat(field.softMax), shown.f[0]);
            return SliderFloatWithEntry(spec.label, edited.f[0], shown.f[0], lo, hi, ToFloat(field.min),
                                        ToFloat(field.max), FormatFor(field.softMax - field.softMin));
        }

        /// A position in app coordinates: one slider per axis over the viewport.
        bool DrawAppPosition(const WidgetSpec &spec, FieldValue &edited)
        {
            const PanelField &field = *spec.field;
            const float extent[2] = {spec.viewportWidth > 0.0f ? spec.viewportWidth : ToFloat(field.softMax),
                                     spec.viewportHeight > 0.0f ? spec.viewportHeight : ToFloat(field.softMax)};
            const char *axis[2] = {" x", " y"};
            bool changed = false;
            for (int a = 0; a < 2; ++a)
            {
                const std::string axisLabel = std::string(spec.label) + axis[a];
                const float lo = std::min(0.0f, edited.f[a]);
                const float hi = std::max(extent[a], edited.f[a]);
                changed = SliderFloatWithEntry(axisLabel.c_str(), edited.f[a], edited.f[a], lo, hi,
                                               ToFloat(field.min), ToFloat(field.max), "%.0f") ||
                          changed;
            }
            return changed;
        }

        bool DrawColor(const WidgetSpec &spec, FieldValue &edited)
        {
            const PanelField &field = *spec.field;
            ImGuiColorEditFlags flags = ImGuiColorEditFlags_None;
            if (field.hint == PanelHint::COLOR_HDR)
            {
                flags |= ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float;
            }
            if (field.type == PanelType::VEC4)
            {
                return ImGui::ColorEdit4(spec.label, edited.f,
                                         flags | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreview);
            }
            return ImGui::ColorEdit3(spec.label, edited.f, flags);
        }

        bool DrawVector(const WidgetSpec &spec, FieldValue &edited)
        {
            const PanelField &field = *spec.field;
            const float lo = ToFloat(field.softMin);
            const float hi = ToFloat(field.softMax);
            const char *fmt = FormatFor(field.softMax - field.softMin);
            switch (field.type)
            {
            case PanelType::VEC2:
            {
                return ImGui::SliderFloat2(spec.label, edited.f, lo, hi, fmt);
            }
            case PanelType::VEC3:
            {
                return ImGui::SliderFloat3(spec.label, edited.f, lo, hi, fmt);
            }
            default:
            {
                return ImGui::SliderFloat4(spec.label, edited.f, lo, hi, fmt);
            }
            }
        }

        WidgetResult DrawVectorOrColor(const WidgetSpec &spec, FieldValue &edited)
        {
            const PanelField &field = *spec.field;
            WidgetResult result;
            result.handled = true;
            if (field.type == PanelType::VEC2 && field.hint == PanelHint::APP_POSITION)
            {
                result.changed = DrawAppPosition(spec, edited);
            }
            else if (IsColorHint(field) && field.type != PanelType::VEC2)
            {
                result.changed = DrawColor(spec, edited);
            }
            else
            {
                result.changed = DrawVector(spec, edited);
            }
            return result;
        }

        /// The one-row form a colour stop's position and colour take.
        WidgetResult DrawCompact(const WidgetSpec &spec, FieldValue &edited)
        {
            const PanelField &field = *spec.field;
            WidgetResult result;
            result.handled = true;
            ImGui::SetNextItemWidth(COMPACT_SLIDER_WIDTH);
            switch (field.type)
            {
            case PanelType::FLOAT:
            {
                result.changed = ImGui::SliderFloat("##v", &edited.f[0], ToFloat(field.softMin),
                                                    ToFloat(field.softMax),
                                                    FormatFor(field.softMax - field.softMin));
                break;
            }
            case PanelType::VEC4:
            {
                result.changed = ImGui::ColorEdit4("##v", edited.f,
                                                   ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreview);
                break;
            }
            case PanelType::VEC3:
            {
                result.changed = ImGui::ColorEdit3("##v", edited.f, ImGuiColorEditFlags_NoInputs);
                break;
            }
            default:
            {
                result.handled = false;
                break;
            }
            }
            return result;
        }
    } // namespace

    float ToFloat(double v)
    {
        return static_cast<float>(std::clamp(v, -static_cast<double>(FLT_MAX), static_cast<double>(FLT_MAX)));
    }

    int ToInt(double v)
    {
        return static_cast<int>(std::clamp(v, static_cast<double>(INT_MIN), static_cast<double>(INT_MAX)));
    }

    void ShowTooltip(const std::string &help)
    {
        if (help.empty() || !ImGui::IsItemHovered())
        {
            return;
        }
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * TOOLTIP_WRAP_EM);
        ImGui::TextUnformatted(help.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    WidgetResult DrawFieldWidget(const WidgetSpec &spec, FieldValue &edited, const FieldValue &shown)
    {
        const PanelField &field = *spec.field;
        WidgetResult result;
        if (field.readOnly)
        {
            ImGui::Text("%s: %d", spec.label, edited.i);
            result.handled = true;
            return result;
        }
        if (spec.compact)
        {
            return DrawCompact(spec, edited);
        }
        result.handled = true;
        switch (field.type)
        {
        case PanelType::BOOL:
        {
            result.changed = ImGui::Checkbox(spec.label, &edited.b);
            break;
        }
        case PanelType::ENUM:
        {
            result.changed = DrawEnum(spec, edited);
            break;
        }
        case PanelType::INT:
        case PanelType::UINT:
        {
            result.changed = DrawInteger(spec, edited);
            break;
        }
        case PanelType::FLOAT:
        {
            result.changed = DrawScalar(spec, edited, shown);
            break;
        }
        case PanelType::VEC2:
        case PanelType::VEC3:
        case PanelType::VEC4:
        {
            result = DrawVectorOrColor(spec, edited);
            break;
        }
        default:
        {
            result.handled = false;
            break;
        }
        }
        return result;
    }

    FieldValue MergeEdit(const PanelField &field, const FieldValue &base, const FieldValue &initial,
                         const FieldValue &edited)
    {
        FieldValue out = base;
        switch (field.type)
        {
        case PanelType::BOOL:
        {
            out.b = edited.b;
            break;
        }
        case PanelType::ENUM:
        case PanelType::INT:
        case PanelType::UINT:
        {
            out.i = edited.i;
            break;
        }
        case PanelType::FLOAT:
        {
            out.f[0] = std::clamp(edited.f[0], ToFloat(field.min), ToFloat(field.max));
            break;
        }
        default:
        {
            FieldValue clamped = edited;
            ClampComponents(field, clamped);
            const int n = ComponentCount(field.type);
            for (int c = 0; c < n; ++c)
            {
                if (edited.f[c] != initial.f[c])
                {
                    out.f[c] = clamped.f[c];
                }
            }
            break;
        }
        }
        return out;
    }
} // namespace DemoCommon
