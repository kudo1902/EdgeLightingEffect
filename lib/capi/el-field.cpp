#include "capi-internal.h"

#include <climits>
#include <cstdint>
#include <cstring>

// ==========================================================================
// The generic field surface (el-field.h). Every refusal is decided here, from
// the C++ field table's descriptor (core/config-fields.h) - there is no
// per-field code in this file.
// ==========================================================================

namespace
{
    using EdgeLighting::CollectionInfo;
    using EdgeLighting::Config;
    using EdgeLighting::FieldCollection;
    using EdgeLighting::FieldDescriptor;
    using EdgeLighting::FieldId;
    using EdgeLighting::FieldIndex;
    using EdgeLighting::FieldType;

    // ----------------------------------------------------------------------
    // THE DECISION that the C ABI addresses the first neon rect only
    // (CLAUDE.md, "The C ABI addresses the first neon rect only"; the
    // multi-rect C entry points were removed on 2026-12-05 until the feature
    // settles). Both halves of it live here and nowhere else, so lifting it is
    // an edit of these two functions:
    //   - which rect indices are addressable, and
    //   - whether the rect group itself can be resized.
    // ----------------------------------------------------------------------
    bool IsRectAddressable(int32_t rect)
    {
        return rect == 0;
    }

    bool IsResizable(FieldCollection collection)
    {
        // NEON_RECTS: one rect (the decision above). PRESERVED_SEGMENTS: the
        // pool is id-managed by el_effect_acquire/release_preserved_segment.
        return collection != FieldCollection::NEON_RECTS && collection != FieldCollection::PRESERVED_SEGMENTS;
    }

    // Which indices of a FieldIndex a field of @p collection reads, and which
    // one is the element's own (the one checked against the vector's size).
    struct Uses
    {
        bool rect;
        bool item;
        bool stop;
    };

    Uses UsesOf(FieldCollection collection)
    {
        switch (collection)
        {
        case FieldCollection::NONE:
        {
            return {false, false, false};
        }
        case FieldCollection::NEON_RECTS:
        {
            return {true, false, false};
        }
        case FieldCollection::ARCS:
        case FieldCollection::SEGMENTS:
        case FieldCollection::PRESERVED_SEGMENTS:
        {
            return {true, true, false};
        }
        case FieldCollection::RECT_STOPS:
        {
            return {true, false, true};
        }
        case FieldCollection::ARC_STOPS:
        case FieldCollection::SEGMENT_STOPS:
        case FieldCollection::PRESERVED_STOPS:
        {
            return {true, true, true};
        }
        case FieldCollection::LAMPS:
        {
            return {false, true, false};
        }
        }
        return {false, false, false};
    }

    /// The index that picks an element of @p collection's own vector.
    int32_t ElementIndexOf(FieldCollection collection, const el_field_index_t &index)
    {
        switch (collection)
        {
        case FieldCollection::NEON_RECTS:
        {
            return index.rect;
        }
        case FieldCollection::RECT_STOPS:
        case FieldCollection::ARC_STOPS:
        case FieldCollection::SEGMENT_STOPS:
        case FieldCollection::PRESERVED_STOPS:
        {
            return index.stop;
        }
        case FieldCollection::NONE:
        case FieldCollection::ARCS:
        case FieldCollection::SEGMENTS:
        case FieldCollection::PRESERVED_SEGMENTS:
        case FieldCollection::LAMPS:
        {
            return index.item;
        }
        }
        return 0;
    }

    /// Negative, then rect-0-only, for every index the collection reads.
    el_result_e CheckIndexShape(FieldCollection collection, const el_field_index_t &index, const char *fn)
    {
        const Uses uses = UsesOf(collection);
        if ((uses.rect && index.rect < 0) || (uses.item && index.item < 0) || (uses.stop && index.stop < 0))
        {
            LOG_E("%s: negative index (rect=%d item=%d stop=%d)", fn, index.rect, index.item, index.stop);
            return EL_ERROR_INVALID_PARAMETER;
        }
        if (uses.rect && !IsRectAddressable(index.rect))
        {
            LOG_E("%s: rect %d: the C ABI addresses only the first neon rect", fn, index.rect);
            return EL_ERROR_NOT_SUPPORTED;
        }
        return EL_SUCCESS;
    }

