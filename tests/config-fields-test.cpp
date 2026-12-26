#include "config/config-fields.h"

#include "config/capacities.h" // SPOT_MAX_LAMPS

#include "util/light-ids.h"

#include <gtest/gtest.h>

#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <string>

using namespace EdgeLighting;

// ---------------------------------------------------------------------------
// First line of defence against R2's accepted gap (a member added without a
// descriptor).
//
// C++17 cannot enumerate a struct's members, so nothing proves the field table
// covers them. These sizes catch MOST additions: adding or removing a member of
// a Config sub-struct usually moves its size and stops the build here. The
// numbers are the layout of macOS arm64 (libc++), the only platform this
// repository builds (CLAUDE.md); another ABI may need its own numbers. A member
// that fits in existing padding does NOT trip them. The real check is the
// config-fields-completeness ctest (tools/check-config-fields.py), which
// compares the table to clang's record layouts of config.h.
// ---------------------------------------------------------------------------
#define FIELDS_TRIPWIRE_MESSAGE \
    "a member was added or removed: add or remove its FieldDescriptor, then update this size"
static_assert(sizeof(NeonConfig) == 32, FIELDS_TRIPWIRE_MESSAGE);
// 224 of table fields + the runtime colorTransition (40, outside the table; see
// RUNTIME_MEMBERS in tools/check-config-fields.py).
static_assert(sizeof(NeonRectConfig) == 240, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(RectGeometry) == 24, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(Shape) == 40, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(Cutoff) == 12, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(ColorStop) == 20, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(SegmentBoost) == 48, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(Arc) == 48, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(DebugConfig) == 40, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(DropletsConfig) == 44, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(LensFlareConfig) == 92, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(SpotlightConfig) == 72, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(SpotLight) == 64, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(ClipArea) == 28, FIELDS_TRIPWIRE_MESSAGE);
static_assert(sizeof(Config) == 304, FIELDS_TRIPWIRE_MESSAGE);

namespace
{
    constexpr int COLLECTION_SIZE = 2;

    /// Every collection holds @p size default-constructed elements.
    Config MakePopulatedConfig(int size = COLLECTION_SIZE)
    {
        const size_t COLLECTION_SIZE = static_cast<size_t>(size);
        Config config;
        config.neon.rects.resize(COLLECTION_SIZE);
        config.shapes.resize(COLLECTION_SIZE);
        for (NeonRectConfig &rect : config.neon.rects)
        {
            rect.colorStops.resize(COLLECTION_SIZE);
            rect.arcs.resize(COLLECTION_SIZE);
            for (Arc &arc : rect.arcs)
            {
                arc.colorStops.resize(COLLECTION_SIZE);
            }
            rect.segmentBoosts.resize(COLLECTION_SIZE);
            for (SegmentBoost &segment : rect.segmentBoosts)
            {
                segment.colorStops.resize(COLLECTION_SIZE);
            }
        }
        config.spotlight.lamps.resize(COLLECTION_SIZE);
        return config;
    }

    std::vector<FieldDescriptor> AllFields()
    {
        size_t count = 0;
        const FieldDescriptor *table = GetFieldDescriptors(count);
        return std::vector<FieldDescriptor>(table, table + count);
    }

    int ComponentCount(FieldType type)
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

    /// Reads a leaf as floats, one per component (bool / int / uint / enum
    /// converted), whatever its type.
    std::vector<float> ReadLeaf(const FieldDescriptor &field, void *leaf)
    {
        std::vector<float> values;
        switch (field.type)
        {
        case FieldType::BOOL:
        {
            values.push_back(*static_cast<bool *>(leaf) ? 1.0f : 0.0f);
            break;
        }
        case FieldType::INT:
        case FieldType::ENUM:
        {
            int value = 0;
            std::memcpy(&value, leaf, sizeof(value));
            values.push_back(static_cast<float>(value));
            break;
        }
        case FieldType::UINT:
        {
            values.push_back(static_cast<float>(*static_cast<uint32_t *>(leaf)));
            break;
        }
        default:
        {
            const float *components = static_cast<const float *>(leaf);
            for (int i = 0; i < ComponentCount(field.type); ++i)
            {
                values.push_back(components[i]);
            }
            break;
        }
        }
        return values;
    }

    /// Writes a leaf to a value that differs from the one it holds and lies in
    /// the field's valid domain.
    void ChangeLeaf(const FieldDescriptor &field, void *leaf, int onlyComponent = -1)
    {
        switch (field.type)
        {
        case FieldType::BOOL:
        {
            bool *value = static_cast<bool *>(leaf);
            *value = !*value;
            break;
        }
        case FieldType::INT:
        {
            int value = 0;
            std::memcpy(&value, leaf, sizeof(value));
            const int soft = static_cast<int>(field.softMax);
            value = (value != soft) ? soft : static_cast<int>(field.softMin);
            std::memcpy(leaf, &value, sizeof(value));
            break;
        }
        case FieldType::ENUM:
        {
            int value = 0;
            std::memcpy(&value, leaf, sizeof(value));
            value = (value + 1) % field.enumCount;
            std::memcpy(leaf, &value, sizeof(value));
            break;
        }
        case FieldType::UINT:
        {
            uint32_t *value = static_cast<uint32_t *>(leaf);
            *value += 1u;
            break;
        }
        default:
        {
            float *components = static_cast<float *>(leaf);
            const float candidate = (components[onlyComponent < 0 ? 0 : onlyComponent] != static_cast<float>(field.softMax))
                                        ? static_cast<float>(field.softMax)
                                        : static_cast<float>(field.softMin);
            for (int i = 0; i < ComponentCount(field.type); ++i)
            {
                if (onlyComponent < 0 || i == onlyComponent)
                {
                    components[i] = candidate;
                }
            }
            break;
        }
        }
    }

    /// The object that directly holds the leaf, found from the PATH (the part
    /// before the last '.') and walked by hand, independently of the table's
    /// locators.
    const void *OwnerObject(const Config &c, const std::string &path, const FieldIndex &idx)
    {
        const std::string holder = path.substr(0, path.rfind('.'));
        const size_t r = static_cast<size_t>(idx.rect);
        const size_t it = static_cast<size_t>(idx.item);
        const size_t st = static_cast<size_t>(idx.stop);
        if (holder == "neon")
        {
            return &c.neon;
        }
        if (holder == "debug")
        {
            return &c.debug;
        }
        if (holder == "droplets")
        {
            return &c.droplets;
        }
        if (holder == "lensFlare")
        {
            return &c.lensFlare;
        }
        if (holder == "spotlight")
        {
            return &c.spotlight;
        }
        if (holder == "spotlight.clipArea")
        {
            return &c.spotlight.clipArea;
        }
        if (holder == "spotlight.lamps[]")
        {
            return &c.spotlight.lamps[it];
        }
        const NeonRectConfig &rect = c.neon.rects[r];
        if (holder == "neon.rects[]")
        {
            return &rect;
        }
        if (holder == "shapes[]")
        {
            return &c.shapes[it];
        }
        if (holder == "shapes[].geometry")
        {
            return &c.shapes[it].geometry;
        }
        if (holder == "neon.rects[].opaqueInsideCutoff")
        {
            return &rect.opaqueInsideCutoff;
        }
        if (holder == "neon.rects[].opaqueOutsideCutoff")
        {
            return &rect.opaqueOutsideCutoff;
        }
        if (holder == "neon.rects[].insideCutoff")
        {
            return &rect.insideCutoff;
        }
        if (holder == "neon.rects[].outsideCutoff")
        {
            return &rect.outsideCutoff;
        }
        if (holder == "neon.rects[].colorStops[]")
        {
            return &rect.colorStops[st];
        }
        if (holder == "neon.rects[].arcs[]")
        {
            return &rect.arcs[it];
        }
        if (holder == "neon.rects[].arcs[].colorStops[]")
        {
            return &rect.arcs[it].colorStops[st];
        }
        if (holder == "neon.rects[].segmentBoosts[]")
        {
            return &rect.segmentBoosts[it];
        }
        if (holder == "neon.rects[].segmentBoosts[].colorStops[]")
        {
            return &rect.segmentBoosts[it].colorStops[st];
        }
        ADD_FAILURE() << "the test does not know the holder '" << holder << "' of " << path;
        return nullptr;
    }

