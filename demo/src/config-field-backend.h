#ifndef _EDGE_LIGHTING_DEMO_CONFIG_FIELD_BACKEND_H_
#define _EDGE_LIGHTING_DEMO_CONFIG_FIELD_BACKEND_H_

#include "config/config-fields.h"
#include "field-backend.h"

#include <vector>

/// The shared panel's backend over the C++ field table: every read and write
/// goes through a descriptor's locate on the Config the UI edits (the base
/// config, which the demo hands back to SetConfig). Every value is SHOWN from the
/// active config, so a widget follows what an animation is doing, while an
/// edit still lands in the base. Collection sizes come from the base (no
/// animation changes a size).
class ConfigFieldBackend : public DemoCommon::FieldBackend
{
public:
    ConfigFieldBackend();

    /// The config this frame's widgets edit, the active config the floats are
    /// shown from (may be null) and the viewport the positions slide over.
    void Bind(EdgeLighting::Config *edited, const EdgeLighting::Config *active, float viewportWidth,
              float viewportHeight);

    int GetFieldCount() const override;
    const DemoCommon::PanelField &GetField(int i) const override;
    bool GetCollection(DemoCommon::PanelCollectionId id, DemoCommon::PanelCollection &out) const override;
    bool GetValue(const DemoCommon::PanelField &field, const DemoCommon::PanelIndex &index,
                  DemoCommon::FieldValue &out) override;
    bool GetDisplayValue(const DemoCommon::PanelField &field, const DemoCommon::PanelIndex &index,
                         DemoCommon::FieldValue &out) override;
    bool SetValue(const DemoCommon::PanelField &field, const DemoCommon::PanelIndex &index,
                  const DemoCommon::FieldValue &value) override;
    int GetCount(DemoCommon::PanelCollectionId id, const DemoCommon::PanelIndex &parent) override;
    bool CanResize(DemoCommon::PanelCollectionId id) const override;
    bool Resize(DemoCommon::PanelCollectionId id, const DemoCommon::PanelIndex &parent, int n) override;
    bool Erase(DemoCommon::PanelCollectionId id, const DemoCommon::PanelIndex &parent, int index) override;
    void GetViewportSize(float &width, float &height) const override;

private:
    static bool read(const EdgeLighting::FieldDescriptor &descriptor, const EdgeLighting::Config &config,
                     const DemoCommon::PanelIndex &index, DemoCommon::FieldValue &out);

private:
    std::vector<DemoCommon::PanelField> mFields;
    std::vector<const EdgeLighting::FieldDescriptor *> mDescriptors; ///< Parallel to mFields
    EdgeLighting::Config *mEdited = nullptr;
    const EdgeLighting::Config *mActive = nullptr;
    float mViewportWidth = 0.0f;
    float mViewportHeight = 0.0f;
};

#endif // _EDGE_LIGHTING_DEMO_CONFIG_FIELD_BACKEND_H_
