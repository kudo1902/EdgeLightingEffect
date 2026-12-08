#ifndef _EDGE_LIGHTING_CAPI_DEMO_CAPI_FIELD_BACKEND_H_
#define _EDGE_LIGHTING_CAPI_DEMO_CAPI_FIELD_BACKEND_H_

#include "edge-lighting-capi.h"
#include "field-backend.h"

#include <vector>

/// The shared panel's backend over the C ABI alone: the table comes from
/// el_field_info / el_field_enum_name / el_collection_info, every read and
/// write is an el_effect_get_* / set_* call on the staging config (reaching the
/// effect in el_effect_update), sizes are el_effect_get_count / el_effect_resize.
/// The C ABI addresses neon rect 0 only, so the rect collection reads as one
/// element and is not resizable.
class CapiFieldBackend : public DemoCommon::FieldBackend
{
public:
    CapiFieldBackend();

    /// The effect this frame's widgets edit and the viewport the positions slide over.
    void Bind(el_effect_handle_t effect, float viewportWidth, float viewportHeight);

    int GetFieldCount() const override;
    const DemoCommon::PanelField &GetField(int i) const override;
    bool GetCollection(DemoCommon::PanelCollectionId id, DemoCommon::PanelCollection &out) const override;
    bool GetValue(const DemoCommon::PanelField &field, const DemoCommon::PanelIndex &index,
                  DemoCommon::FieldValue &out) override;
    bool SetValue(const DemoCommon::PanelField &field, const DemoCommon::PanelIndex &index,
                  const DemoCommon::FieldValue &value) override;
    int GetCount(DemoCommon::PanelCollectionId id, const DemoCommon::PanelIndex &parent) override;
    bool CanResize(DemoCommon::PanelCollectionId id) const override;
    bool Resize(DemoCommon::PanelCollectionId id, const DemoCommon::PanelIndex &parent, int n) override;
    bool Erase(DemoCommon::PanelCollectionId id, const DemoCommon::PanelIndex &parent, int index) override;
    void GetViewportSize(float &width, float &height) const override;

private:
    std::vector<DemoCommon::PanelField> mFields;
    el_effect_handle_t mEffect = nullptr;
    float mViewportWidth = 0.0f;
    float mViewportHeight = 0.0f;
};

#endif // _EDGE_LIGHTING_CAPI_DEMO_CAPI_FIELD_BACKEND_H_
