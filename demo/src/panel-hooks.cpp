#include "panel-hooks.h"
#include "shape-rect-panel.h"

#include "imgui.h"

#include <algorithm>

namespace DemoCommon
{
    namespace
    {
        /// Perimeter fraction a new arc covers.
        constexpr float SEEDED_ARC_LENGTH = 0.25f;
        /// Peak brightness of a new segment (the library's default is 0: invisible).
        constexpr float SEEDED_SEGMENT_BOOST = 4.0f;
        /// Where a new lamp sits relative to the target rect: centred, this far above its top edge.
        constexpr float SEEDED_LAMP_RISE = 60.0f;
        constexpr float SEEDED_LAMP_ANGLE = 90.0f;
        constexpr float BASE_STOP_SPACING = 0.1f;
        constexpr float OWN_STOP_SPACING = 0.25f;
        /// GlowSide's enumerators (the table's numbering).
        constexpr int GLOW_SIDE_INSIDE = 1;
        constexpr int GLOW_SIDE_OUTSIDE = 2;
        /// Below this many lamps a reduced spotlight scale costs more than it saves.
        constexpr int SCALE_PAYS_ABOVE_LAMPS = 6;

        bool Write(FieldBackend &backend, int id, const PanelIndex &index, const FieldValue &value)
        {
            const PanelField *field = backend.FindField(id);
            return field != nullptr && backend.SetValue(*field, index, value);
        }

        bool Read(FieldBackend &backend, int id, const PanelIndex &index, FieldValue &out)
        {
            const PanelField *field = backend.FindField(id);
            return field != nullptr && backend.GetValue(*field, index, out);
        }

        void WriteFloat(FieldBackend &backend, int id, const PanelIndex &index, float v)
        {
            FieldValue value;
            value.f[0] = v;
            Write(backend, id, index, value);
        }

        /// A stop a step past the one before it (the first one, a step past 0),
        /// clamped to the field's soft range.
        void SeedStop(FieldBackend &backend, int positionId, const PanelIndex &element, int previousCount,
                      float spacing)
        {
            const PanelField *field = backend.FindField(positionId);
            if (field == nullptr)
            {
                return;
            }
            float previousPosition = 0.0f;
            if (previousCount > 0)
            {
                PanelIndex before = element;
                before.stop = previousCount - 1;
                FieldValue prev;
                if (!Read(backend, positionId, before, prev))
                {
                    return;
                }
                previousPosition = prev.f[0];
            }
            WriteFloat(backend, positionId, element,
                       std::min(static_cast<float>(field->softMax), previousPosition + spacing));
        }

        /// Note under a glow cutoff's enable: glowSide already culls that side.
        void NoteSubsumedCutoff(FieldBackend &b, const PanelIndex &rect, int enableId, int sideCulled)
        {
            FieldValue side;
            FieldValue enabled;
            // The side is the shape's now: read it from the shape this rect is on.
            PanelIndex shape;
            shape.item = ShapeSlotOfRect(b, rect.rect);
            if (Read(b, enableId, rect, enabled) && enabled.b && Read(b, PanelFieldId::SHAPE_GLOW_SIDE, shape, side) &&
                side.i == sideCulled)
            {
                ImGui::TextDisabled("subsumed by the shape's Glow Side - no effect");
            }
        }

        /// Note under the spotlight scale: a lamp-count trap (skipped while a
        /// clipped lamp holds the scale at 1.0 - the tools say so).
        void NoteSpotlightScale(FieldBackend &b)
        {
            FieldValue scale;
            if (!Read(b, PanelFieldId::SPOTLIGHT_RESOLUTION_SCALE, PanelIndex(), scale) || scale.f[0] >= 1.0f)
            {
                return;
            }
            const int lamps = b.GetCount(PanelCollectionId::LAMPS, PanelIndex());
            for (int i = 0; i < lamps; ++i)
            {
                PanelIndex lamp;
                lamp.item = i;
                FieldValue clipped;
                FieldValue enable;
                FieldValue intensity;
                if (Read(b, PanelFieldId::LAMP_CLIPPED, lamp, clipped) && clipped.b &&
                    Read(b, PanelFieldId::LAMP_ENABLE, lamp, enable) && enable.b &&
                    Read(b, PanelFieldId::LAMP_INTENSITY, lamp, intensity) && intensity.f[0] > 0.0f)
                {
                    return;
                }
            }
            if (lamps >= 0 && lamps < SCALE_PAYS_ABOVE_LAMPS)
            {
                ImGui::TextDisabled("Below 1.0 costs more than it saves at this lamp count.");
            }
        }
    } // namespace

