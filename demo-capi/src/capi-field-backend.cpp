#include "capi-field-backend.h"

#include "layer-order-panel.h"
#include "panel-field.h"

namespace
{
    using namespace DemoCommon;

    // The panel's numbers are the table's: pin the ones the shared tools use.
    static_assert(PanelFieldId::SHAPE_ID == EL_CFG_SHAPE_ID, "");
    static_assert(PanelFieldId::SHAPE_GEOMETRY_WIDTH == EL_CFG_SHAPE_GEOMETRY_WIDTH, "");
    static_assert(PanelFieldId::SHAPE_GEOMETRY_HEIGHT == EL_CFG_SHAPE_GEOMETRY_HEIGHT, "");
    static_assert(PanelFieldId::SHAPE_GEOMETRY_POSITION == EL_CFG_SHAPE_GEOMETRY_POSITION, "");
    static_assert(PanelFieldId::SHAPE_GEOMETRY_CORNER_RADIUS == EL_CFG_SHAPE_GEOMETRY_CORNER_RADIUS, "");
    static_assert(PanelFieldId::RECT_SHAPE_ID == EL_CFG_NEON_RECT_SHAPE_ID, "");
    static_assert(PanelFieldId::DEBUG_OPAQUE_ONLY == EL_CFG_DEBUG_OPAQUE_ONLY, "");
    static_assert(PanelFieldId::SPOTLIGHT_RESOLUTION_SCALE == EL_CFG_SPOTLIGHT_RESOLUTION_SCALE, "");
    static_assert(PanelFieldId::CLIP_AREA_POSITION == EL_CFG_SPOTLIGHT_CLIP_AREA_POSITION, "");
    static_assert(PanelFieldId::CLIP_AREA_WIDTH == EL_CFG_SPOTLIGHT_CLIP_AREA_WIDTH, "");
    static_assert(PanelFieldId::CLIP_AREA_HEIGHT == EL_CFG_SPOTLIGHT_CLIP_AREA_HEIGHT, "");
    static_assert(PanelFieldId::CLIP_AREA_CORNER_RADIUS == EL_CFG_SPOTLIGHT_CLIP_AREA_CORNER_RADIUS, "");
    static_assert(PanelFieldId::CLIP_AREA_MODE == EL_CFG_SPOTLIGHT_CLIP_AREA_MODE, "");
    static_assert(PanelFieldId::LAMP_INTENSITY == EL_CFG_SPOTLIGHT_LAMP_INTENSITY, "");
    static_assert(PanelFieldId::LAMP_ENABLE == EL_CFG_SPOTLIGHT_LAMP_ENABLE, "");
    static_assert(PanelFieldId::LAMP_CLIPPED == EL_CFG_SPOTLIGHT_LAMP_CLIPPED, "");

    static_assert(PanelFieldId::NEON_ENABLE == EL_CFG_NEON_ENABLE, "");
    static_assert(PanelFieldId::RECT_OPAQUE_MODE == EL_CFG_NEON_RECT_OPAQUE_MODE, "");
    static_assert(PanelFieldId::RECT_STOP_POSITION == EL_CFG_NEON_RECT_STOP_POSITION, "");
    static_assert(PanelFieldId::ARC_LENGTH == EL_CFG_NEON_RECT_ARC_LENGTH, "");
    static_assert(PanelFieldId::ARC_STOP_POSITION == EL_CFG_NEON_RECT_ARC_STOP_POSITION, "");
    static_assert(PanelFieldId::SEGMENT_POSITION == EL_CFG_NEON_RECT_SEGMENT_POSITION, "");
    static_assert(PanelFieldId::SEGMENT_LENGTH == EL_CFG_NEON_RECT_SEGMENT_LENGTH, "");
    static_assert(PanelFieldId::SEGMENT_BOOST == EL_CFG_NEON_RECT_SEGMENT_BOOST, "");
    static_assert(PanelFieldId::SEGMENT_STOP_POSITION == EL_CFG_NEON_RECT_SEGMENT_STOP_POSITION, "");
    static_assert(PanelFieldId::DEBUG_SHARED_BUFFER_INSET_SIZE == EL_CFG_DEBUG_SHARED_BUFFER_INSET_SIZE, "");
    static_assert(PanelFieldId::LAMP_POSITION == EL_CFG_SPOTLIGHT_LAMP_POSITION, "");
    static_assert(PanelFieldId::LAMP_ANGLE == EL_CFG_SPOTLIGHT_LAMP_ANGLE, "");
    static_assert(PanelFieldId::SHAPE_GLOW_SIDE == EL_CFG_SHAPE_GLOW_SIDE, "");
    static_assert(PanelFieldId::RECT_INSIDE_CUTOFF_ENABLE == EL_CFG_NEON_RECT_INSIDE_CUTOFF_ENABLE, "");
    static_assert(PanelFieldId::RECT_OUTSIDE_CUTOFF_ENABLE == EL_CFG_NEON_RECT_OUTSIDE_CUTOFF_ENABLE, "");
    static_assert(PanelFieldId::LAMP_TINT == EL_CFG_SPOTLIGHT_LAMP_TINT, "");

