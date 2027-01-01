#include "spotlight-tools.h"
#include "shape-rect-model.h"

#include "imgui.h"

namespace DemoCommon
{
    namespace
    {
        /// Value of a field by table id, false when the backend has none.
        bool Read(FieldBackend &backend, int id, const PanelIndex &index, FieldValue &out)
        {
            const PanelField *field = backend.FindField(id);
            return field != nullptr && backend.GetValue(*field, index, out);
        }

        void Write(FieldBackend &backend, int id, const PanelIndex &index, const FieldValue &value)
        {
            const PanelField *field = backend.FindField(id);
            if (field != nullptr)
            {
                backend.SetValue(*field, index, value);
            }
        }

        /// Copy one rect field across to a clip-area field (same type).
        void Copy(FieldBackend &backend, int fromId, const PanelIndex &from, int toId)
        {
            FieldValue value;
            if (Read(backend, fromId, from, value))
            {
                Write(backend, toId, PanelIndex(), value);
            }
        }
    } // namespace

    void DrawSpotlightTools(FieldBackend &backend, int rect)
    {
        if (!ImGui::CollapsingHeader("Spotlight tools"))
        {
            return;
        }

        // The rect's outline is its shape's: copy that shape once into the clip
        // area (the clip itself can follow a shape for good - Clip Follows Shape).
        PanelIndex rectIndex;
        rectIndex.item = ShapeSlotOfRect(backend, rect);
        const std::string copyLabel = "Copy " + GetShapeName(backend, rectIndex.item) + " to clip area###copyShape";
        if (ImGui::Button(copyLabel.c_str()))
        {
            Copy(backend, PanelFieldId::SHAPE_GEOMETRY_POSITION, rectIndex, PanelFieldId::CLIP_AREA_POSITION);
            Copy(backend, PanelFieldId::SHAPE_GEOMETRY_WIDTH, rectIndex, PanelFieldId::CLIP_AREA_WIDTH);
            Copy(backend, PanelFieldId::SHAPE_GEOMETRY_HEIGHT, rectIndex, PanelFieldId::CLIP_AREA_HEIGHT);
            Copy(backend, PanelFieldId::SHAPE_GEOMETRY_CORNER_RADIUS, rectIndex,
                 PanelFieldId::CLIP_AREA_CORNER_RADIUS);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("copy once; tick Clip Follows Shape (Spotlight) to follow it");

        PanelCollection lamps;
        const int count = backend.GetCollection(PanelCollectionId::LAMPS, lamps)
                              ? backend.GetCount(PanelCollectionId::LAMPS, PanelIndex())
                              : 0;
        bool anyClipped = false;
        bool anyClippedDrawn = false;
        for (int i = 0; i < count; ++i)
        {
            PanelIndex lamp;
            lamp.item = i;
            FieldValue clipped;
            FieldValue enabled;
            FieldValue intensity;
            if (!Read(backend, PanelFieldId::LAMP_CLIPPED, lamp, clipped) || !clipped.b)
            {
                continue;
            }
            anyClipped = true;
            // The library's own test: a lamp that draws, within its ceiling.
            if (i < lamps.cap && Read(backend, PanelFieldId::LAMP_ENABLE, lamp, enabled) && enabled.b &&
                Read(backend, PanelFieldId::LAMP_INTENSITY, lamp, intensity) && intensity.f[0] > 0.0f)
            {
                anyClippedDrawn = true;
            }
        }

        FieldValue scale;
        if (anyClippedDrawn && Read(backend, PanelFieldId::SPOTLIGHT_RESOLUTION_SCALE, PanelIndex(), scale) &&
            scale.f[0] < 1.0f)
        {
            ImGui::TextDisabled("Resolution scale is held at 1.0: a clipped lamp is enabled.");
        }

        FieldValue mode;
        FieldValue width;
        FieldValue height;
        if (anyClipped && Read(backend, PanelFieldId::CLIP_AREA_MODE, PanelIndex(), mode) && mode.i == 0 &&
            Read(backend, PanelFieldId::CLIP_AREA_WIDTH, PanelIndex(), width) &&
            Read(backend, PanelFieldId::CLIP_AREA_HEIGHT, PanelIndex(), height) &&
            (width.f[0] <= 0.0f || height.f[0] <= 0.0f))
        {
            ImGui::TextDisabled("Zero-size clip area: every clipped lamp draws nothing.");
        }
        ImGui::TextDisabled("Positions are app coords (0,0 = top-left); lamps do not follow a shape.");
    }
} // namespace DemoCommon