    /// Whether two owner objects of the kind @p owner compare unequal.
    bool OwnersDiffer(FieldOwner owner, const void *a, const void *b)
    {
        switch (owner)
        {
        case FieldOwner::NEON:
        {
            return *static_cast<const NeonConfig *>(a) != *static_cast<const NeonConfig *>(b);
        }
        case FieldOwner::NEON_RECT:
        {
            return *static_cast<const NeonRectConfig *>(a) != *static_cast<const NeonRectConfig *>(b);
        }
        case FieldOwner::SHAPE:
        {
            return *static_cast<const Shape *>(a) != *static_cast<const Shape *>(b);
        }
        case FieldOwner::RECT_GEOMETRY:
        {
            return *static_cast<const RectGeometry *>(a) != *static_cast<const RectGeometry *>(b);
        }
        case FieldOwner::CUTOFF:
        {
            return *static_cast<const Cutoff *>(a) != *static_cast<const Cutoff *>(b);
        }
        case FieldOwner::COLOR_STOP:
        {
            return *static_cast<const ColorStop *>(a) != *static_cast<const ColorStop *>(b);
        }
        case FieldOwner::ARC:
        {
            return *static_cast<const Arc *>(a) != *static_cast<const Arc *>(b);
        }
        case FieldOwner::SEGMENT_BOOST:
        {
            return *static_cast<const SegmentBoost *>(a) != *static_cast<const SegmentBoost *>(b);
        }
        case FieldOwner::DEBUG_CONFIG:
        {
            return *static_cast<const DebugConfig *>(a) != *static_cast<const DebugConfig *>(b);
        }
        case FieldOwner::DROPLETS:
        {
            return *static_cast<const DropletsConfig *>(a) != *static_cast<const DropletsConfig *>(b);
        }
        case FieldOwner::LENS_FLARE:
        {
            return *static_cast<const LensFlareConfig *>(a) != *static_cast<const LensFlareConfig *>(b);
        }
        case FieldOwner::SPOTLIGHT:
        {
            return *static_cast<const SpotlightConfig *>(a) != *static_cast<const SpotlightConfig *>(b);
        }
        case FieldOwner::CLIP_AREA:
        {
            return *static_cast<const ClipArea *>(a) != *static_cast<const ClipArea *>(b);
        }
        case FieldOwner::SPOT_LIGHT:
        {
            return *static_cast<const SpotLight *>(a) != *static_cast<const SpotLight *>(b);
        }
        case FieldOwner::CONFIG:
        {
            return *static_cast<const Config *>(a) != *static_cast<const Config *>(b);
        }
        }
        return false;
    }

    /// The collection and the owner a path names, derived from the path text
    /// alone (the last "xxx[]" before the leaf; whose colorStops it is).
    FieldCollection CollectionOfPath(const std::string &path)
    {
        const std::string holder = path.substr(0, path.rfind('.'));
        const auto endsWith = [&](const char *suffix)
        {
            const std::string tail(suffix);
            return holder.size() >= tail.size() &&
                   holder.compare(holder.size() - tail.size(), tail.size(), tail) == 0;
        };
        if (endsWith("colorStops[]"))
        {
            if (endsWith("arcs[].colorStops[]"))
            {
                return FieldCollection::ARC_STOPS;
            }
            if (endsWith("segmentBoosts[].colorStops[]"))
            {
                return FieldCollection::SEGMENT_STOPS;
            }
            return FieldCollection::RECT_STOPS;
        }
        if (endsWith("lamps[]"))
        {
            return FieldCollection::LAMPS;
        }
        if (holder.compare(0, 8, "shapes[]") == 0)
        {
            return FieldCollection::SHAPES;
        }
        if (endsWith("arcs[]"))
        {
            return FieldCollection::ARCS;
        }
        if (endsWith("segmentBoosts[]"))
        {
            return FieldCollection::SEGMENTS;
        }
        if (holder.find("rects[]") != std::string::npos)
        {
            return FieldCollection::NEON_RECTS;
        }
        return FieldCollection::NONE;
    }

    FieldOwner OwnerOfPath(const std::string &path)
    {
        const std::string holder = path.substr(0, path.rfind('.'));
        const auto endsWith = [&](const char *suffix)
        {
            const std::string tail(suffix);
            return holder.size() >= tail.size() &&
                   holder.compare(holder.size() - tail.size(), tail.size(), tail) == 0;
        };
        if (endsWith("colorStops[]"))
        {
            return FieldOwner::COLOR_STOP;
        }
        if (endsWith("Cutoff"))
        {
            return FieldOwner::CUTOFF;
        }
        if (endsWith("geometry"))
        {
            return FieldOwner::RECT_GEOMETRY;
        }
        if (endsWith("arcs[]"))
        {
            return FieldOwner::ARC;
        }
        if (endsWith("segmentBoosts[]"))
        {
            return FieldOwner::SEGMENT_BOOST;
        }
        if (endsWith("rects[]"))
        {
            return FieldOwner::NEON_RECT;
        }
        if (holder == "shapes[]")
        {
            return FieldOwner::SHAPE;
        }
        if (holder == "shapes[].geometry")
        {
            return FieldOwner::RECT_GEOMETRY;
        }
        if (endsWith("lamps[]"))
        {
            return FieldOwner::SPOT_LIGHT;
        }
        if (endsWith("clipArea"))
        {
            return FieldOwner::CLIP_AREA;
        }
        if (holder == "neon")
        {
            return FieldOwner::NEON;
        }
        if (holder == "debug")
        {
            return FieldOwner::DEBUG_CONFIG;
        }
        if (holder == "droplets")
        {
            return FieldOwner::DROPLETS;
        }
        if (holder == "lensFlare")
        {
            return FieldOwner::LENS_FLARE;
        }
        return FieldOwner::SPOTLIGHT;
    }

    /// Bytes a leaf of this type occupies.
    size_t LeafBytes(FieldType type)
    {
        return type == FieldType::BOOL ? sizeof(bool) : sizeof(float) * static_cast<size_t>(ComponentCount(type));
    }

    /// Which indices a field's collection uses (the others are left at 0).
    void ForEachUsedIndex(FieldCollection collection, void (*visit)(int FieldIndex::*, void *),
                          void *context)
    {
        switch (collection)
        {
        case FieldCollection::NONE:
        {
            break;
        }
        case FieldCollection::NEON_RECTS:
        {
            visit(&FieldIndex::rect, context);
            break;
        }
        case FieldCollection::SHAPES:
        {
            visit(&FieldIndex::item, context);
            break;
        }
        case FieldCollection::ARCS:
        case FieldCollection::SEGMENTS:
        {
            visit(&FieldIndex::rect, context);
            visit(&FieldIndex::item, context);
            break;
        }
        case FieldCollection::RECT_STOPS:
        {
            visit(&FieldIndex::rect, context);
            visit(&FieldIndex::stop, context);
            break;
        }
        case FieldCollection::ARC_STOPS:
        case FieldCollection::SEGMENT_STOPS:
        {
            visit(&FieldIndex::rect, context);
            visit(&FieldIndex::item, context);
            visit(&FieldIndex::stop, context);
            break;
        }
        case FieldCollection::LAMPS:
        {
            visit(&FieldIndex::item, context);
            break;
        }
        }
    }