    // Enum parity, panel against the ABI.
    static_assert(static_cast<int>(PanelType::ENUM) == EL_FIELD_TYPE_ENUM, "");
    static_assert(static_cast<int>(PanelType::VEC4) == EL_FIELD_TYPE_VEC4, "");
    static_assert(static_cast<int>(PanelCollectionId::LAMPS) == EL_COLLECTION_LAMPS, "");
    static_assert(static_cast<int>(PanelCollectionId::SHAPES) == EL_COLLECTION_SHAPES, "");
    static_assert(static_cast<int>(PanelHint::APP_POSITION) == EL_FIELD_HINT_APP_POSITION, "");
    static_assert(LayerBit::NEON == EL_RENDERER_NEON, "");
    static_assert(LayerBit::DROPLETS == EL_RENDERER_DROPLETS, "");
    static_assert(LayerBit::LENS_FLARE == EL_RENDERER_LENS_FLARE, "");
    static_assert(LayerBit::SPOTLIGHT == EL_RENDERER_SPOTLIGHT, "");
    static_assert(LayerBit::DEBUG_OVERLAYS == EL_RENDERER_DEBUG, "");

    /// The C ABI addresses neon rect 0 only.
    el_field_index_t ToIndex(const PanelIndex &index)
    {
        return el_field_index_t{0, index.item, index.stop};
    }
} // namespace

CapiFieldBackend::CapiFieldBackend()
{
    int32_t count = 0;
    el_field_count(&count);
    for (int32_t i = 0; i < count; ++i)
    {
        int32_t id = 0;
        el_field_info_t info = {};
        if (el_field_at(i, &id) != EL_SUCCESS || el_field_info(id, &info) != EL_SUCCESS)
        {
            continue;
        }
        PanelField field;
        field.id = id;
        field.path = info.path;
        field.type = static_cast<PanelType>(info.type);
        field.collection = static_cast<PanelCollectionId>(info.collection);
        field.min = info.min;
        field.max = info.max;
        field.softMin = info.softMin;
        field.softMax = info.softMax;
        field.enumCount = info.enumCount;
        for (int32_t v = 0; v < info.enumCount; ++v)
        {
            const char *name = "";
            el_field_enum_name(id, v, &name);
            field.enumNames.push_back(name);
        }
        field.readOnly = info.readOnly != 0;
        field.hint = static_cast<PanelHint>(info.hint);
        field.help = info.help != nullptr ? info.help : "";
        mFields.push_back(field);
    }
}

void CapiFieldBackend::Bind(el_effect_handle_t effect, float viewportWidth, float viewportHeight)
{
    mEffect = effect;
    mViewportWidth = viewportWidth;
    mViewportHeight = viewportHeight;
}

int CapiFieldBackend::GetFieldCount() const
{
    return static_cast<int>(mFields.size());
}

const PanelField &CapiFieldBackend::GetField(int i) const
{
    return mFields[static_cast<size_t>(i)];
}