    /// The parent indices of a collection (what get_count / resize read): negative,
    /// then the rect-0-only decision. The element's own index is not read.
    el_result_e CheckParentShape(const CollectionInfo &info, const el_field_index_t &parent, const char *fn)
    {
        if ((info.usesRect && parent.rect < 0) || (info.usesItem && parent.item < 0))
        {
            LOG_E("%s: negative parent index (rect=%d item=%d)", fn, parent.rect, parent.item);
            return EL_ERROR_INVALID_PARAMETER;
        }
        if (info.usesRect && !IsRectAddressable(parent.rect))
        {
            LOG_E("%s: rect %d: the C ABI addresses only the first neon rect", fn, parent.rect);
            return EL_ERROR_NOT_SUPPORTED;
        }
        return EL_SUCCESS;
    }

    FieldIndex ToFieldIndex(const el_field_index_t &index)
    {
        FieldIndex out;
        out.rect = index.rect;
        out.item = index.item;
        out.stop = index.stop;
        return out;
    }

    const el_field_index_t ZERO_INDEX = {0, 0, 0};

    bool ValidCollection(int32_t collection)
    {
        return collection > EL_COLLECTION_NONE && collection <= EL_COLLECTION_LAMPS;
    }

    /// Where a field lives once every check has passed.
    struct Resolved
    {
        const FieldDescriptor *descriptor = nullptr;
        void *address = nullptr;
    };

    /// The one entry check of every typed call: handle, field, type, indices.
    /// @p accepted is the set of types the call serves (an _i32 call serves
    /// INT, UINT and ENUM).
    el_result_e Resolve(el_effect_handle_t effect, int32_t field, const el_field_index_t *index,
                        FieldType accepted, bool alsoUintEnum, bool forWrite, const char *fn, Resolved &out)
    {
        VALIDATE_EFFECT_PTR(effect, fn);
        const FieldDescriptor *descriptor = nullptr;
        if (field >= 0 && field <= UINT16_MAX)
        {
            descriptor = EdgeLighting::FindField(static_cast<FieldId>(field));
        }
        if (!descriptor)
        {
            LOG_E("%s: unknown field %d", fn, field);
            return EL_ERROR_INVALID_PARAMETER;
        }
        const bool typeOk = alsoUintEnum
                                ? (descriptor->type == FieldType::INT || descriptor->type == FieldType::UINT ||
                                   descriptor->type == FieldType::ENUM)
                                : (descriptor->type == accepted);
        if (!typeOk)
        {
            LOG_E("%s: field %s is not of this call's type", fn, descriptor->path);
            return EL_ERROR_TYPE_MISMATCH;
        }

        if (!index && descriptor->collection != FieldCollection::NONE)
        {
            LOG_E("%s: a NULL index for %s, which sits in a collection", fn, descriptor->path);
            return EL_ERROR_INVALID_PARAMETER;
        }
        const el_field_index_t &idx = index ? *index : ZERO_INDEX;
        const el_result_e shape = CheckIndexShape(descriptor->collection, idx, fn);
        if (shape != EL_SUCCESS)
        {
            return shape;
        }
        if (descriptor->collection != FieldCollection::NONE)
        {
            const CollectionInfo *info = EdgeLighting::GetCollectionInfo(descriptor->collection);
            const int count = info ? info->count(effect->config, ToFieldIndex(idx)) : -1;
            if (count < 0 || ElementIndexOf(descriptor->collection, idx) >= count)
            {
                LOG_W("%s: index out of range for %s (count=%d)", fn, descriptor->path, count);
                return EL_ERROR_OUT_OF_RANGE;
            }
        }
        void *address = descriptor->locate(effect->config, ToFieldIndex(idx));
        if (!address)
        {
            LOG_W("%s: no element at the index for %s", fn, descriptor->path);
            return EL_ERROR_OUT_OF_RANGE;
        }
        if (forWrite && descriptor->readOnly)
        {
            LOG_E("%s: %s is identity the host never sets", fn, descriptor->path);
            return EL_ERROR_NOT_SUPPORTED;
        }
        out.descriptor = descriptor;
        out.address = address;
        return EL_SUCCESS;
    }

