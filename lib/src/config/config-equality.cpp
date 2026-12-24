#include "config/config-fields.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace EdgeLighting
{
    namespace
    {
        /// How a leaf is compared. Every type reduces to one of two exact
        /// comparisons: a bool, int, uint32 or enum is equal exactly when its
        /// bytes are (no padding bits, one representation per value), and a
        /// float or a glm vector of them is an array of floats compared with the
        /// float ==, so a NaN is unequal to itself and -0 equals +0, exactly as
        /// the hand-written operators the table replaced. A byte compare of a
        /// float would get both wrong.
        typedef enum class LeafKind
        {
            BYTES,
            FLOATS
        } LeafKind;

        LeafKind KindOf(FieldType type)
        {
            switch (type)
            {
            case FieldType::BOOL:
            case FieldType::INT:
            case FieldType::UINT:
            case FieldType::ENUM:
            {
                return LeafKind::BYTES;
            }
            case FieldType::FLOAT:
            case FieldType::VEC2:
            case FieldType::VEC3:
            case FieldType::VEC4:
            {
                return LeafKind::FLOATS;
            }
            }
            return LeafKind::BYTES;
        }

        /// A stretch of leaves of one kind that sit next to each other in the
        /// owner, @c offset bytes in and @c bytes long.
        typedef struct LeafRun
        {
            LeafKind kind;
            uint32_t offset;
            uint32_t bytes;
        } LeafRun;

        typedef struct OwnerIndex
        {
            std::vector<LeafRun> runs;
            std::vector<bool (*)(const void *, const void *)> children;
        } OwnerIndex;

        /// A Config with one element in every vector, so that an object of every
        /// FieldOwner kind exists to read a leaf's offset from.
        class Probe
        {
        public:
            Probe()
            {
                mConfig.shapes.resize(1);
                mConfig.neon.rects.resize(1);
                NeonRectConfig &rect = mConfig.neon.rects[0];
                rect.colorStops.resize(1);
                rect.arcs.resize(1);
                rect.segmentBoosts.resize(1);
                mConfig.spotlight.lamps.resize(1);
            }

            const void *Owner(FieldOwner owner) const
            {
                const NeonRectConfig &rect = mConfig.neon.rects[0];
                switch (owner)
                {
                case FieldOwner::NEON:
                {
                    return &mConfig.neon;
                }
                case FieldOwner::NEON_RECT:
                {
                    return &rect;
                }
                case FieldOwner::RECT_GEOMETRY:
                {
                    return &mConfig.shapes[0].geometry;
                }
                case FieldOwner::SHAPE:
                {
                    return &mConfig.shapes[0];
                }
                case FieldOwner::CUTOFF:
                {
                    return &rect.insideCutoff;
                }
                case FieldOwner::COLOR_STOP:
                {
                    return &rect.colorStops[0];
                }
                case FieldOwner::ARC:
                {
                    return &rect.arcs[0];
                }
                case FieldOwner::SEGMENT_BOOST:
                {
                    return &rect.segmentBoosts[0];
                }
                case FieldOwner::DEBUG_CONFIG:
                {
                    return &mConfig.debug;
                }
                case FieldOwner::DROPLETS:
                {
                    return &mConfig.droplets;
                }
                case FieldOwner::LENS_FLARE:
                {
                    return &mConfig.lensFlare;
                }
                case FieldOwner::SPOTLIGHT:
                {
                    return &mConfig.spotlight;
                }
                case FieldOwner::CLIP_AREA:
                {
                    return &mConfig.spotlight.clipArea;
                }
                case FieldOwner::SPOT_LIGHT:
                {
                    return &mConfig.spotlight.lamps[0];
                }
                case FieldOwner::CONFIG:
                {
                    return &mConfig;
                }
                }
                return nullptr;
            }

        private:
            Config mConfig;
        };

        /// The leaves and children of every owner, built once from the table.
        /// Several rows can name one member of an owner (a Cutoff sits in four
        /// places, so its three leaves have four rows each): a member is listed
        /// once, by its offset in the owner.
        class EqualityIndex
        {
        public:
            EqualityIndex()
            {
                const Probe probe;
                std::vector<LeafRun> leaves[FIELD_OWNER_COUNT];
                size_t count = 0;
                const FieldDescriptor *fields = GetFieldDescriptors(count);
                for (size_t i = 0; i < count; ++i)
                {
                    const FieldDescriptor &field = fields[i];
                    const char *base = static_cast<const char *>(probe.Owner(field.owner));
                    const char *leaf = static_cast<const char *>(field.locateIn(base));
                    // A leaf is identified by WHERE it sits in its owner, never
                    // by its member name (I130): a Cutoff sits in four places,
                    // so its leaves have four rows each at one offset, and two
                    // different members that merely share a last path
                    // component (a.x and b.x of one owner) have two offsets
                    // and are both compared. A name match used to be the whole
                    // test, so the second would have been dropped silently.
                    const uint32_t offset = static_cast<uint32_t>(leaf - base);
                    std::vector<LeafRun> &owned = leaves[static_cast<size_t>(field.owner)];
                    const bool listed = std::any_of(owned.begin(), owned.end(),
                                                    [offset](const LeafRun &run) { return run.offset == offset; });
                    if (listed)
                    {
                        continue;
                    }
                    leaves[static_cast<size_t>(field.owner)].push_back(
                        {KindOf(field.type), static_cast<uint32_t>(leaf - base), static_cast<uint32_t>(GetFieldTypeSize(field.type))});
                }
                for (size_t i = 0; i < FIELD_OWNER_COUNT; ++i)
                {
                    mOwners[i].runs = mergeRuns(leaves[i]);
                }
                size_t childCount = 0;
                const FieldChild *children = GetFieldChildren(childCount);
                for (size_t i = 0; i < childCount; ++i)
                {
                    mOwners[static_cast<size_t>(children[i].parent)].children.push_back(children[i].equal);
                }
            }

            const OwnerIndex &Get(FieldOwner owner) const { return mOwners[static_cast<size_t>(owner)]; }

        private:
            /// Sorted by offset, with leaves of one kind that sit next to each other joined.
            static std::vector<LeafRun> mergeRuns(std::vector<LeafRun> leaves)
            {
                std::sort(leaves.begin(), leaves.end(),
                          [](const LeafRun &x, const LeafRun &y) { return x.offset < y.offset; });
                std::vector<LeafRun> runs;
                for (const LeafRun &leaf : leaves)
                {
                    if (!runs.empty() && runs.back().kind == leaf.kind &&
                        runs.back().offset + runs.back().bytes == leaf.offset)
                    {
                        runs.back().bytes += leaf.bytes;
                    }
                    else
                    {
                        runs.push_back(leaf);
                    }
                }
                return runs;
            }

            OwnerIndex mOwners[FIELD_OWNER_COUNT];
        };

        /// Whether the floats of two runs are all ==, without branching per
        /// value so that a long run vectorises.
        bool FloatsEqual(const char *a, const char *b, uint32_t bytes)
        {
            const float *x = reinterpret_cast<const float *>(a);
            const float *y = reinterpret_cast<const float *>(b);
            const uint32_t count = bytes / static_cast<uint32_t>(sizeof(float));
            bool equal = true;
            for (uint32_t i = 0; i < count; ++i)
            {
                equal &= (x[i] == y[i]);
            }
            return equal;
        }

        /// Whether two byte runs are the same. A loop, not memcmp: a library call
        /// per run measured slower than the whole comparison it sat in.
        bool BytesEqual(const char *a, const char *b, uint32_t bytes)
        {
            uint32_t differ = 0;
            for (uint32_t i = 0; i < bytes; ++i)
            {
                differ |= static_cast<uint32_t>(static_cast<unsigned char>(a[i] ^ b[i]));
            }
            return differ == 0;
        }
    } // namespace

    size_t GetFieldTypeSize(FieldType type)
    {
        switch (type)
        {
        case FieldType::BOOL:
        {
            return sizeof(bool);
        }
        case FieldType::INT:
        case FieldType::ENUM: // stored as an int, pinned in config-fields.cpp
        {
            return sizeof(int);
        }
        case FieldType::UINT:
        {
            return sizeof(uint32_t);
        }
        case FieldType::FLOAT:
        {
            return sizeof(float);
        }
        case FieldType::VEC2:
        {
            return sizeof(glm::vec2);
        }
        case FieldType::VEC3:
        {
            return sizeof(glm::vec3);
        }
        case FieldType::VEC4:
        {
            return sizeof(glm::vec4);
        }
        }
        return 0;
    }

    bool FieldsEqual(FieldOwner owner, const void *a, const void *b)
    {
        static const EqualityIndex index;
        const OwnerIndex &entry = index.Get(owner);
        const char *pa = static_cast<const char *>(a);
        const char *pb = static_cast<const char *>(b);
        for (const LeafRun &run : entry.runs)
        {
            const bool equal = (run.kind == LeafKind::FLOATS)
                                   ? FloatsEqual(pa + run.offset, pb + run.offset, run.bytes)
                                   : BytesEqual(pa + run.offset, pb + run.offset, run.bytes);
            if (!equal)
            {
                return false;
            }
        }
        for (bool (*equal)(const void *, const void *) : entry.children)
        {
            if (!equal(a, b))
            {
                return false;
            }
        }
        return true;
    }

#define FIELDS_EQUAL(Type, OWNER)                                                                    \
    bool Type::operator==(const Type &o) const { return FieldsEqual(FieldOwner::OWNER, this, &o); }

    FIELDS_EQUAL(Cutoff, CUTOFF)
    FIELDS_EQUAL(ClipArea, CLIP_AREA)
    FIELDS_EQUAL(ColorStop, COLOR_STOP)
    FIELDS_EQUAL(SegmentBoost, SEGMENT_BOOST)
    FIELDS_EQUAL(Arc, ARC)
    FIELDS_EQUAL(RectGeometry, RECT_GEOMETRY)
    FIELDS_EQUAL(Shape, SHAPE)
    FIELDS_EQUAL(NeonConfig, NEON)
    FIELDS_EQUAL(DebugConfig, DEBUG_CONFIG)
    FIELDS_EQUAL(DropletsConfig, DROPLETS)
    FIELDS_EQUAL(LensFlareConfig, LENS_FLARE)
    FIELDS_EQUAL(SpotLight, SPOT_LIGHT)
    FIELDS_EQUAL(SpotlightConfig, SPOTLIGHT)
    FIELDS_EQUAL(Config, CONFIG)
#undef FIELDS_EQUAL

    // The one struct with a member outside the table: the derived cross-fade
    // (NeonRectConfig::colorTransition), compared here by hand.
    bool NeonRectConfig::operator==(const NeonRectConfig &o) const
    {
        return FieldsEqual(FieldOwner::NEON_RECT, this, &o) && colorTransition == o.colorTransition;
    }

} // namespace EdgeLighting
