#include "config-field-backend.h"

#include "panel-field.h"

#include <cstring>

namespace
{
    using namespace DemoCommon;
    using EdgeLighting::FieldCollection;
    using EdgeLighting::FieldId;
    using EdgeLighting::FieldType;

    // The panel's numbers are the table's: pin the ones the shared tools use.
    static_assert(PanelFieldId::SHAPE_ID == static_cast<int>(FieldId::SHAPE_ID), "");
    static_assert(PanelFieldId::SHAPE_GEOMETRY_WIDTH == static_cast<int>(FieldId::SHAPE_GEOMETRY_WIDTH), "");
    static_assert(PanelFieldId::SHAPE_GEOMETRY_HEIGHT == static_cast<int>(FieldId::SHAPE_GEOMETRY_HEIGHT), "");
    static_assert(PanelFieldId::SHAPE_GEOMETRY_POSITION == static_cast<int>(FieldId::SHAPE_GEOMETRY_POSITION), "");
    static_assert(PanelFieldId::SHAPE_GEOMETRY_CORNER_RADIUS ==
                      static_cast<int>(FieldId::SHAPE_GEOMETRY_CORNER_RADIUS), "");
    static_assert(PanelFieldId::RECT_SHAPE_ID == static_cast<int>(FieldId::NEON_RECT_SHAPE_ID), "");
    static_assert(PanelFieldId::DEBUG_OPAQUE_ONLY == static_cast<int>(FieldId::DEBUG_OPAQUE_ONLY), "");
    static_assert(PanelFieldId::SPOTLIGHT_RESOLUTION_SCALE == static_cast<int>(FieldId::SPOTLIGHT_RESOLUTION_SCALE), "");
    static_assert(PanelFieldId::CLIP_AREA_POSITION == static_cast<int>(FieldId::SPOTLIGHT_CLIP_AREA_POSITION), "");
    static_assert(PanelFieldId::CLIP_AREA_WIDTH == static_cast<int>(FieldId::SPOTLIGHT_CLIP_AREA_WIDTH), "");
    static_assert(PanelFieldId::CLIP_AREA_HEIGHT == static_cast<int>(FieldId::SPOTLIGHT_CLIP_AREA_HEIGHT), "");
    static_assert(PanelFieldId::CLIP_AREA_CORNER_RADIUS ==
                      static_cast<int>(FieldId::SPOTLIGHT_CLIP_AREA_CORNER_RADIUS), "");
    static_assert(PanelFieldId::CLIP_AREA_MODE == static_cast<int>(FieldId::SPOTLIGHT_CLIP_AREA_MODE), "");
    static_assert(PanelFieldId::LAMP_INTENSITY == static_cast<int>(FieldId::SPOTLIGHT_LAMP_INTENSITY), "");
    static_assert(PanelFieldId::LAMP_ENABLE == static_cast<int>(FieldId::SPOTLIGHT_LAMP_ENABLE), "");
    static_assert(PanelFieldId::LAMP_CLIPPED == static_cast<int>(FieldId::SPOTLIGHT_LAMP_CLIPPED), "");

