// The lens flare's reuse key holds the whole LensFlareConfig by hand
// (AppendLensFlareConfig). This holds that list to the field table: for every
// leaf the table lists under lensFlare, a different value must change the key
// bytes, so a leaf added to the table and left out of the function fails here.
// No GL.
#include "config/config-fields.h"
#include "renderer/lens-flare/lens-flare-key.h"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace EdgeLighting;

namespace
{
    PassKey KeyOf(const LensFlareConfig &flare)
    {
        PassKey key;
        AppendLensFlareConfig(key, flare);
        return key;
    }

    /// A different value for component @p c of the leaf at @p leaf, in place.
    /// Never the same bits: a bool flips, an enum steps, a number moves by 0.37
    /// (or, at the top of a bounded range, down by it).
    void Perturb(const FieldDescriptor &field, void *leaf, int component)
    {
        auto move = [&](float v)
        {
            const float up = v + 0.37f;
            return (up <= static_cast<float>(field.max)) ? up : v - 0.37f;
        };
        switch (field.type)
        {
        case FieldType::BOOL:
        {
            bool *p = static_cast<bool *>(leaf);
            *p = !*p;
            break;
        }
        case FieldType::INT:
        {
            int *p = static_cast<int *>(leaf);
            *p += 1;
            break;
        }
        case FieldType::UINT:
        {
            uint32_t *p = static_cast<uint32_t *>(leaf);
            *p += 1;
            break;
        }
        case FieldType::FLOAT:
        {
            float *p = static_cast<float *>(leaf);
            *p = move(*p);
            break;
        }
        case FieldType::VEC2:
        case FieldType::VEC3:
        case FieldType::VEC4:
        {
            float *p = static_cast<float *>(leaf) + component;
            *p = move(*p);
            break;
        }
        case FieldType::ENUM:
        {
            int *p = static_cast<int *>(leaf);
            *p = (*p + 1) % (field.enumCount > 0 ? field.enumCount : 1);
            break;
        }
        }
    }

    int Components(FieldType type)
    {
        switch (type)
        {
        case FieldType::VEC2:
        {
            return 2;
        }
        case FieldType::VEC3:
        {
            return 3;
        }
        case FieldType::VEC4:
        {
            return 4;
        }
        default:
        {
            return 1;
        }
        }
    }
}

TEST(LensFlareKeyTest, EveryTableLeafMovesTheKey)
{
    size_t count = 0;
    const FieldDescriptor *fields = GetFieldDescriptors(count);
    int leaves = 0;
    std::vector<std::string> unkeyed;
    for (size_t i = 0; i < count; ++i)
    {
        const FieldDescriptor &field = fields[i];
        if (field.owner != FieldOwner::LENS_FLARE)
        {
            continue;
        }
        ++leaves;
        for (int c = 0; c < Components(field.type); ++c)
        {
            LensFlareConfig base;
            LensFlareConfig changed = base;
            // locateIn reads the leaf of a LensFlareConfig; the const view is
            // the same address as the object's own member.
            void *leaf = const_cast<void *>(field.locateIn(&changed));
            ASSERT_NE(leaf, nullptr) << field.path;
            Perturb(field, leaf, c);
            if (KeyOf(base) == KeyOf(changed))
            {
                unkeyed.push_back(std::string(field.path) + "[" + std::to_string(c) + "]");
            }
        }
    }
    // The table must have been found: a rename of the owner would otherwise
    // make this test vacuous.
    EXPECT_GE(leaves, 16);
    for (const std::string &name : unkeyed)
    {
        ADD_FAILURE() << name << " does not move the lens flare's reuse key";
    }
}

TEST(LensFlareKeyTest, EqualConfigsGiveEqualKeys)
{
    LensFlareConfig a;
    LensFlareConfig b;
    EXPECT_EQ(KeyOf(a), KeyOf(b));
    a.intensity = 2.0f;
    EXPECT_NE(KeyOf(a), KeyOf(b));
}
