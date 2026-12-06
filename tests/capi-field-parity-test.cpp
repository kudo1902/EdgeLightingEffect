// The C ABI's field enumeration against the C++ field table (B3): the enumerators
// themselves are pinned by static_asserts in lib/capi/capi-internal.h; this holds
// the COUNT (an enumerator or table row added without its twin), the order and the
// metadata el_field_info hands out. Calls only the introspection exports, which
// need no effect and no GL.
#include "core/config-fields.h"

#include "edge-lighting-capi.h"

#include <gtest/gtest.h>

#include <cstddef>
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
        EXPECT_STREQ(info.help, table[i].help) << table[i].path;
        EXPECT_EQ(static_cast<int>(info.hint), static_cast<int>(table[i].hint)) << table[i].path;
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

TEST(CapiFieldParityTest, FieldInfoLayoutIsAsDocumented)
{
    // The offsets el-field.h documents for P-Invoke hosts (64-bit).
    if (sizeof(void *) != 8)
    {
        GTEST_SKIP() << "the documented offsets are for a 64-bit target";
    }
    EXPECT_EQ(sizeof(el_field_info_t), 72u);
    EXPECT_EQ(offsetof(el_field_info_t, path), 0u);
    EXPECT_EQ(offsetof(el_field_info_t, type), 8u);
    EXPECT_EQ(offsetof(el_field_info_t, collection), 12u);
    EXPECT_EQ(offsetof(el_field_info_t, min), 16u);
    EXPECT_EQ(offsetof(el_field_info_t, max), 24u);
    EXPECT_EQ(offsetof(el_field_info_t, softMin), 32u);
    EXPECT_EQ(offsetof(el_field_info_t, softMax), 40u);
    EXPECT_EQ(offsetof(el_field_info_t, enumCount), 48u);
    EXPECT_EQ(offsetof(el_field_info_t, readOnly), 52u);
    EXPECT_EQ(offsetof(el_field_info_t, help), 56u);
    EXPECT_EQ(offsetof(el_field_info_t, hint), 64u);
}

TEST(CapiFieldParityTest, EnumNamesAreTheTablesAndRefusalsLeaveTheOutputAlone)
{
    size_t count = 0;
    const FieldDescriptor *table = GetFieldDescriptors(count);
    for (size_t i = 0; i < count; ++i)
    {
        const int32_t field = static_cast<int32_t>(table[i].id);
        const char *name = "untouched";
        if (table[i].type != FieldType::ENUM)
        {
            EXPECT_EQ(el_field_enum_name(field, 0, &name), EL_ERROR_TYPE_MISMATCH) << table[i].path;
            EXPECT_STREQ(name, "untouched") << table[i].path;
            continue;
        }
        for (int v = 0; v < table[i].enumCount; ++v)
        {
            name = nullptr;
            ASSERT_EQ(el_field_enum_name(field, v, &name), EL_SUCCESS) << table[i].path << " " << v;
            EXPECT_STREQ(name, table[i].enumNames[v]) << table[i].path << " " << v;
        }
        name = "untouched";
        EXPECT_EQ(el_field_enum_name(field, -1, &name), EL_ERROR_OUT_OF_RANGE) << table[i].path;
        EXPECT_EQ(el_field_enum_name(field, table[i].enumCount, &name), EL_ERROR_OUT_OF_RANGE) << table[i].path;
        EXPECT_STREQ(name, "untouched") << table[i].path;
    }
    const char *name = "untouched";
    EXPECT_EQ(el_field_enum_name(99999, 0, &name), EL_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(el_field_enum_name(-1, 0, &name), EL_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(el_field_enum_name(EL_CFG_NEON_RECT_GEOMETRY_WINDING, 0, nullptr), EL_ERROR_INVALID_PARAMETER);
    EXPECT_STREQ(name, "untouched");
}
