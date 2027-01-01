#ifndef _EDGE_LIGHTING_DEMO_FIELD_BACKEND_H_
#define _EDGE_LIGHTING_DEMO_FIELD_BACKEND_H_

#include "panel-field.h"

namespace DemoCommon
{
    /// What the shared panel needs from a demo: the table, typed access to the
    /// config the demo edits, and collection sizes. The C++ demo implements it
    /// over the C++ field table, so the panel itself never sees the library.
    class FieldBackend
    {
    public:
        virtual ~FieldBackend() = default;

        /// Number of fields; GetField(i) are in table order, stable for the
        /// backend's lifetime (the panel keeps pointers into them).
        virtual int GetFieldCount() const = 0;
        virtual const PanelField &GetField(int i) const = 0;

        /// False when the collection is unknown to the backend.
        virtual bool GetCollection(PanelCollectionId id, PanelCollection &out) const = 0;

        /// Read the value the edit controls hold. False when the read was refused
        /// (the panel then draws nothing for the field this frame).
        virtual bool GetValue(const PanelField &field, const PanelIndex &index, FieldValue &out) = 0;
        /// The value to SHOW: the animated one where the demo has one, else the
        /// edited one. A drag still edits (and is pinned to) the edited value.
        virtual bool GetDisplayValue(const PanelField &field, const PanelIndex &index, FieldValue &out)
        {
            return GetValue(field, index, out);
        }
        /// Write a value. The panel has already clamped it to the field's
        /// [min, max], so a backend is never handed one the table refuses.
        virtual bool SetValue(const PanelField &field, const PanelIndex &index, const FieldValue &value) = 0;

        /// Elements of a collection under @p parent, or -1 when it cannot be read.
        virtual int GetCount(PanelCollectionId id, const PanelIndex &parent) = 0;
        /// False for a collection the demo does not resize here (a host that
        /// addresses one rect).
        virtual bool CanResize(PanelCollectionId id) const = 0;
        virtual bool Resize(PanelCollectionId id, const PanelIndex &parent, int n) = 0;
        /// Remove element @p index of a collection, the later ones shifting down.
        /// The panel's per-element Remove calls this rather than copying the later
        /// elements down and shrinking: an arc's and a segment's id is read-only
        /// and must stay with its light, which a copy cannot do.
        virtual bool Erase(PanelCollectionId id, const PanelIndex &parent, int index) = 0;

        /// The size of the viewport the effect draws into, in the config's units
        /// (framebuffer pixels): the range an APP_POSITION slides over.
        virtual void GetViewportSize(float &width, float &height) const = 0;

        /// The field of table id @p id, or nullptr.
        const PanelField *FindField(int id) const
        {
            for (int i = 0; i < GetFieldCount(); ++i)
            {
                if (GetField(i).id == id)
                {
                    return &GetField(i);
                }
            }
            return nullptr;
        }
    };

    /// The slot in the shapes collection of the shape a reference holding @p id
    /// resolves to: 0, or an id no shape carries, is the first shape, slot 0.
    inline int ShapeSlotOfId(FieldBackend &backend, int id)
    {
        const PanelField *idField = backend.FindField(PanelFieldId::SHAPE_ID);
        if (idField == nullptr || id <= 0)
        {
            return 0;
        }
        const int count = backend.GetCount(PanelCollectionId::SHAPES, PanelIndex());
        for (int i = 0; i < count; ++i)
        {
            PanelIndex shape;
            shape.item = i;
            FieldValue shapeId;
            if (backend.GetValue(*idField, shape, shapeId) && shapeId.i == id)
            {
                return i;
            }
        }
        return 0;
    }

    /// The slot of the shape neon rect @p rect is drawn on. What every per-rect
    /// tool reads the rect's outline and glow side through.
    inline int ShapeSlotOfRect(FieldBackend &backend, int rect)
    {
        const PanelField *refField = backend.FindField(PanelFieldId::RECT_SHAPE_ID);
        PanelIndex rectIndex;
        rectIndex.rect = rect;
        FieldValue ref;
        if (refField == nullptr || !backend.GetValue(*refField, rectIndex, ref))
        {
            return 0;
        }
        return ShapeSlotOfId(backend, ref.i);
    }
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_FIELD_BACKEND_H_