    bool InRange(const FieldDescriptor &d, double value)
    {
        return value >= d.min && value <= d.max;
    }

    /// Runs @p body, mapping a C++ exception to the ABI's codes.
    template <typename Body>
    el_result_e Guarded(const char *fn, Body body)
    {
        try
        {
            return body();
        }
        catch (const std::bad_alloc &e)
        {
            LOG_E("%s: out of memory: %s", fn, e.what());
            return EL_ERROR_OUT_OF_MEMORY;
        }
        catch (const std::exception &e)
        {
            LOG_E("%s: exception: %s", fn, e.what());
            return EL_ERROR_INVALID_PARAMETER;
        }
        catch (...)
        {
            // The ABI's generic code, as for any other C++ exception.
            LOG_E("%s: unknown exception", fn);
            return EL_ERROR_INVALID_PARAMETER;
        }
    }

    /// Whole-vector set: every component finite and in range, then one memcpy.
    el_result_e SetVec(el_effect_handle_t effect, int32_t field, const el_field_index_t *index,
                       const float *value, FieldType type, int components, const char *fn)
    {
        return Guarded(fn, [&]() -> el_result_e
        {
            Resolved r;
            const el_result_e result = Resolve(effect, field, index, type, false, true, fn, r);
            if (result != EL_SUCCESS)
            {
                return result;
            }
            VALIDATE_OUT_PTR(value, fn);
            for (int i = 0; i < components; ++i)
            {
                if (!std::isfinite(value[i]))
                {
                    LOG_E("%s: non-finite component %d for %s", fn, i, r.descriptor->path);
                    return EL_ERROR_INVALID_PARAMETER;
                }
            }
            for (int i = 0; i < components; ++i)
            {
                if (!InRange(*r.descriptor, value[i]))
                {
                    LOG_W("%s: component %d = %f outside [%g, %g] for %s", fn, i, (double)value[i],
                          r.descriptor->min, r.descriptor->max, r.descriptor->path);
                    return EL_ERROR_OUT_OF_RANGE;
                }
            }
            std::memcpy(r.address, value, sizeof(float) * static_cast<size_t>(components));
            return EL_SUCCESS;
        });
    }

    el_result_e GetVec(el_effect_handle_t effect, int32_t field, const el_field_index_t *index,
                       float *outValue, FieldType type, int components, const char *fn)
    {
        return Guarded(fn, [&]() -> el_result_e
        {
            Resolved r;
            const el_result_e result = Resolve(effect, field, index, type, false, false, fn, r);
            if (result != EL_SUCCESS)
            {
                return result;
            }
            VALIDATE_OUT_PTR(outValue, fn);
            std::memcpy(outValue, r.address, sizeof(float) * static_cast<size_t>(components));
            return EL_SUCCESS;
        });
    }

    static_assert(sizeof(glm::vec2) == 2 * sizeof(float) && sizeof(glm::vec3) == 3 * sizeof(float) &&
                      sizeof(glm::vec4) == 4 * sizeof(float),
                  "the vector fields are copied as tightly packed floats");
    static_assert(sizeof(bool) == 1, "a bool field is read and written as one byte");
}

// ==========================================================================
// Typed access
// ==========================================================================

