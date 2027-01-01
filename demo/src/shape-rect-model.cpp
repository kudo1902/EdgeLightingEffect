#include "shape-rect-model.h"

#include <algorithm>
#include <cstdio>

namespace DemoCommon
{
    namespace
    {
        bool Read(FieldBackend &backend, int id, const PanelIndex &index, FieldValue &out)
        {
            const PanelField *field = backend.FindField(id);
            return field != nullptr && backend.GetValue(*field, index, out);
        }

        /// A switch's value; one that is absent (-1) or unreadable does not hold its user off.
        bool IsOn(FieldBackend &backend, int id, const PanelIndex &index)
        {
            FieldValue value;
            return id < 0 || !Read(backend, id, index, value) || value.b;
        }

        PanelIndex ShapeIndex(int slot)
        {
            PanelIndex index;
            index.item = slot;
            return index;
        }

        PanelIndex RectIndex(int rect)
        {
            PanelIndex index;
            index.rect = rect;
            return index;
        }
    } // namespace

    const std::vector<ShapeReference> &GetShapeReferences()
    {
        static const std::vector<ShapeReference> REFERENCES = {
            {PanelFieldId::RECT_SHAPE_ID, "Shape", nullptr, PanelFieldId::RECT_ENABLE, -1},
            {PanelFieldId::DEBUG_SHAPE, "Wireframe around", "Debug wireframe", PanelFieldId::DEBUG_ENABLE,
             PanelFieldId::DEBUG_SHOW_WIREFRAME},
            {PanelFieldId::DROPLETS_FOLLOW_SHAPE, "Follow shape", "Droplets", PanelFieldId::DROPLETS_ENABLE, -1},
            {PanelFieldId::LENS_FLARE_FOLLOW_SHAPE, "Follow shape", "Lens flare", PanelFieldId::LENS_FLARE_ENABLE, -1},
            {PanelFieldId::SPOTLIGHT_CLIP_SHAPE, "Clip shape", "Spotlight clip", PanelFieldId::SPOTLIGHT_ENABLE,
             PanelFieldId::SPOTLIGHT_CLIP_FOLLOWS_SHAPE}};
        return REFERENCES;
    }

    std::string GetShapeName(FieldBackend &backend, int slot)
    {
        FieldValue id;
        if (!Read(backend, PanelFieldId::SHAPE_ID, ShapeIndex(slot), id))
        {
            return "No shape";
        }
        return "Shape " + std::to_string(id.i);
    }

    std::string GetShapeLabel(FieldBackend &backend, int slot)
    {
        std::string label = GetShapeName(backend, slot);
        const PanelIndex index = ShapeIndex(slot);
        FieldValue width;
        FieldValue height;
        if (Read(backend, PanelFieldId::SHAPE_GEOMETRY_WIDTH, index, width) &&
            Read(backend, PanelFieldId::SHAPE_GEOMETRY_HEIGHT, index, height))
        {
            char size[64];
            std::snprintf(size, sizeof(size), " - %.0f x %.0f", static_cast<double>(width.f[0]),
                          static_cast<double>(height.f[0]));
            label += size;
        }
        if (!IsOn(backend, PanelFieldId::SHAPE_ENABLE, index))
        {
            label += " (off)";
        }
        return label;
    }

    std::string GetRectName(int rect)
    {
        return "Rect " + std::to_string(rect);
    }

    std::string GetRectLabel(FieldBackend &backend, int rect)
    {
        std::string label = GetRectName(rect) + " - on " + GetShapeName(backend, ShapeSlotOfRect(backend, rect));
        if (!IsOn(backend, PanelFieldId::RECT_ENABLE, RectIndex(rect)))
        {
            label += " (off)";
        }
        return label;
    }

    std::vector<ShapeUse> GetShapeUses(FieldBackend &backend, int slot)
    {
        std::vector<ShapeUse> uses;
        const int rects = backend.GetCount(PanelCollectionId::NEON_RECTS, PanelIndex());
        for (int rect = 0; rect < rects; ++rect)
        {
            if (ShapeSlotOfRect(backend, rect) == slot)
            {
                uses.push_back({rect, GetRectName(rect), IsOn(backend, PanelFieldId::RECT_ENABLE, RectIndex(rect))});
            }
        }
        for (const ShapeReference &reference : GetShapeReferences())
        {
            FieldValue id;
            if (reference.user == nullptr || !Read(backend, reference.fieldId, PanelIndex(), id) ||
                ShapeSlotOfId(backend, id.i) != slot)
            {
                continue;
            }
            const bool isOn = IsOn(backend, reference.enableId, PanelIndex()) &&
                              IsOn(backend, reference.secondEnableId, PanelIndex());
            uses.push_back({-1, reference.user, isOn});
        }
        return uses;
    }

    int GetAnnotatedRect(FieldBackend &backend)
    {
        const int count = backend.GetCount(PanelCollectionId::NEON_RECTS, PanelIndex());
        FieldValue rect;
        if (count <= 0 || !Read(backend, PanelFieldId::DEBUG_RECT, PanelIndex(), rect))
        {
            return -1;
        }
        return std::min(std::max(rect.i, 0), count - 1);
    }
} // namespace DemoCommon