    std::vector<int FieldIndex::*> UsedIndices(FieldCollection collection)
    {
        std::vector<int FieldIndex::*> used;
        ForEachUsedIndex(
            collection,
            [](int FieldIndex::*member, void *out)
            {
                static_cast<std::vector<int FieldIndex::*> *>(out)->push_back(member);
            },
            &used);
        return used;
    }
} // namespace

// --- 1. Table hygiene ------------------------------------------------------

TEST(ConfigFieldsTest, IdsAreUniqueAndAscending)
{
    // Arrange
    const std::vector<FieldDescriptor> fields = AllFields();

    // Act / Assert
    ASSERT_FALSE(fields.empty());
    std::set<uint16_t> seen;
    uint16_t previous = 0;
    for (size_t i = 0; i < fields.size(); ++i)
    {
        const uint16_t id = static_cast<uint16_t>(fields[i].id);
        EXPECT_TRUE(seen.insert(id).second) << "duplicate id for " << fields[i].path;
        if (i > 0)
        {
            EXPECT_GT(id, previous) << "not in FieldId order at " << fields[i].path;
        }
        previous = id;
    }
}

TEST(ConfigFieldsTest, PathsAreUniqueAndResolveBackToTheirId)
{
    // Arrange
    const std::vector<FieldDescriptor> fields = AllFields();

    // Act / Assert
    std::set<std::string> paths;
    for (const FieldDescriptor &field : fields)
    {
        EXPECT_TRUE(paths.insert(field.path).second) << "duplicate path " << field.path;
        const FieldDescriptor *byPath = FindField(field.path);
        ASSERT_NE(byPath, nullptr) << field.path;
        EXPECT_EQ(byPath->id, field.id) << field.path;
        const FieldDescriptor *byId = FindField(field.id);
        ASSERT_NE(byId, nullptr) << field.path;
        EXPECT_STREQ(byId->path, field.path);
    }
}

TEST(ConfigFieldsTest, FindFieldReturnsNullForUnknownInput)
{
    EXPECT_EQ(FindField("neon.rects[].noSuchField"), nullptr);
    EXPECT_EQ(FindField(""), nullptr);
    EXPECT_EQ(FindField(static_cast<const char *>(nullptr)), nullptr);
    EXPECT_EQ(FindField(static_cast<FieldId>(65535)), nullptr);
}

TEST(ConfigFieldsTest, RangesAreOrderedAndEnumCountIsSetExactlyForEnums)
{
    for (const FieldDescriptor &field : AllFields())
    {
        EXPECT_LE(field.min, field.softMin) << field.path;
        EXPECT_LE(field.softMin, field.softMax) << field.path;
        EXPECT_LE(field.softMax, field.max) << field.path;
        if (field.type == FieldType::ENUM)
        {
            EXPECT_GT(field.enumCount, 0) << field.path;
            EXPECT_EQ(field.min, 0.0) << field.path;
            EXPECT_EQ(field.max, static_cast<double>(field.enumCount - 1)) << field.path;
        }
        else
        {
            EXPECT_EQ(field.enumCount, 0) << field.path;
        }
        if (field.type == FieldType::BOOL)
        {
            EXPECT_EQ(field.min, 0.0) << field.path;
            EXPECT_EQ(field.max, 1.0) << field.path;
        }
        EXPECT_NE(field.locate, nullptr) << field.path;
        EXPECT_NE(field.locateConst, nullptr) << field.path;
        EXPECT_NE(field.locateIn, nullptr) << field.path;
    }
}

TEST(ConfigFieldsTest, EveryFieldHasAsciiHelpAndEveryEnumNamesItsValues)
{
    for (const FieldDescriptor &field : AllFields())
    {
        ASSERT_NE(field.help, nullptr) << field.path;
        const std::string help = field.help;
        EXPECT_FALSE(help.empty()) << field.path;
        for (char c : help)
        {
            EXPECT_TRUE(c >= 0x20 && c < 0x7f) << field.path << ": help is not printable ASCII";
        }
        EXPECT_EQ(help.find('"'), std::string::npos) << field.path << ": a quote in help";
        if (field.type == FieldType::ENUM)
        {
            ASSERT_NE(field.enumNames, nullptr) << field.path;
            std::set<std::string> seen;
            for (int i = 0; i < field.enumCount; ++i)
            {
                ASSERT_NE(field.enumNames[i], nullptr) << field.path << " value " << i;
                EXPECT_GT(std::strlen(field.enumNames[i]), 0u) << field.path << " value " << i;
                seen.insert(field.enumNames[i]);
            }
            EXPECT_EQ(seen.size(), static_cast<size_t>(field.enumCount)) << field.path << ": a duplicate name";
        }
        else
        {
            EXPECT_EQ(field.enumNames, nullptr) << field.path;
        }
    }
}

TEST(ConfigFieldsTest, HintsSitOnlyOnTheTypesTheyDescribe)
{
    int colors = 0;
    int hdr = 0;
    int positions = 0;
    for (const FieldDescriptor &field : AllFields())
    {
        switch (field.hint)
        {
        case FieldHint::NONE:
        {
            break;
        }
        case FieldHint::COLOR:
        case FieldHint::COLOR_HDR:
        {
            EXPECT_TRUE(field.type == FieldType::VEC3 || field.type == FieldType::VEC4) << field.path;
            (field.hint == FieldHint::COLOR ? colors : hdr)++;
            break;
        }
        case FieldHint::APP_POSITION:
        {
            EXPECT_EQ(field.type, FieldType::VEC2) << field.path;
            ++positions;
            break;
        }
        }
        if (field.hint == FieldHint::COLOR || field.hint == FieldHint::COLOR_HDR)
        {
            EXPECT_EQ(field.min, 0.0) << field.path << ": a colour has no negative light";
        }
    }
    // Counts only; WhichFieldsCarryWhichHint pins each field. Pickers in [0, 1]:
    // the three stop colours plus opaqueColor, wireframeColor and droplets.tint. A hint dropped by mistake
    // leaves a field drawn as a plain vector.
    EXPECT_EQ(colors, 3 + 3);
    EXPECT_EQ(hdr, 3);
    EXPECT_EQ(positions, 3);
}

TEST(ConfigFieldsTest, EnumNamesAreTiedToTheCppValues)
{
    // By value, so a swap inside a names list (HSV and HSL) cannot pass.
    auto name = [](FieldId id, int value) -> std::string
    {
        const FieldDescriptor *field = FindField(id);
        EXPECT_NE(field, nullptr);
        EXPECT_TRUE(field && value >= 0 && value < field->enumCount);
        return (field && field->enumNames && value >= 0 && value < field->enumCount) ? field->enumNames[value] : "";
    };
    for (FieldId id : {FieldId::NEON_RECT_BLEND_SPACE, FieldId::NEON_RECT_ARC_BLEND_SPACE,
                       FieldId::NEON_RECT_SEGMENT_BLEND_SPACE})
    {
        EXPECT_EQ(name(id, static_cast<int>(BlendSpace::RGB)), "RGB");
        EXPECT_EQ(name(id, static_cast<int>(BlendSpace::HSV)), "HSV");
        EXPECT_EQ(name(id, static_cast<int>(BlendSpace::HSL)), "HSL");
    }
    EXPECT_EQ(name(FieldId::SHAPE_GEOMETRY_WINDING, static_cast<int>(Winding::CLOCKWISE)), "Clockwise");
    EXPECT_EQ(name(FieldId::SHAPE_GEOMETRY_WINDING, static_cast<int>(Winding::COUNTER_CLOCKWISE)), "Counter-clockwise");
    EXPECT_EQ(name(FieldId::SHAPE_GLOW_SIDE, static_cast<int>(GlowSide::BOTH)), "Both");
    EXPECT_EQ(name(FieldId::SHAPE_GLOW_SIDE, static_cast<int>(GlowSide::INSIDE)), "Inside");
    EXPECT_EQ(name(FieldId::SHAPE_GLOW_SIDE, static_cast<int>(GlowSide::OUTSIDE)), "Outside");
    EXPECT_EQ(name(FieldId::NEON_RECT_OPAQUE_MODE, static_cast<int>(OpaqueMode::NONE)), "None");
    EXPECT_EQ(name(FieldId::NEON_RECT_OPAQUE_MODE, static_cast<int>(OpaqueMode::OUTSIDE)), "Outside");
    EXPECT_EQ(name(FieldId::NEON_RECT_OPAQUE_MODE, static_cast<int>(OpaqueMode::INSIDE)), "Inside");
    EXPECT_EQ(name(FieldId::NEON_RECT_OPAQUE_MODE, static_cast<int>(OpaqueMode::BOTH)), "Both");
    EXPECT_EQ(name(FieldId::NEON_RECT_OPAQUE_MODE, static_cast<int>(OpaqueMode::ALL)), "All");
    EXPECT_EQ(name(FieldId::SPOTLIGHT_CLIP_AREA_MODE, static_cast<int>(ClipMode::KEEP_INSIDE)), "Keep inside");
    EXPECT_EQ(name(FieldId::SPOTLIGHT_CLIP_AREA_MODE, static_cast<int>(ClipMode::KEEP_OUTSIDE)), "Keep outside");
}