el_result_e el_effect_set_bool(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, el_bool_t value)
{
    return Guarded("el_effect_set_bool", [&]() -> el_result_e
    {
        Resolved r;
        const el_result_e result = Resolve(effect, field, index, FieldType::BOOL, false, true, "el_effect_set_bool", r);
        if (result != EL_SUCCESS)
        {
            return result;
        }
        *static_cast<bool *>(r.address) = (value != 0);
        return EL_SUCCESS;
    });
}

el_result_e el_effect_get_bool(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, el_bool_t *outValue)
{
    return Guarded("el_effect_get_bool", [&]() -> el_result_e
    {
        Resolved r;
        const el_result_e result = Resolve(effect, field, index, FieldType::BOOL, false, false, "el_effect_get_bool", r);
        if (result != EL_SUCCESS)
        {
            return result;
        }
        VALIDATE_OUT_PTR(outValue, "el_effect_get_bool");
        *outValue = *static_cast<const bool *>(r.address) ? 1 : 0;
        return EL_SUCCESS;
    });
}

el_result_e el_effect_set_i32(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, int32_t value)
{
    return Guarded("el_effect_set_i32", [&]() -> el_result_e
    {
        Resolved r;
        const el_result_e result = Resolve(effect, field, index, FieldType::INT, true, true, "el_effect_set_i32", r);
        if (result != EL_SUCCESS)
        {
            return result;
        }
        const FieldDescriptor &d = *r.descriptor;
        // An ENUM's min / max are 0 .. enumCount - 1, so one range test serves all three.
        if (!InRange(d, static_cast<double>(value)))
        {
            LOG_W("el_effect_set_i32: %d outside [%g, %g] for %s", value, d.min, d.max, d.path);
            return EL_ERROR_OUT_OF_RANGE;
        }
        if (d.type == FieldType::UINT)
        {
            *static_cast<uint32_t *>(r.address) = static_cast<uint32_t>(value);
        }
        else
        {
            *static_cast<int32_t *>(r.address) = value;
        }
        return EL_SUCCESS;
    });
}

el_result_e el_effect_get_i32(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, int32_t *outValue)
{
    return Guarded("el_effect_get_i32", [&]() -> el_result_e
    {
        Resolved r;
        const el_result_e result = Resolve(effect, field, index, FieldType::INT, true, false, "el_effect_get_i32", r);
        if (result != EL_SUCCESS)
        {
            return result;
        }
        VALIDATE_OUT_PTR(outValue, "el_effect_get_i32");
        if (r.descriptor->type == FieldType::UINT)
        {
            const uint32_t stored = *static_cast<const uint32_t *>(r.address);
            if (stored > static_cast<uint32_t>(INT32_MAX))
            {
                LOG_W("el_effect_get_i32: %s holds %u, above INT32_MAX", r.descriptor->path, stored);
                return EL_ERROR_OUT_OF_RANGE;
            }
            *outValue = static_cast<int32_t>(stored);
        }
        else
        {
            *outValue = *static_cast<const int32_t *>(r.address);
        }
        return EL_SUCCESS;
    });
}

el_result_e el_effect_set_f32(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float value)
{
    return Guarded("el_effect_set_f32", [&]() -> el_result_e
    {
        Resolved r;
        const el_result_e result = Resolve(effect, field, index, FieldType::FLOAT, false, true, "el_effect_set_f32", r);
        if (result != EL_SUCCESS)
        {
            return result;
        }
        if (!std::isfinite(value))
        {
            LOG_E("el_effect_set_f32: non-finite value for %s", r.descriptor->path);
            return EL_ERROR_INVALID_PARAMETER;
        }
        if (!InRange(*r.descriptor, value))
        {
            LOG_W("el_effect_set_f32: %f outside [%g, %g] for %s", (double)value,
                  r.descriptor->min, r.descriptor->max, r.descriptor->path);
            return EL_ERROR_OUT_OF_RANGE;
        }
        *static_cast<float *>(r.address) = value;
        return EL_SUCCESS;
    });
}