    void InstallPanelHooks(FieldPanel &panel, const std::function<int()> &targetRect)
    {
        InstallShapeRectHooks(panel);

        // The shapes follow the map drawn above the panel; every renderer comes
        // after them, bottom of the stack first, the debug overlays last.
        panel.SetHeaderGroups({{"", {"shapes"}},
                               {"Renderers", {"neon", "droplets", "lensFlare", "spotlight", "debug"}}});

        panel.SetAddSeed(PanelCollectionId::SEGMENTS, [](FieldBackend &b, const PanelIndex &e, int)
                         { WriteFloat(b, PanelFieldId::SEGMENT_BOOST, e, SEEDED_SEGMENT_BOOST); });
        panel.SetAddSeed(PanelCollectionId::ARCS, [](FieldBackend &b, const PanelIndex &e, int)
                         { WriteFloat(b, PanelFieldId::ARC_LENGTH, e, SEEDED_ARC_LENGTH); });
        panel.SetAddSeed(PanelCollectionId::LAMPS, [targetRect](FieldBackend &b, const PanelIndex &e, int)
                         {
            PanelIndex rect;
            rect.item = ShapeSlotOfRect(b, targetRect());
            FieldValue position;
            FieldValue width;
            if (Read(b, PanelFieldId::SHAPE_GEOMETRY_POSITION, rect, position) &&
                Read(b, PanelFieldId::SHAPE_GEOMETRY_WIDTH, rect, width))
            {
                FieldValue lamp;
                lamp.f[0] = position.f[0] + width.f[0] * 0.5f;
                lamp.f[1] = position.f[1] - SEEDED_LAMP_RISE;
                Write(b, PanelFieldId::LAMP_POSITION, e, lamp);
            }
            WriteFloat(b, PanelFieldId::LAMP_ANGLE, e, SEEDED_LAMP_ANGLE); });
        panel.SetAddSeed(PanelCollectionId::RECT_STOPS, [](FieldBackend &b, const PanelIndex &e, int n)
                         { SeedStop(b, PanelFieldId::RECT_STOP_POSITION, e, n, BASE_STOP_SPACING); });
        panel.SetAddSeed(PanelCollectionId::ARC_STOPS, [](FieldBackend &b, const PanelIndex &e, int n)
                         { SeedStop(b, PanelFieldId::ARC_STOP_POSITION, e, n, OWN_STOP_SPACING); });
        panel.SetAddSeed(PanelCollectionId::SEGMENT_STOPS, [](FieldBackend &b, const PanelIndex &e, int n)
                         { SeedStop(b, PanelFieldId::SEGMENT_STOP_POSITION, e, n, OWN_STOP_SPACING); });

        // Opaque Only does nothing without an opaque fill to keep.
        panel.SetNote(PanelFieldId::DEBUG_OPAQUE_ONLY, [targetRect](FieldBackend &b, const PanelIndex &)
                      {
            PanelIndex rect;
            rect.rect = targetRect();
            FieldValue mode;
            if (Read(b, PanelFieldId::RECT_OPAQUE_MODE, rect, mode) && mode.i == 0)
            {
                ImGui::TextDisabled("Opaque only needs an opaque mode other than None (Neon > Rects).");
            } });

        // The strip, the markers and the shared-buffer inset annotate the glow.
        panel.SetNote(PanelFieldId::DEBUG_SHARED_BUFFER_INSET_SIZE, [](FieldBackend &b, const PanelIndex &)
                      {
            FieldValue neon;
            FieldValue opaqueOnly;
            if (Read(b, PanelFieldId::NEON_ENABLE, PanelIndex(), neon) && !neon.b)
            {
                ImGui::TextDisabled("Neon is off - LUT / stops / shared buffer have nothing to show.");
            }
            else if (Read(b, PanelFieldId::DEBUG_OPAQUE_ONLY, PanelIndex(), opaqueOnly) && opaqueOnly.b)
            {
                ImGui::TextDisabled("Opaque only is on - LUT / stops / shared buffer suppressed.");
            } });

        panel.SetNote(PanelFieldId::RECT_INSIDE_CUTOFF_ENABLE, [](FieldBackend &b, const PanelIndex &rect)
                      { NoteSubsumedCutoff(b, rect, PanelFieldId::RECT_INSIDE_CUTOFF_ENABLE, GLOW_SIDE_OUTSIDE); });
        panel.SetNote(PanelFieldId::RECT_OUTSIDE_CUTOFF_ENABLE, [](FieldBackend &b, const PanelIndex &rect)
                      { NoteSubsumedCutoff(b, rect, PanelFieldId::RECT_OUTSIDE_CUTOFF_ENABLE, GLOW_SIDE_INSIDE); });
        panel.SetNote(PanelFieldId::SPOTLIGHT_RESOLUTION_SCALE,
                      [](FieldBackend &b, const PanelIndex &) { NoteSpotlightScale(b); });

        panel.SetNote(PanelFieldId::LAMP_TINT, [](FieldBackend &b, const PanelIndex &lamp)
                      {
            ImGui::PushID("resetTint");
            if (ImGui::SmallButton("Reset tint"))
            {
                FieldValue white;
                white.f[0] = white.f[1] = white.f[2] = 1.0f;
                Write(b, PanelFieldId::LAMP_TINT, lamp, white);
            }
            ImGui::PopID(); });
    }
} // namespace DemoCommon