TEST(ConfigFieldsTest, WhichFieldsCarryWhichHint)
{
    const std::map<FieldId, FieldHint> expected = {
        {FieldId::SHAPE_GEOMETRY_POSITION, FieldHint::APP_POSITION},
        {FieldId::SPOTLIGHT_CLIP_AREA_POSITION, FieldHint::APP_POSITION},
        {FieldId::SPOTLIGHT_LAMP_POSITION, FieldHint::APP_POSITION},
        {FieldId::NEON_RECT_OPAQUE_COLOR, FieldHint::COLOR},
        {FieldId::NEON_RECT_STOP_COLOR, FieldHint::COLOR},
        {FieldId::NEON_RECT_ARC_STOP_COLOR, FieldHint::COLOR},
        {FieldId::NEON_RECT_SEGMENT_STOP_COLOR, FieldHint::COLOR},
        {FieldId::DEBUG_WIREFRAME_COLOR, FieldHint::COLOR},
        {FieldId::DROPLETS_TINT, FieldHint::COLOR},
        {FieldId::LENS_FLARE_COLOR, FieldHint::COLOR_HDR},
        {FieldId::LENS_FLARE_GHOST_COLOR, FieldHint::COLOR_HDR},
        {FieldId::SPOTLIGHT_LAMP_TINT, FieldHint::COLOR_HDR}};
    for (const FieldDescriptor &field : AllFields())
    {
        const auto it = expected.find(field.id);
        const FieldHint want = it == expected.end() ? FieldHint::NONE : it->second;
        EXPECT_EQ(static_cast<int>(field.hint), static_cast<int>(want)) << field.path;
    }
}

TEST(ConfigFieldsTest, EveryHelpIsUniqueAndEndsInAFullStop)
{
    std::map<std::string, std::string> seen;
    for (const FieldDescriptor &field : AllFields())
    {
        const std::string help = field.help;
        ASSERT_FALSE(help.empty()) << field.path;
        EXPECT_EQ(help.back(), '.') << field.path;
        const auto inserted = seen.emplace(help, field.path);
        EXPECT_TRUE(inserted.second) << field.path << " repeats the help of " << inserted.first->second;
    }
}

// I137: below this the blit has so few texels to read that the light is blocks,
// and at the old 0.001 a 1080p glow was a 1 px buffer.
TEST(ConfigFieldsTest, EveryResolutionScaleHasTheOneMinimumItsRendererClampsTo)
{
    for (const FieldId id : {FieldId::NEON_RESOLUTION_SCALE, FieldId::LENS_FLARE_RESOLUTION_SCALE,
                             FieldId::SPOTLIGHT_RESOLUTION_SCALE})
    {
        const FieldDescriptor *field = FindField(id);
        ASSERT_NE(field, nullptr);
        EXPECT_EQ(field->min, 0.125) << field->path;
        EXPECT_EQ(field->min, static_cast<double>(MIN_RESOLUTION_SCALE)) << field->path;
    }
}

TEST(ConfigFieldsTest, TheSoftRangesTheDemosDecided)
{
    EXPECT_EQ(FindField(FieldId::NEON_RESOLUTION_SCALE)->softMin, 0.125);
    EXPECT_EQ(FindField(FieldId::LENS_FLARE_RESOLUTION_SCALE)->softMin, 0.125);
    EXPECT_EQ(FindField(FieldId::LENS_FLARE_SIZE)->softMin, 0.1);
    EXPECT_EQ(FindField(FieldId::NEON_RECT_FILAMENT_FALLOFF)->softMin, 0.001);
}

TEST(ConfigFieldsTest, IntAndIdBoundsAreExact)
{
    // Doubles, so an int's and the uint32 id's bounds are exact (A4).
    // The ids are identity: 1 .. INT32_MAX, read-only, and the only such leaves
    // (an arc's and a segment's, since B6a).
    for (const FieldId id : {FieldId::NEON_RECT_ARC_ID, FieldId::NEON_RECT_SEGMENT_ID, FieldId::SHAPE_ID})
    {
        EXPECT_EQ(FindField(id)->min, 1.0);
        EXPECT_EQ(FindField(id)->max, 2147483647.0);
        EXPECT_EQ(FindField(id)->type, FieldType::UINT);
    }
    for (const FieldDescriptor &field : AllFields())
    {
        const bool identity = field.id == FieldId::NEON_RECT_ARC_ID || field.id == FieldId::NEON_RECT_SEGMENT_ID ||
                              field.id == FieldId::SHAPE_ID;
        EXPECT_EQ(field.readOnly, identity) << field.path;
    }
    // Unbounded is exactly +/- FLT_MAX: every finite float is inside.
    EXPECT_EQ(FIELD_UNBOUNDED, static_cast<double>(std::numeric_limits<float>::max()));
    EXPECT_EQ(FindField(FieldId::SHAPE_GEOMETRY_POSITION)->max, static_cast<double>(std::numeric_limits<float>::max()));
    // Sizes and multipliers carry finite maxima since I112 / I119 (input-limits-test.cpp).
    EXPECT_EQ(FindField(FieldId::NEON_RECT_INTENSITY)->max, 1000.0);
    EXPECT_EQ(FindField(FieldId::SHAPE_GEOMETRY_POSITION)->min, -static_cast<double>(std::numeric_limits<float>::max()));
    EXPECT_EQ(FindField(FieldId::DROPLETS_LANES)->max, 64.0);
    EXPECT_EQ(FindField(FieldId::NEON_RECT_NUM_SAMPLES)->max, static_cast<double>(NEON_MAX_LOOP_SAMPLES));
}

TEST(ConfigFieldsTest, AFieldChangedThroughTheTableHasRoomToChange)
{
    // ChangeLeaf moves a number between softMin and softMax, so they must differ.
    for (const FieldDescriptor &field : AllFields())
    {
        if (field.type == FieldType::BOOL || field.type == FieldType::ENUM ||
            field.type == FieldType::UINT)
        {
            continue;
        }
        EXPECT_LT(field.softMin, field.softMax) << field.path;
    }
}