bool CapiFieldBackend::GetCollection(PanelCollectionId id, PanelCollection &out) const
{
    el_collection_info_t info = {};
    if (el_collection_info(static_cast<int32_t>(id), &info) != EL_SUCCESS)
    {
        return false;
    }
    out.id = id;
    out.cap = info.cap;
    out.usesRect = info.usesRect != 0;
    out.usesItem = info.usesItem != 0;
    return true;
}

bool CapiFieldBackend::GetValue(const PanelField &field, const PanelIndex &index, FieldValue &out)
{
    const el_field_index_t at = ToIndex(index);
    switch (field.type)
    {
    case PanelType::BOOL:
    {
        el_bool_t v = 0;
        const bool ok = el_effect_get_bool(mEffect, field.id, &at, &v) == EL_SUCCESS;
        out.b = v != 0;
        return ok;
    }
    case PanelType::INT:
    case PanelType::UINT:
    case PanelType::ENUM:
    {
        return el_effect_get_i32(mEffect, field.id, &at, &out.i) == EL_SUCCESS;
    }
    case PanelType::FLOAT:
    {
        return el_effect_get_f32(mEffect, field.id, &at, &out.f[0]) == EL_SUCCESS;
    }
    case PanelType::VEC2:
    {
        return el_effect_get_vec2(mEffect, field.id, &at, out.f) == EL_SUCCESS;
    }
    case PanelType::VEC3:
    {
        return el_effect_get_vec3(mEffect, field.id, &at, out.f) == EL_SUCCESS;
    }
    case PanelType::VEC4:
    {
        return el_effect_get_vec4(mEffect, field.id, &at, out.f) == EL_SUCCESS;
    }
    }
    return false;
}

bool CapiFieldBackend::SetValue(const PanelField &field, const PanelIndex &index, const FieldValue &value)
{
    const el_field_index_t at = ToIndex(index);
    switch (field.type)
    {
    case PanelType::BOOL:
    {
        return el_effect_set_bool(mEffect, field.id, &at, value.b ? 1 : 0) == EL_SUCCESS;
    }
    case PanelType::INT:
    case PanelType::UINT:
    case PanelType::ENUM:
    {
        return el_effect_set_i32(mEffect, field.id, &at, value.i) == EL_SUCCESS;
    }
    case PanelType::FLOAT:
    {
        return el_effect_set_f32(mEffect, field.id, &at, value.f[0]) == EL_SUCCESS;
    }
    case PanelType::VEC2:
    {
        return el_effect_set_vec2(mEffect, field.id, &at, value.f) == EL_SUCCESS;
    }
    case PanelType::VEC3:
    {
        return el_effect_set_vec3(mEffect, field.id, &at, value.f) == EL_SUCCESS;
    }
    case PanelType::VEC4:
    {
        return el_effect_set_vec4(mEffect, field.id, &at, value.f) == EL_SUCCESS;
    }
    }
    return false;
}

int CapiFieldBackend::GetCount(PanelCollectionId id, const PanelIndex &parent)
{
    if (id == PanelCollectionId::NEON_RECTS)
    {
        return 1; // the C ABI addresses rect 0 only
    }
    const el_field_index_t at = ToIndex(parent);
    int32_t count = 0;
    if (el_effect_get_count(mEffect, static_cast<int32_t>(id), &at, &count) != EL_SUCCESS)
    {
        return -1;
    }
    return count;
}

bool CapiFieldBackend::CanResize(PanelCollectionId id) const
{
    return id != PanelCollectionId::NEON_RECTS;
}

bool CapiFieldBackend::Resize(PanelCollectionId id, const PanelIndex &parent, int n)
{
    const el_field_index_t at = ToIndex(parent);
    return el_effect_resize(mEffect, static_cast<int32_t>(id), &at, n) == EL_SUCCESS;
}

bool CapiFieldBackend::Erase(PanelCollectionId id, const PanelIndex &parent, int index)
{
    const el_field_index_t at = ToIndex(parent);
    return el_effect_erase(mEffect, static_cast<int32_t>(id), &at, index) == EL_SUCCESS;
}

void CapiFieldBackend::GetViewportSize(float &width, float &height) const
{
    width = mViewportWidth;
    height = mViewportHeight;
}