el_result_e el_effect_get_f32(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float *outValue)
{
    return GetVec(effect, field, index, outValue, FieldType::FLOAT, 1, "el_effect_get_f32");
}

el_result_e el_effect_set_vec2(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, const float *value)
{
    return SetVec(effect, field, index, value, FieldType::VEC2, 2, "el_effect_set_vec2");
}

el_result_e el_effect_get_vec2(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float *outValue)
{
    return GetVec(effect, field, index, outValue, FieldType::VEC2, 2, "el_effect_get_vec2");
}

el_result_e el_effect_set_vec3(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, const float *value)
{
    return SetVec(effect, field, index, value, FieldType::VEC3, 3, "el_effect_set_vec3");
}

el_result_e el_effect_get_vec3(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float *outValue)
{
    return GetVec(effect, field, index, outValue, FieldType::VEC3, 3, "el_effect_get_vec3");
}

el_result_e el_effect_set_vec4(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, const float *value)
{
    return SetVec(effect, field, index, value, FieldType::VEC4, 4, "el_effect_set_vec4");
}

el_result_e el_effect_get_vec4(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float *outValue)
{
    return GetVec(effect, field, index, outValue, FieldType::VEC4, 4, "el_effect_get_vec4");
}

// ==========================================================================
// Collections
// ==========================================================================

el_result_e el_effect_get_count(el_effect_handle_t effect, int32_t collection, const el_field_index_t *parent, int32_t *outCount)
{
    const char *fn = "el_effect_get_count";
    return Guarded(fn, [&]() -> el_result_e
    {
        VALIDATE_EFFECT_PTR(effect, fn);
        VALIDATE_OUT_PTR(outCount, fn);
        if (!ValidCollection(collection))
        {
            LOG_E("%s: invalid collection %d", fn, collection);
            return EL_ERROR_INVALID_PARAMETER;
        }
        const FieldCollection which = static_cast<FieldCollection>(collection);
        const CollectionInfo *info = EdgeLighting::GetCollectionInfo(which);
        const el_field_index_t &shaped = parent ? *parent : ZERO_INDEX;
        const el_result_e shape = CheckParentShape(*info, shaped, fn);
        if (shape != EL_SUCCESS)
        {
            return shape;
        }
        const int count = info->count(effect->config, ToFieldIndex(shaped));
        if (count < 0)
        {
            LOG_W("%s: parent index out of range", fn);
            return EL_ERROR_OUT_OF_RANGE;
        }
        *outCount = count;
        return EL_SUCCESS;
    });
}

el_result_e el_effect_resize(el_effect_handle_t effect, int32_t collection, const el_field_index_t *parent, int32_t n)
{
    const char *fn = "el_effect_resize";
    return Guarded(fn, [&]() -> el_result_e
    {
        VALIDATE_EFFECT_PTR(effect, fn);
        if (!ValidCollection(collection))
        {
            LOG_E("%s: invalid collection %d", fn, collection);
            return EL_ERROR_INVALID_PARAMETER;
        }
        const FieldCollection which = static_cast<FieldCollection>(collection);
        if (!IsResizable(which))
        {
            LOG_E("%s: collection %d cannot be resized through the C ABI", fn, collection);
            return EL_ERROR_NOT_SUPPORTED;
        }
        const CollectionInfo *info = EdgeLighting::GetCollectionInfo(which);
        const el_field_index_t &shaped = parent ? *parent : ZERO_INDEX;
        const el_result_e shape = CheckParentShape(*info, shaped, fn);
        if (shape != EL_SUCCESS)
        {
            return shape;
        }
        if (n < 0)
        {
            LOG_E("%s: negative size %d", fn, n);
            return EL_ERROR_INVALID_PARAMETER;
        }
        if (n > info->cap)
        {
            LOG_W("%s: size %d above the cap %d of %s", fn, n, info->cap, info->name);
            return EL_ERROR_OUT_OF_RANGE;
        }
        if (!info->resize(effect->config, ToFieldIndex(shaped), n))
        {
            LOG_W("%s: parent index out of range for %s", fn, info->name);
            return EL_ERROR_OUT_OF_RANGE;
        }
        return EL_SUCCESS;
    });
}