TEST(ConfigFieldsTest, TheTableHoldsOneDescriptorPerLeafOfConfig)
{
    // Counted by hand from config.h (see the B1 entry of the redesign plan):
    // shapes 9 (id, enable, geometry 5, glow side + softness), neon 2, rect 21 (the
    // geometry and the side moved to the shape, the shape id came), debug 10,
    // droplets 8, lens flare 17, spotlight 4 + clip area 6 + lamp 14 - the old
    // count: neon 2, rect geometry 5, rect 27, rect stops 2, arcs 4 + 1 id + 2,
    // segments 4 + 1 id + 2, debug 8, droplets 7, lens flare
    // 16, spotlight 2 + clip area 6 + lamp 14.
    size_t count = 0;
    GetFieldDescriptors(count);
    EXPECT_EQ(count, 112u);
}

// --- 2. Field coverage through operator== ----------------------------------

TEST(ConfigFieldsTest, ChangingAnyFieldIsSeenByEqualityOfTheConfigAndOfItsHolder)
{
    // Arrange
    const Config base = MakePopulatedConfig();
    const FieldIndex first{0, 0, 0};
    const FieldIndex second{1, 1, 1};

    for (const FieldDescriptor &field : AllFields())
    {
        const bool isFloats = field.type == FieldType::FLOAT || field.type == FieldType::VEC2 ||
                              field.type == FieldType::VEC3 || field.type == FieldType::VEC4;
        // A float or vector leaf is changed one component at a time: equality
        // must see every component (a vec3 compared as two floats must fail).
        const int variants = isFloats ? ComponentCount(field.type) : 1;
        for (const FieldIndex &idx : {first, second})
        {
            for (int component = 0; component < variants; ++component)
            {
                SCOPED_TRACE(std::string(field.path) + " at rect " + std::to_string(idx.rect) +
                             " item " + std::to_string(idx.item) + " stop " +
                             std::to_string(idx.stop) + " component " + std::to_string(component));
                Config changed = base;
                void *leaf = field.locate(changed, idx);
                ASSERT_NE(leaf, nullptr);
                const std::vector<float> before = ReadLeaf(field, leaf);

                // Act
                ChangeLeaf(field, leaf, isFloats ? component : -1);

                // Assert
                ASSERT_NE(ReadLeaf(field, leaf), before) << "the test did not change the leaf";
                EXPECT_TRUE(changed != base)
                    << "operator== does not see " << field.path
                    << ": a field is missing from an operator== (B2 derives equality from the table)";
                EXPECT_TRUE(OwnersDiffer(field.owner, OwnerObject(base, field.path, idx),
                                         OwnerObject(changed, field.path, idx)))
                    << "the sub-struct that holds " << field.path
                    << " compares equal after the change: a field is missing from its operator==";
            }
        }
    }
}

TEST(ConfigFieldsTest, EveryFieldTypeHasTheSizeOfItsMember)
{
    // The size equality compares for a leaf of each type (GetFieldTypeSize) must
    // be that of the C++ member, and never 0, which would drop the field.
    for (const FieldDescriptor &field : AllFields())
    {
        SCOPED_TRACE(field.path);
        size_t expected = 0;
        switch (field.type)
        {
        case FieldType::BOOL:
        {
            expected = sizeof(bool);
            break;
        }
        case FieldType::INT:
        case FieldType::ENUM:
        {
            expected = sizeof(int);
            break;
        }
        case FieldType::UINT:
        {
            expected = sizeof(uint32_t);
            break;
        }
        case FieldType::FLOAT:
        {
            expected = sizeof(float);
            break;
        }
        case FieldType::VEC2:
        {
            expected = sizeof(glm::vec2);
            break;
        }
        case FieldType::VEC3:
        {
            expected = sizeof(glm::vec3);
            break;
        }
        case FieldType::VEC4:
        {
            expected = sizeof(glm::vec4);
            break;
        }
        }
        EXPECT_GT(GetFieldTypeSize(field.type), 0u);
        EXPECT_EQ(GetFieldTypeSize(field.type), expected);
    }
}

TEST(ConfigFieldsTest, ChangingOneElementLeavesTheOtherElementEqual)
{
    // Arrange: the second arc's start moves; the first arc must still match.
    const Config base = MakePopulatedConfig();
    Config changed = base;
    const FieldDescriptor *field = FindField(FieldId::NEON_RECT_ARC_START);
    ASSERT_NE(field, nullptr);

    // Act
    ChangeLeaf(*field, field->locate(changed, FieldIndex{1, 1, 0}));

    // Assert
    EXPECT_EQ(changed.neon.rects[1].arcs[0], base.neon.rects[1].arcs[0]);
    EXPECT_NE(changed.neon.rects[1].arcs[1], base.neon.rects[1].arcs[1]);
    EXPECT_EQ(changed.neon.rects[0], base.neon.rects[0]);
}

// --- 3. Defaults -----------------------------------------------------------

TEST(ConfigFieldsTest, EveryDefaultLiesInsideItsValidRange)
{
    // Arrange: default-constructed elements in every collection.
    Config config = MakePopulatedConfig();

    for (const FieldDescriptor &field : AllFields())
    {
        SCOPED_TRACE(field.path);
        if (field.readOnly)
        {
            continue; // a default element has no identity yet (id 0, below the pool's 1)
        }
        // Act
        void *leaf = field.locate(config, FieldIndex{});
        ASSERT_NE(leaf, nullptr);

        // Assert
        for (float value : ReadLeaf(field, leaf))
        {
            EXPECT_GE(static_cast<double>(value), field.min);
            EXPECT_LE(static_cast<double>(value), field.max);
        }
    }
}

TEST(ConfigFieldsTest, ADefaultIsReadStraightFromTheStruct)
{
    // Arrange
    Config config;

    // Act
    const FieldDescriptor *radius = FindField(FieldId::NEON_RECT_GLOW_RADIUS);
    const FieldDescriptor *scale = FindField(FieldId::NEON_RESOLUTION_SCALE);

    // Assert: the values config.h documents (glowRadius 5, neon scale 0.5).
    ASSERT_NE(radius, nullptr);
    ASSERT_NE(scale, nullptr);
    EXPECT_EQ(*static_cast<float *>(radius->locate(config, FieldIndex{})), 5.0f);
    EXPECT_EQ(*static_cast<float *>(scale->locate(config, FieldIndex{})), 0.5f);
}

// --- 4. Locators -----------------------------------------------------------

TEST(ConfigFieldsTest, LocatePointsAtTheNamedMember)
{
    // Arrange
    Config config = MakePopulatedConfig();
    FieldIndex idx{1, 1, 1};

    // Act / Assert
    EXPECT_EQ(FindField(FieldId::NEON_RECT_GLOW_RADIUS)->locate(config, idx),
              &config.neon.rects[1].glowRadius);
    EXPECT_EQ(FindField(FieldId::NEON_RECT_ARC_STOP_COLOR)->locate(config, idx),
              &config.neon.rects[1].arcs[1].colorStops[1].color);
    EXPECT_EQ(FindField(FieldId::NEON_RECT_SEGMENT_STOP_POSITION)->locate(config, idx),
              &config.neon.rects[1].segmentBoosts[1].colorStops[1].position);
    EXPECT_EQ(FindField(FieldId::SPOTLIGHT_LAMP_ANGLE)->locate(config, idx),
              &config.spotlight.lamps[1].angle);
    EXPECT_EQ(FindField(FieldId::NEON_ENABLE)->locate(config, idx), &config.neon.enable);
}

TEST(ConfigFieldsTest, EveryFieldResolvesAtTheFirstElementAndNonCollectionFieldsIgnoreIndices)
{
    Config config = MakePopulatedConfig();
    for (const FieldDescriptor &field : AllFields())
    {
        EXPECT_NE(field.locate(config, FieldIndex{0, 0, 0}), nullptr) << field.path;
        if (field.collection == FieldCollection::NONE)
        {
            EXPECT_NE(field.locate(config, FieldIndex{-5, 99, -1}), nullptr) << field.path;
        }
    }
}