    static_assert(PanelFieldId::NEON_ENABLE == static_cast<int>(FieldId::NEON_ENABLE), "");
    static_assert(PanelFieldId::RECT_OPAQUE_MODE == static_cast<int>(FieldId::NEON_RECT_OPAQUE_MODE), "");
    static_assert(PanelFieldId::RECT_STOP_POSITION == static_cast<int>(FieldId::NEON_RECT_STOP_POSITION), "");
    static_assert(PanelFieldId::ARC_LENGTH == static_cast<int>(FieldId::NEON_RECT_ARC_LENGTH), "");
    static_assert(PanelFieldId::ARC_STOP_POSITION == static_cast<int>(FieldId::NEON_RECT_ARC_STOP_POSITION), "");
    static_assert(PanelFieldId::SEGMENT_POSITION == static_cast<int>(FieldId::NEON_RECT_SEGMENT_POSITION), "");
    static_assert(PanelFieldId::SEGMENT_LENGTH == static_cast<int>(FieldId::NEON_RECT_SEGMENT_LENGTH), "");
    static_assert(PanelFieldId::SEGMENT_BOOST == static_cast<int>(FieldId::NEON_RECT_SEGMENT_BOOST), "");
    static_assert(PanelFieldId::SEGMENT_STOP_POSITION == static_cast<int>(FieldId::NEON_RECT_SEGMENT_STOP_POSITION), "");
    static_assert(PanelFieldId::DEBUG_SHARED_BUFFER_INSET_SIZE == static_cast<int>(FieldId::DEBUG_SHARED_BUFFER_INSET_SIZE), "");
    static_assert(PanelFieldId::LAMP_POSITION == static_cast<int>(FieldId::SPOTLIGHT_LAMP_POSITION), "");
    static_assert(PanelFieldId::LAMP_ANGLE == static_cast<int>(FieldId::SPOTLIGHT_LAMP_ANGLE), "");
    static_assert(PanelFieldId::SHAPE_GLOW_SIDE == static_cast<int>(FieldId::SHAPE_GLOW_SIDE), "");
    static_assert(PanelFieldId::RECT_INSIDE_CUTOFF_ENABLE == static_cast<int>(FieldId::NEON_RECT_INSIDE_CUTOFF_ENABLE), "");
    static_assert(PanelFieldId::RECT_OUTSIDE_CUTOFF_ENABLE == static_cast<int>(FieldId::NEON_RECT_OUTSIDE_CUTOFF_ENABLE), "");
    static_assert(PanelFieldId::LAMP_TINT == static_cast<int>(FieldId::SPOTLIGHT_LAMP_TINT), "");
    static_assert(PanelFieldId::SHAPE_ENABLE == static_cast<int>(FieldId::SHAPE_ENABLE), "");
    static_assert(PanelFieldId::RECT_ENABLE == static_cast<int>(FieldId::NEON_RECT_ENABLE), "");
    static_assert(PanelFieldId::DEBUG_ENABLE == static_cast<int>(FieldId::DEBUG_ENABLE), "");
    static_assert(PanelFieldId::DEBUG_SHOW_WIREFRAME == static_cast<int>(FieldId::DEBUG_SHOW_WIREFRAME), "");
    static_assert(PanelFieldId::DEBUG_SHAPE == static_cast<int>(FieldId::DEBUG_SHAPE), "");
    static_assert(PanelFieldId::DEBUG_RECT == static_cast<int>(FieldId::DEBUG_RECT), "");
    static_assert(PanelFieldId::DROPLETS_ENABLE == static_cast<int>(FieldId::DROPLETS_ENABLE), "");
    static_assert(PanelFieldId::DROPLETS_FOLLOW_SHAPE == static_cast<int>(FieldId::DROPLETS_FOLLOW_SHAPE), "");
    static_assert(PanelFieldId::LENS_FLARE_ENABLE == static_cast<int>(FieldId::LENS_FLARE_ENABLE), "");
    static_assert(PanelFieldId::LENS_FLARE_FOLLOW_SHAPE == static_cast<int>(FieldId::LENS_FLARE_FOLLOW_SHAPE), "");
    static_assert(PanelFieldId::SPOTLIGHT_ENABLE == static_cast<int>(FieldId::SPOTLIGHT_ENABLE), "");
    static_assert(PanelFieldId::SPOTLIGHT_CLIP_FOLLOWS_SHAPE == static_cast<int>(FieldId::SPOTLIGHT_CLIP_FOLLOWS_SHAPE), "");
    static_assert(PanelFieldId::SPOTLIGHT_CLIP_SHAPE == static_cast<int>(FieldId::SPOTLIGHT_CLIP_SHAPE), "");

    // Enum parity, panel against table.
    static_assert(static_cast<int>(PanelType::ENUM) == static_cast<int>(FieldType::ENUM), "");
    static_assert(static_cast<int>(PanelType::VEC4) == static_cast<int>(FieldType::VEC4), "");
    static_assert(static_cast<int>(PanelCollectionId::LAMPS) == static_cast<int>(FieldCollection::LAMPS), "");
    static_assert(static_cast<int>(PanelCollectionId::SHAPES) == static_cast<int>(FieldCollection::SHAPES), "");
    static_assert(static_cast<int>(PanelHint::APP_POSITION) ==
                      static_cast<int>(EdgeLighting::FieldHint::APP_POSITION), "");

    EdgeLighting::FieldIndex ToIndex(const PanelIndex &index)
    {
        EdgeLighting::FieldIndex out;
        out.rect = index.rect;
        out.item = index.item;
        out.stop = index.stop;
        return out;
    }
} // namespace

ConfigFieldBackend::ConfigFieldBackend()
{
    size_t count = 0;
    const EdgeLighting::FieldDescriptor *table = EdgeLighting::GetFieldDescriptors(count);
    mFields.reserve(count);
    mDescriptors.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        const EdgeLighting::FieldDescriptor &d = table[i];
        PanelField field;
        field.id = static_cast<int>(d.id);
        field.path = d.path;
        field.type = static_cast<PanelType>(static_cast<int>(d.type));
        field.collection = static_cast<PanelCollectionId>(static_cast<int>(d.collection));
        field.min = d.min;
        field.max = d.max;
        field.softMin = d.softMin;
        field.softMax = d.softMax;
        field.enumCount = d.enumCount;
        for (int v = 0; d.enumNames != nullptr && v < d.enumCount; ++v)
        {
            field.enumNames.push_back(d.enumNames[v]);
        }
        field.readOnly = d.readOnly;
        field.hint = static_cast<PanelHint>(static_cast<int>(d.hint));
        field.help = d.help;
        mFields.push_back(field);
        mDescriptors.push_back(&d);
    }
}

void ConfigFieldBackend::Bind(EdgeLighting::Config *edited, const EdgeLighting::Config *active,
                              float viewportWidth, float viewportHeight)
{
    mEdited = edited;
    mActive = active;
    mViewportWidth = viewportWidth;
    mViewportHeight = viewportHeight;
}