el_result_e el_effect_erase(el_effect_handle_t effect, int32_t collection, const el_field_index_t *parent, int32_t index)
{
    const char *fn = "el_effect_erase";
    return Guarded(fn, [&]() -> el_result_e
    {
        VALIDATE_EFFECT_PTR(effect, fn);
        if (!ValidCollection(collection))
        {
            LOG_E("%s: invalid collection %d", fn, collection);
            return EL_ERROR_INVALID_PARAMETER;
        }
        const FieldCollection which = static_cast<FieldCollection>(collection);
        const CollectionInfo *info = EdgeLighting::GetCollectionInfo(which);
        if (!info->erase)
        {
            LOG_E("%s: collection %d cannot be edited through the C ABI", fn, collection);
            return EL_ERROR_NOT_SUPPORTED;
        }
        const el_field_index_t &shaped = parent ? *parent : ZERO_INDEX;
        const el_result_e shape = CheckParentShape(*info, shaped, fn);
        if (shape != EL_SUCCESS)
        {
            return shape;
        }
        if (index < 0)
        {
            LOG_E("%s: negative index %d", fn, index);
            return EL_ERROR_INVALID_PARAMETER;
        }
        if (!info->erase(effect->config, ToFieldIndex(shaped), index))
        {
            LOG_W("%s: index %d (or a parent index) out of range for %s", fn, index, info->name);
            return EL_ERROR_OUT_OF_RANGE;
        }
        return EL_SUCCESS;
    });
}

el_result_e el_effect_find_by_id(el_effect_handle_t effect, int32_t collection, const el_field_index_t *parent,
                                 uint32_t id, int32_t *outIndex)
{
    const char *fn = "el_effect_find_by_id";
    return Guarded(fn, [&]() -> el_result_e
    {
        VALIDATE_EFFECT_PTR(effect, fn);
        VALIDATE_OUT_PTR(outIndex, fn);
        if (!ValidCollection(collection))
        {
            LOG_E("%s: invalid collection %d", fn, collection);
            return EL_ERROR_INVALID_PARAMETER;
        }
        const CollectionInfo *info = EdgeLighting::GetCollectionInfo(static_cast<FieldCollection>(collection));
        if (!info->findById)
        {
            LOG_E("%s: the elements of collection %d carry no id", fn, collection);
            return EL_ERROR_NOT_SUPPORTED;
        }
        if (id == 0)
        {
            LOG_E("%s: id 0 means no identity and matches nothing", fn);
            return EL_ERROR_INVALID_PARAMETER;
        }
        const el_field_index_t &shaped = parent ? *parent : ZERO_INDEX;
        const el_result_e shape = CheckParentShape(*info, shaped, fn);
        if (shape != EL_SUCCESS)
        {
            return shape;
        }
        if (info->count(effect->config, ToFieldIndex(shaped)) < 0)
        {
            LOG_W("%s: parent index out of range for %s", fn, info->name);
            return EL_ERROR_OUT_OF_RANGE;
        }
        const int found = info->findById(effect->config, ToFieldIndex(shaped), id);
        if (found < 0)
        {
            LOG_W("%s: no element of %s carries id %u", fn, info->name, id);
            return EL_ERROR_OUT_OF_RANGE;
        }
        *outIndex = found;
        return EL_SUCCESS;
    });
}

// ==========================================================================
// Introspection
// ==========================================================================

el_result_e el_field_count(int32_t *outCount)
{
    VALIDATE_OUT_PTR(outCount, "el_field_count");
    size_t count = 0;
    EdgeLighting::GetFieldDescriptors(count);
    *outCount = static_cast<int32_t>(count);
    return EL_SUCCESS;
}