TEST(ConfigFieldsTest, AnIndexOutOfRangeLocatesNothing)
{
    // Arrange
    Config config = MakePopulatedConfig();

    for (const FieldDescriptor &field : AllFields())
    {
        for (int FieldIndex::*used : UsedIndices(field.collection))
        {
            for (int bad : {-1, COLLECTION_SIZE})
            {
                // Act
                FieldIndex idx{0, 0, 0};
                idx.*used = bad;

                // Assert
                EXPECT_EQ(field.locate(config, idx), nullptr)
                    << field.path << " with an index of " << bad;
            }
        }
    }
}

TEST(ConfigFieldsTest, AnEmptyNeonGroupLocatesNoRectField)
{
    // Arrange: D10, an empty group is legal.
    Config config;
    config.neon.rects.clear();

    for (const FieldDescriptor &field : AllFields())
    {
        // The shapes are their own collection, not the group's: the config's one
        // default shape stays whatever the group holds.
        if (field.collection == FieldCollection::NONE ||
            field.collection == FieldCollection::LAMPS || field.collection == FieldCollection::SHAPES)
        {
            continue;
        }
        EXPECT_EQ(field.locate(config, FieldIndex{}), nullptr) << field.path;
    }
}

// --- Review additions: addresses, cross-talk, path agreement, owners ---------

namespace
{
    const FieldIndex DISTINCT_INDEX_TUPLES[] = {{0, 1, 2}, {2, 0, 1}, {1, 2, 0}};
    constexpr int THREE = 3;
}

TEST(ConfigFieldsTest, LocatedAddressesAreDistinctWhenEveryIndexDiffers)
{
    // Arrange: three of every collection, and index tuples where rect, item and
    // stop all differ, so a locator that swaps or ignores an index collides.
    Config config = MakePopulatedConfig(THREE);

    for (const FieldIndex &idx : DISTINCT_INDEX_TUPLES)
    {
        // Act
        std::map<const void *, std::string> seen;
        for (const FieldDescriptor &field : AllFields())
        {
            const void *address = field.locate(config, idx);
            ASSERT_NE(address, nullptr) << field.path;

            // Assert
            const auto inserted = seen.emplace(address, field.path);
            EXPECT_TRUE(inserted.second)
                << field.path << " shares an address with " << inserted.first->second << " at "
                << idx.rect << "," << idx.item << "," << idx.stop;
        }
    }
}

TEST(ConfigFieldsTest, ChangingOneFieldMovesNoOtherField)
{
    // Arrange
    const Config base = MakePopulatedConfig(THREE);
    const std::vector<FieldDescriptor> fields = AllFields();

    for (const FieldIndex &idx : DISTINCT_INDEX_TUPLES)
    {
        for (const FieldDescriptor &changedField : fields)
        {
            Config changed = base;

            // Act
            ChangeLeaf(changedField, changedField.locate(changed, idx));

            // Assert: every OTHER descriptor reads the same bytes in both.
            for (const FieldDescriptor &other : fields)
            {
                if (other.id == changedField.id)
                {
                    continue;
                }
                const void *before = other.locateConst(base, idx);
                const void *after = other.locateConst(changed, idx);
                ASSERT_NE(before, nullptr);
                ASSERT_NE(after, nullptr);
                EXPECT_EQ(std::memcmp(before, after, LeafBytes(other.type)), 0)
                    << "changing " << changedField.path << " moved " << other.path;
            }
        }
    }
}

TEST(ConfigFieldsTest, CollectionAndOwnerAgreeWithThePath)
{
    for (const FieldDescriptor &field : AllFields())
    {
        EXPECT_EQ(field.collection, CollectionOfPath(field.path))
            << field.path << ": the collection does not match the path";
        EXPECT_EQ(field.owner, OwnerOfPath(field.path))
            << field.path << ": the owner does not match the path";
    }
}

TEST(ConfigFieldsTest, LocateInAgreesWithTheWholeConfigLocators)
{
    // Arrange
    Config config = MakePopulatedConfig(THREE);
    const Config &constConfig = config;

    for (const FieldIndex &idx : DISTINCT_INDEX_TUPLES)
    {
        for (const FieldDescriptor &field : AllFields())
        {
            // Act
            const void *owner = OwnerObject(constConfig, field.path, idx);
            ASSERT_NE(owner, nullptr) << field.path;

            // Assert
            const void *viaOwner = field.locateIn(owner);
            EXPECT_EQ(viaOwner, field.locateConst(constConfig, idx)) << field.path;
            EXPECT_EQ(viaOwner, static_cast<const void *>(field.locate(config, idx))) << field.path;
        }
    }
}