int ConfigFieldBackend::GetFieldCount() const
{
    return static_cast<int>(mFields.size());
}

const PanelField &ConfigFieldBackend::GetField(int i) const
{
    return mFields[static_cast<size_t>(i)];
}

bool ConfigFieldBackend::GetCollection(PanelCollectionId id, PanelCollection &out) const
{
    const EdgeLighting::CollectionInfo *info =
        EdgeLighting::GetCollectionInfo(static_cast<FieldCollection>(static_cast<int>(id)));
    if (info == nullptr)
    {
        return false;
    }
    out.id = id;
    out.cap = info->cap;
    out.usesRect = info->usesRect;
    out.usesItem = info->usesItem;
    return true;
}

bool ConfigFieldBackend::read(const EdgeLighting::FieldDescriptor &descriptor, const EdgeLighting::Config &config,
                              const PanelIndex &index, FieldValue &out)
{
    const void *p = descriptor.locateConst(config, ToIndex(index));
    if (p == nullptr)
    {
        return false;
    }
    switch (descriptor.type)
    {
    case FieldType::BOOL:
    {
        out.b = *static_cast<const bool *>(p);
        break;
    }
    case FieldType::INT:
    case FieldType::ENUM:
    {
        out.i = *static_cast<const int *>(p);
        break;
    }
    case FieldType::UINT:
    {
        out.i = static_cast<int>(*static_cast<const uint32_t *>(p));
        break;
    }
    case FieldType::FLOAT:
    case FieldType::VEC2:
    case FieldType::VEC3:
    case FieldType::VEC4:
    {
        // glm vectors are tightly packed floats.
        std::memcpy(out.f, p, sizeof(float) * static_cast<size_t>(ComponentCount(static_cast<PanelType>(
                                                                       static_cast<int>(descriptor.type)))));
        break;
    }
    }
    return true;
}

bool ConfigFieldBackend::GetValue(const PanelField &field, const PanelIndex &index, FieldValue &out)
{
    const size_t i = static_cast<size_t>(&field - mFields.data());
    return mEdited != nullptr && read(*mDescriptors[i], *mEdited, index, out);
}

bool ConfigFieldBackend::GetDisplayValue(const PanelField &field, const PanelIndex &index, FieldValue &out)
{
    const size_t i = static_cast<size_t>(&field - mFields.data());
    if (mActive != nullptr && read(*mDescriptors[i], *mActive, index, out))
    {
        return true;
    }
    return GetValue(field, index, out);
}

bool ConfigFieldBackend::SetValue(const PanelField &field, const PanelIndex &index, const FieldValue &value)
{
    const size_t i = static_cast<size_t>(&field - mFields.data());
    const EdgeLighting::FieldDescriptor &d = *mDescriptors[i];
    void *p = mEdited != nullptr ? d.locate(*mEdited, ToIndex(index)) : nullptr;
    if (p == nullptr)
    {
        return false;
    }
    switch (d.type)
    {
    case FieldType::BOOL:
    {
        *static_cast<bool *>(p) = value.b;
        break;
    }
    case FieldType::INT:
    case FieldType::ENUM:
    {
        *static_cast<int *>(p) = value.i;
        break;
    }
    case FieldType::UINT:
    {
        *static_cast<uint32_t *>(p) = static_cast<uint32_t>(value.i);
        break;
    }
    case FieldType::FLOAT:
    case FieldType::VEC2:
    case FieldType::VEC3:
    case FieldType::VEC4:
    {
        std::memcpy(p, value.f, sizeof(float) * static_cast<size_t>(ComponentCount(field.type)));
        break;
    }
    }
    return true;
}

int ConfigFieldBackend::GetCount(PanelCollectionId id, const PanelIndex &parent)
{
    const EdgeLighting::CollectionInfo *info =
        EdgeLighting::GetCollectionInfo(static_cast<FieldCollection>(static_cast<int>(id)));
    if (info == nullptr || mEdited == nullptr)
    {
        return -1;
    }
    return info->count(*mEdited, ToIndex(parent));
}

bool ConfigFieldBackend::CanResize(PanelCollectionId id) const
{
    (void)id;
    return true;
}

bool ConfigFieldBackend::Resize(PanelCollectionId id, const PanelIndex &parent, int n)
{
    const EdgeLighting::CollectionInfo *info =
        EdgeLighting::GetCollectionInfo(static_cast<FieldCollection>(static_cast<int>(id)));
    return info != nullptr && mEdited != nullptr && info->resize(*mEdited, ToIndex(parent), n);
}

bool ConfigFieldBackend::Erase(PanelCollectionId id, const PanelIndex &parent, int index)
{
    const EdgeLighting::CollectionInfo *info =
        EdgeLighting::GetCollectionInfo(static_cast<FieldCollection>(static_cast<int>(id)));
    return info != nullptr && info->erase != nullptr && mEdited != nullptr && info->erase(*mEdited, ToIndex(parent), index);
}

void ConfigFieldBackend::GetViewportSize(float &width, float &height) const
{
    width = mViewportWidth;
    height = mViewportHeight;
}
