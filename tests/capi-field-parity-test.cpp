// The C ABI's field enumeration against the C++ field table (B3): the enumerators
// themselves are pinned by static_asserts in lib/capi/capi-internal.h; this holds
// the COUNT (an enumerator or table row added without its twin), the order and the
// metadata el_field_info hands out. Calls only the introspection exports, which
// need no effect and no GL.
#include "core/config-fields.h"

#include "edge-lighting-capi.h"

#include <gtest/gtest.h>

#include <cstring>

using namespace EdgeLighting;

TEST(CapiFieldParityTest, CountAndOrderMatchTheTable)
{
    size_t count = 0;
    const FieldDescriptor *table = GetFieldDescriptors(count);
    int32_t cCount = -1;
    ASSERT_EQ(el_field_count(&cCount), EL_SUCCESS);
    ASSERT_EQ(static_cast<size_t>(cCount), count);
    for (int32_t i = 0; i < cCount; ++i)
    {
        int32_t field;
        ASSERT_EQ(el_field_at(i, &field), EL_SUCCESS);
        EXPECT_EQ(field, static_cast<int>(table[i].id)) << table[i].path;
    }
    int32_t unused;
    EXPECT_EQ(el_field_at(-1, &unused), EL_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(el_field_at(cCount, &unused), EL_ERROR_INVALID_PARAMETER);
}

TEST(CapiFieldParityTest, FieldInfoIsTheDescriptor)
{
    size_t count = 0;
    const FieldDescriptor *table = GetFieldDescriptors(count);
    for (size_t i = 0; i < count; ++i)
    {
        el_field_info_t info;
        ASSERT_EQ(el_field_info(static_cast<int32_t>(table[i].id), &info), EL_SUCCESS);
        EXPECT_STREQ(info.path, table[i].path);
        EXPECT_EQ(static_cast<int>(info.type), static_cast<int>(table[i].type)) << table[i].path;
        EXPECT_EQ(static_cast<int>(info.collection), static_cast<int>(table[i].collection)) << table[i].path;
        EXPECT_EQ(info.min, table[i].min);
        EXPECT_EQ(info.max, table[i].max);
        EXPECT_EQ(info.softMin, table[i].softMin);
        EXPECT_EQ(info.softMax, table[i].softMax);
        EXPECT_EQ(info.enumCount, table[i].enumCount);
        EXPECT_EQ(info.readOnly != 0, table[i].readOnly) << table[i].path;
    }
    el_field_info_t info;
    EXPECT_EQ(el_field_info(-1, &info), EL_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(el_field_info(99999, &info), EL_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(el_field_info(EL_CFG_NEON_ENABLE, nullptr), EL_ERROR_INVALID_PARAMETER);
}

TEST(CapiFieldParityTest, CollectionInfoIsTheCollectionRow)
{
    for (int c = EL_COLLECTION_NEON_RECTS; c <= EL_COLLECTION_LAMPS; ++c)
    {
        el_collection_info_t info;
        ASSERT_EQ(el_collection_info(c, &info), EL_SUCCESS);
        const CollectionInfo *row = GetCollectionInfo(static_cast<FieldCollection>(c));
        ASSERT_NE(row, nullptr);
        EXPECT_STREQ(info.path, row->name);
        EXPECT_EQ(info.cap, row->cap);
        EXPECT_EQ(info.usesRect != 0, row->usesRect);
        EXPECT_EQ(info.usesItem != 0, row->usesItem);
    }
    el_collection_info_t info;
    EXPECT_EQ(el_collection_info(EL_COLLECTION_NONE, &info), EL_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(el_collection_info(10, &info), EL_ERROR_INVALID_PARAMETER);
}