TEST(ConfigFieldsTest, AddressDependsOnExactlyTheIndicesTheCollectionUses)
{
    // Arrange: three of every collection; every (rect, item, stop) in 0..2.
    Config config = MakePopulatedConfig(THREE);
    std::vector<FieldIndex> tuples;
    for (int rect = 0; rect < THREE; ++rect)
    {
        for (int item = 0; item < THREE; ++item)
        {
            for (int stop = 0; stop < THREE; ++stop)
            {
                tuples.push_back(FieldIndex{rect, item, stop});
            }
        }
    }

    for (const FieldDescriptor &field : AllFields())
    {
        const std::vector<int FieldIndex::*> used = UsedIndices(field.collection);
        for (const FieldIndex &a : tuples)
        {
            for (const FieldIndex &b : tuples)
            {
                // Act
                bool sameUsedIndices = true;
                for (int FieldIndex::*member : used)
                {
                    sameUsedIndices = sameUsedIndices && (a.*member == b.*member);
                }

                // Assert: the same address exactly when the used indices agree,
                // so an ignored or swapped index shows.
                EXPECT_EQ(field.locate(config, a) == field.locate(config, b), sameUsedIndices)
                    << field.path << " at " << a.rect << "," << a.item << "," << a.stop << " vs "
                    << b.rect << "," << b.item << "," << b.stop;
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Collections: the sizes and caps the generic C surface (B3) is built on.
// ---------------------------------------------------------------------------
namespace
{
    const FieldCollection ALL_COLLECTIONS[] = {
        FieldCollection::NEON_RECTS, FieldCollection::ARCS, FieldCollection::SEGMENTS,
        FieldCollection::RECT_STOPS, FieldCollection::ARC_STOPS,
        FieldCollection::SEGMENT_STOPS, FieldCollection::LAMPS, FieldCollection::SHAPES};

    FieldIndex ParentIndex()
    {
        FieldIndex index;
        index.rect = 0;
        index.item = 0;
        return index;
    }

    // A config whose parents exist: one rect with one arc and segment.
    Config MakeParented()
    {
        Config config;
        config.neon.rects.resize(1);
        NeonRectConfig &rect = config.neon.rects[0];
        rect.arcs.resize(1);
        rect.segmentBoosts.resize(1);
        return config;
    }
}

TEST(ConfigFieldsCollectionsTest, EveryCollectionHasARowAndNoneHasNone)
{
    for (const FieldCollection collection : ALL_COLLECTIONS)
    {
        const CollectionInfo *info = GetCollectionInfo(collection);
        ASSERT_NE(info, nullptr);
        EXPECT_EQ(info->collection, collection);
        EXPECT_GT(info->cap, 0);
        EXPECT_TRUE(info->name != nullptr && info->name[0] != '\0');
    }
    EXPECT_EQ(GetCollectionInfo(FieldCollection::NONE), nullptr);
    EXPECT_EQ(GetCollectionInfo(static_cast<FieldCollection>(99)), nullptr);
}

TEST(ConfigFieldsCollectionsTest, CapsAreTheLibraryConstants)
{
    EXPECT_EQ(GetCollectionInfo(FieldCollection::NEON_RECTS)->cap, MAX_NEON_RECTS);
    EXPECT_EQ(GetCollectionInfo(FieldCollection::ARCS)->cap, MAX_ARCS);
    EXPECT_EQ(GetCollectionInfo(FieldCollection::SEGMENTS)->cap, MAX_SEGMENT_BOOSTS);
    EXPECT_EQ(GetCollectionInfo(FieldCollection::LAMPS)->cap, SPOT_MAX_LAMPS);
    for (const FieldCollection stops : {FieldCollection::RECT_STOPS, FieldCollection::ARC_STOPS,
                                        FieldCollection::SEGMENT_STOPS})
    {
        EXPECT_EQ(GetCollectionInfo(stops)->cap, MAX_COLOR_STOPS);
    }
}

TEST(ConfigFieldsCollectionsTest, ResizeGrowsAndShrinksEveryCollectionToItsCap)
{
    for (const FieldCollection collection : ALL_COLLECTIONS)
    {
        const CollectionInfo &info = *GetCollectionInfo(collection);
        Config config = MakeParented();
        const FieldIndex parent = ParentIndex();
        for (const int n : {info.cap, 0, 1})
        {
            ASSERT_TRUE(info.resize(config, parent, n)) << info.name << " -> " << n;
            EXPECT_EQ(info.count(config, parent), n) << info.name;
        }
    }
}

// Growing a light list to exactly its cap hands every light an id: a new light's
// id is chosen with room for the last one (an off-by-one at the cap left it 0,
// which names no light).
TEST(ConfigFieldsCollectionsTest, GrowingLightsToTheCapGivesEveryLightAUniqueNonZeroId)
{
    for (const FieldCollection collection : {FieldCollection::ARCS, FieldCollection::SEGMENTS})
    {
        const CollectionInfo &info = *GetCollectionInfo(collection);
        Config config;
        ASSERT_TRUE(info.resize(config, ParentIndex(), info.cap)) << info.name;
        ASSERT_EQ(info.count(config, ParentIndex()), info.cap);
        NeonRectConfig &rect = config.neon.rects[0];
        if (collection == FieldCollection::ARCS)
        {
            for (const Arc &arc : rect.arcs)
            {
                EXPECT_NE(arc.id, 0u);
            }
            EXPECT_TRUE(LightIds::HasUniqueIds(rect.arcs));
        }
        else
        {
            for (const SegmentBoost &seg : rect.segmentBoosts)
            {
                EXPECT_NE(seg.id, 0u);
            }
            EXPECT_TRUE(LightIds::HasUniqueIds(rect.segmentBoosts));
        }
    }
}

TEST(ConfigFieldsCollectionsTest, ResizeRefusesNegativeAndPastTheCapAndChangesNothing)
{
    for (const FieldCollection collection : ALL_COLLECTIONS)
    {
        const CollectionInfo &info = *GetCollectionInfo(collection);
        Config config = MakeParented();
        const FieldIndex parent = ParentIndex();
        ASSERT_TRUE(info.resize(config, parent, 1));
        const Config before = config;
        EXPECT_FALSE(info.resize(config, parent, -1)) << info.name;
        EXPECT_FALSE(info.resize(config, parent, info.cap + 1)) << info.name;
        EXPECT_TRUE(config == before) << info.name;
    }
}

TEST(ConfigFieldsCollectionsTest, ParentOutOfRangeCountsMinusOneAndRefusesResize)
{
    Config config = MakeParented();
    FieldIndex parent = ParentIndex();
    parent.rect = 1; // past the one rect
    for (const FieldCollection collection : ALL_COLLECTIONS)
    {
        const CollectionInfo &info = *GetCollectionInfo(collection);
        if (!info.usesRect)
        {
            continue;
        }
        EXPECT_EQ(info.count(config, parent), -1) << info.name;
        EXPECT_FALSE(info.resize(config, parent, 1)) << info.name;
    }
    parent = ParentIndex();
    parent.item = 1; // past the one arc / segment
    for (const FieldCollection collection : {FieldCollection::ARC_STOPS, FieldCollection::SEGMENT_STOPS})
    {
        const CollectionInfo &info = *GetCollectionInfo(collection);
        EXPECT_TRUE(info.usesItem) << info.name;
        EXPECT_EQ(info.count(config, parent), -1) << info.name;
    }
    parent.rect = -1;
    EXPECT_EQ(GetCollectionInfo(FieldCollection::ARCS)->count(config, parent), -1);
}

TEST(ConfigFieldsCollectionsTest, ParentIndicesAreExactlyTheOnesNamed)
{
    // A collection that does not use an index is addressed whatever it holds.
    Config config = MakeParented();
    FieldIndex junk;
    junk.rect = 0;
    junk.item = 999;
    junk.stop = 999;
    EXPECT_EQ(GetCollectionInfo(FieldCollection::ARCS)->count(config, junk), 1);
    EXPECT_EQ(GetCollectionInfo(FieldCollection::RECT_STOPS)->count(config, junk), 0 + static_cast<int>(config.neon.rects[0].colorStops.size()));
    EXPECT_EQ(GetCollectionInfo(FieldCollection::NEON_RECTS)->count(config, junk), 1);
    junk.rect = 999;
    EXPECT_EQ(GetCollectionInfo(FieldCollection::LAMPS)->count(config, junk), 0);
}

TEST(ConfigFieldsCollectionsTest, GrownElementsAreDefaultConstructedAndKeptOnesUntouched)
{
    Config config = MakeParented();
    const FieldIndex parent = ParentIndex();
    NeonRectConfig &rect = config.neon.rects[0];

    const CollectionInfo &arcs = *GetCollectionInfo(FieldCollection::ARCS);
    rect.arcs[0].intensity = 0.25f;
    ASSERT_TRUE(arcs.resize(config, parent, 3));
    EXPECT_EQ(rect.arcs[0].intensity, 0.25f); // kept
    // Grown arcs are default but for their fresh id (the first arc holds id 1).
    Arc grown;
    grown.id = 2;
    EXPECT_TRUE(rect.arcs[1] == grown);
    grown.id = 3;
    EXPECT_TRUE(rect.arcs[2] == grown);
    ASSERT_TRUE(arcs.resize(config, parent, 1)); // a shrink drops the tail
    EXPECT_EQ(rect.arcs.size(), 1u);
    EXPECT_EQ(rect.arcs[0].intensity, 0.25f);

    const CollectionInfo &lamps = *GetCollectionInfo(FieldCollection::LAMPS);
    ASSERT_TRUE(lamps.resize(config, parent, 2));
    EXPECT_TRUE(config.spotlight.lamps[0] == SpotLight());
    EXPECT_TRUE(config.spotlight.lamps[1] == SpotLight());

}

TEST(ConfigFieldsCollectionsTest, EveryGrownColourStopIsPositionZeroOpaqueWhite)
{
    // One rule for all three stop collections: the seed stop (a zero
    // stop renders as "dark here").
    Config config = MakeParented();
    const FieldIndex parent = ParentIndex();
    NeonRectConfig &rect = config.neon.rects[0];
    rect.colorStops.clear();
    for (const FieldCollection kind : {FieldCollection::RECT_STOPS, FieldCollection::ARC_STOPS,
                                       FieldCollection::SEGMENT_STOPS})
    {
        ASSERT_TRUE(GetCollectionInfo(kind)->resize(config, parent, 3)) << GetCollectionInfo(kind)->name;
    }
    const std::vector<ColorStop> *grown[] = {&rect.colorStops, &rect.arcs[0].colorStops, &rect.segmentBoosts[0].colorStops};
    for (const std::vector<ColorStop> *stops : grown)
    {
        ASSERT_EQ(stops->size(), 3u);
        for (const ColorStop &stop : *stops)
        {
            EXPECT_EQ(stop.position, 0.0f);
            EXPECT_EQ(stop.color, glm::vec4(1.0f));
        }
    }
    // Kept stops are untouched by a later grow.
    rect.arcs[0].colorStops[0].color = glm::vec4(0.25f);
    ASSERT_TRUE(GetCollectionInfo(FieldCollection::ARC_STOPS)->resize(config, parent, 4));
    EXPECT_EQ(rect.arcs[0].colorStops[0].color, glm::vec4(0.25f));
    EXPECT_EQ(rect.arcs[0].colorStops[3].color, glm::vec4(1.0f));
}

TEST(ConfigFieldsCollectionsTest, CountMatchesTheVectorTheFieldsLocateInto)
{
    // A collection's count is the bound locate honours for the same parent.
    Config config = MakeParented();
    const FieldIndex parent = ParentIndex();
    size_t count = 0;
    const FieldDescriptor *table = GetFieldDescriptors(count);
    for (const FieldCollection collection : ALL_COLLECTIONS)
    {
        const CollectionInfo &info = *GetCollectionInfo(collection);
        ASSERT_TRUE(info.resize(config, parent, 2));
        EXPECT_EQ(info.count(config, parent), 2);
    }
    // The stop vectors sit under item 0 and item 1 of their parents.
    FieldIndex second = parent;
    second.item = 1;
    for (const FieldCollection stops : {FieldCollection::ARC_STOPS, FieldCollection::SEGMENT_STOPS})
    {
        ASSERT_TRUE(GetCollectionInfo(stops)->resize(config, second, 2));
    }
    for (size_t i = 0; i < count; ++i)
    {
        if (table[i].collection == FieldCollection::NONE)
        {
            continue;
        }
        FieldIndex last;
        last.rect = 0;
        last.item = 1;
        last.stop = 1;
        EXPECT_NE(table[i].locate(config, last), nullptr) << table[i].path;
        last.item = 2;
        last.stop = 2;
        if (table[i].collection == FieldCollection::LAMPS || table[i].collection == FieldCollection::ARCS ||
            table[i].collection == FieldCollection::SEGMENTS || table[i].collection == FieldCollection::SHAPES)
        {
            EXPECT_EQ(table[i].locate(config, last), nullptr) << table[i].path;
        }
    }
}

// --- B6a: ids on the lights, erase and find-by-id ---------------------------

TEST(ConfigFieldsLightIdsTest, AGrowGivesEveryNewLightAFreshIdAndKeepsTheOthers)
{
    Config config;
    NeonRectConfig &rect = config.neon.rects[0];
    const FieldIndex parent = ParentIndex();
    const CollectionInfo &segments = *GetCollectionInfo(FieldCollection::SEGMENTS);
    ASSERT_TRUE(segments.resize(config, parent, 3));
    ASSERT_EQ(rect.segmentBoosts.size(), 3u);
    EXPECT_EQ(rect.segmentBoosts[0].id, 1u);
    EXPECT_EQ(rect.segmentBoosts[1].id, 2u);
    EXPECT_EQ(rect.segmentBoosts[2].id, 3u);

    // A shrink then a grow reuses the freed top id; an erase in the middle does not
    // renumber, and the next grow continues from the highest.
    ASSERT_TRUE(segments.resize(config, parent, 1));
    ASSERT_TRUE(segments.resize(config, parent, 2));
    EXPECT_EQ(rect.segmentBoosts[1].id, 2u);
    ASSERT_TRUE(segments.resize(config, parent, 3));
    ASSERT_TRUE(segments.erase(config, parent, 1));
    ASSERT_EQ(rect.segmentBoosts.size(), 2u);
    EXPECT_EQ(rect.segmentBoosts[0].id, 1u);
    EXPECT_EQ(rect.segmentBoosts[1].id, 3u);
    ASSERT_TRUE(segments.resize(config, parent, 3));
    EXPECT_EQ(rect.segmentBoosts[2].id, 4u);

    // A grown arc continues after the default arc's id 1.
    const CollectionInfo &arcs = *GetCollectionInfo(FieldCollection::ARCS);
    ASSERT_TRUE(arcs.resize(config, parent, 3));
    EXPECT_EQ(rect.arcs[0].id, 1u);
    EXPECT_EQ(rect.arcs[1].id, 2u);
    EXPECT_EQ(rect.arcs[2].id, 3u);
}

TEST(ConfigFieldsLightIdsTest, TheDefaultArcCarriesIdOne)
{
    EXPECT_EQ(Config().neon.rects[0].arcs[0].id, 1u);
    EXPECT_EQ(NeonRectConfig().arcs.size(), 1u);
    EXPECT_EQ(NeonRectConfig().arcs[0].id, 1u);
}

TEST(ConfigFieldsLightIdsTest, FindByIdAnswersForArcsAndSegmentsOnly)
{
    Config config;
    const FieldIndex parent = ParentIndex();
    const CollectionInfo &segments = *GetCollectionInfo(FieldCollection::SEGMENTS);
    ASSERT_TRUE(segments.resize(config, parent, 3));
    ASSERT_TRUE(segments.erase(config, parent, 0)); // ids 2, 3 remain
    ASSERT_NE(segments.findById, nullptr);
    EXPECT_EQ(segments.findById(config, parent, 2), 0);
    EXPECT_EQ(segments.findById(config, parent, 3), 1);
    EXPECT_EQ(segments.findById(config, parent, 1), -1); // erased
    EXPECT_EQ(segments.findById(config, parent, 0), -1); // 0 never matches
    FieldIndex bad = parent;
    bad.rect = 99;
    EXPECT_EQ(segments.findById(config, bad, 2), -1);

    const CollectionInfo *arcs = GetCollectionInfo(FieldCollection::ARCS);
    ASSERT_NE(arcs, nullptr);
    ASSERT_NE(arcs->findById, nullptr); // the next line calls through it
    EXPECT_EQ(arcs->findById(config, parent, 1), 0);
    for (const FieldCollection collection : {FieldCollection::NEON_RECTS, FieldCollection::RECT_STOPS,
                                             FieldCollection::ARC_STOPS, FieldCollection::SEGMENT_STOPS,
                                             FieldCollection::LAMPS})
    {
        EXPECT_EQ(GetCollectionInfo(collection)->findById, nullptr) << GetCollectionInfo(collection)->name;
    }
}

TEST(ConfigFieldsLightIdsTest, EraseShiftsLaterElementsDownAndRefusesWhatIsOutOfRange)
{
    Config config = MakeParented();
    const FieldIndex parent = ParentIndex();
    config.spotlight.lamps.resize(3);
    config.spotlight.lamps[0].angle = 10.0f;
    config.spotlight.lamps[1].angle = 20.0f;
    config.spotlight.lamps[2].angle = 30.0f;
    const CollectionInfo &lamps = *GetCollectionInfo(FieldCollection::LAMPS);
    ASSERT_TRUE(lamps.erase(config, parent, 1));
    ASSERT_EQ(config.spotlight.lamps.size(), 2u);
    EXPECT_EQ(config.spotlight.lamps[1].angle, 30.0f);
    EXPECT_FALSE(lamps.erase(config, parent, 2));
    EXPECT_FALSE(lamps.erase(config, parent, -1));
    EXPECT_EQ(config.spotlight.lamps.size(), 2u);

    const CollectionInfo &arcStops = *GetCollectionInfo(FieldCollection::ARC_STOPS);
    FieldIndex badParent = parent;
    badParent.item = 99;
    EXPECT_FALSE(arcStops.erase(config, badParent, 0));
    EXPECT_EQ(GetCollectionInfo(FieldCollection::NEON_RECTS)->erase, nullptr);
}