el_result_e el_field_at(int32_t i, int32_t *outField)
{
    VALIDATE_OUT_PTR(outField, "el_field_at");
    size_t count = 0;
    const FieldDescriptor *table = EdgeLighting::GetFieldDescriptors(count);
    if (i < 0 || static_cast<size_t>(i) >= count)
    {
        LOG_E("el_field_at: index %d out of range (count=%zu)", i, count);
        return EL_ERROR_INVALID_PARAMETER;
    }
    *outField = static_cast<int32_t>(table[i].id);
    return EL_SUCCESS;
}

el_result_e el_field_info(int32_t field, el_field_info_t *outInfo)
{
    VALIDATE_OUT_PTR(outInfo, "el_field_info");
    const FieldDescriptor *d = (field >= 0 && field <= UINT16_MAX)
                                   ? EdgeLighting::FindField(static_cast<FieldId>(field))
                                   : nullptr;
    if (!d)
    {
        LOG_E("el_field_info: unknown field %d", field);
        return EL_ERROR_INVALID_PARAMETER;
    }
    outInfo->path = d->path;
    outInfo->type = static_cast<int32_t>(d->type);
    outInfo->collection = static_cast<int32_t>(d->collection);
    outInfo->min = d->min;
    outInfo->max = d->max;
    outInfo->softMin = d->softMin;
    outInfo->softMax = d->softMax;
    outInfo->enumCount = d->enumCount;
    outInfo->readOnly = d->readOnly ? 1 : 0;
    outInfo->help = d->help;
    outInfo->hint = static_cast<int32_t>(d->hint);
    return EL_SUCCESS;
}

el_result_e el_field_enum_name(int32_t field, int32_t value, const char **outName)
{
    VALIDATE_OUT_PTR(outName, "el_field_enum_name");
    const FieldDescriptor *d = (field >= 0 && field <= UINT16_MAX)
                                   ? EdgeLighting::FindField(static_cast<FieldId>(field))
                                   : nullptr;
    if (!d)
    {
        LOG_E("el_field_enum_name: unknown field %d", field);
        return EL_ERROR_INVALID_PARAMETER;
    }
    if (d->type != FieldType::ENUM || !d->enumNames)
    {
        LOG_E("el_field_enum_name: field %s is not an enum", d->path);
        return EL_ERROR_TYPE_MISMATCH;
    }
    if (value < 0 || value >= d->enumCount)
    {
        LOG_W("el_field_enum_name: value %d outside 0 .. %d for %s", value, d->enumCount - 1, d->path);
        return EL_ERROR_OUT_OF_RANGE;
    }
    *outName = d->enumNames[value];
    return EL_SUCCESS;
}

el_result_e el_collection_info(int32_t collection, el_collection_info_t *outInfo)
{
    VALIDATE_OUT_PTR(outInfo, "el_collection_info");
    if (!ValidCollection(collection))
    {
        LOG_E("el_collection_info: invalid collection %d", collection);
        return EL_ERROR_INVALID_PARAMETER;
    }
    const CollectionInfo *info = EdgeLighting::GetCollectionInfo(static_cast<FieldCollection>(collection));
    outInfo->path = info->name;
    outInfo->usesRect = info->usesRect ? 1 : 0;
    outInfo->usesItem = info->usesItem ? 1 : 0;
    outInfo->cap = info->cap;
    outInfo->hasIds = info->findById ? 1 : 0;
    return EL_SUCCESS;
}

el_result_e el_field_check_index(const EdgeLighting::FieldDescriptor &descriptor,
                                 const el_field_index_t *index, const char *fn)
{
    if (!index && descriptor.collection != EdgeLighting::FieldCollection::NONE)
    {
        LOG_E("%s: a NULL index for %s, which sits in a collection", fn, descriptor.path);
        return EL_ERROR_INVALID_PARAMETER;
    }
    const el_field_index_t zero = {0, 0, 0};
    return CheckIndexShape(descriptor.collection, index ? *index : zero, fn);
}
