#include "animation/channel-compose.h"
#include "util/light-ids.h"
#include "util/log-util.h"

#include <algorithm>
#include <cmath>

namespace EdgeLighting
{
    namespace
    {
        // The collections whose @c item names a LIGHT by its stable id: the arcs,
        // the segments and the stop lists under them.
        bool isLightKeyed(FieldCollection collection)
        {
            return collection == FieldCollection::ARCS || collection == FieldCollection::SEGMENTS ||
                   collection == FieldCollection::ARC_STOPS || collection == FieldCollection::SEGMENT_STOPS;
        }

        /// The id of the shape @p item names for a SHAPES channel: itself when
        /// positive, else (0) the shape the neon rect @p rect is drawn on - the
        /// first shape when that rect's shapeId is 0 or dangling. 0, which names
        /// nothing and so writes nothing, when @p item is 0 and there is no rect
        /// at @p rect (D10: a binding with no rect to follow is a no-op, as every
        /// other neon binding is) or @p item is negative.
        uint32_t canonicalShapeId(const Config &cfg, int rect, int item)
        {
            if (item > 0)
            {
                return static_cast<uint32_t>(item);
            }
            const NeonRectConfig *target = cfg.GetNeonRect(rect);
            if (item < 0 || !target)
            {
                return 0;
            }
            return cfg.ResolveShape(target->shapeId).id;
        }

        // The FieldIndex that locates @p key. The lights (and their stops) are
        // addressed by stable id: it is turned into the element's slot
        // here, at apply time, so the binding survives a reindexing (an erase or a
        // reorder) and a composer term collected before one still lands on its
        // light when it resolves after. False when the id (or the rect) is not
        // there.
        bool toFieldIndex(const Config &cfg, const FieldDescriptor &d, const ChannelKey &key, FieldIndex &out)
        {
            out.rect = key.rect;
            out.item = key.item;
            out.stop = key.stop;
            if (d.collection == FieldCollection::SHAPES)
            {
                // The shape is addressed by id (0: the targeted rect's shape),
                // turned into its slot here like a light's id.
                const uint32_t id = canonicalShapeId(cfg, key.rect, key.item);
                const int slot = id == 0 ? -1 : LightIds::FindIndex(cfg.shapes, id);
                if (slot < 0)
                {
                    return false;
                }
                out.item = slot;
                return true;
            }
            if (!isLightKeyed(d.collection))
            {
                return true;
            }
            const NeonRectConfig *rect = cfg.GetNeonRect(key.rect);
            if (!rect || key.item < 0)
            {
                return false;
            }
            int slot = -1;
            if (d.collection == FieldCollection::ARCS || d.collection == FieldCollection::ARC_STOPS)
            {
                slot = LightIds::FindIndex(rect->arcs, static_cast<uint32_t>(key.item));
            }
            else
            {
                slot = LightIds::FindIndex(rect->segmentBoosts, static_cast<uint32_t>(key.item));
            }
            if (slot < 0)
            {
                return false;
            }
            out.item = slot;
            return true;
        }

        template <typename Vec>
        float *component(void *leaf, int index)
        {
            return &(*static_cast<Vec *>(leaf))[index];
        }

        float *componentOf(void *leaf, FieldType type, int index)
        {
            switch (type)
            {
            case FieldType::FLOAT:
            {
                return index == 0 ? static_cast<float *>(leaf) : nullptr;
            }
            case FieldType::VEC2:
            {
                return index >= 0 && index < 2 ? component<glm::vec2>(leaf, index) : nullptr;
            }
            case FieldType::VEC3:
            {
                return index >= 0 && index < 3 ? component<glm::vec3>(leaf, index) : nullptr;
            }
            case FieldType::VEC4:
            {
                return index >= 0 && index < 4 ? component<glm::vec4>(leaf, index) : nullptr;
            }
            case FieldType::BOOL:
            case FieldType::INT:
            case FieldType::UINT:
            case FieldType::ENUM:
            {
                return nullptr;
            }
            }
            return nullptr;
        }
    } // namespace

    bool operator==(const ChannelKey &a, const ChannelKey &b)
    {
        return a.field == b.field && a.rect == b.rect && a.item == b.item &&
               a.stop == b.stop && a.component == b.component;
    }

    ChannelKey MakeChannelKey(const FieldDescriptor &d, const FieldIndex &index, int neonTarget, int comp,
                              const Config *cfg)
    {
        ChannelKey key;
        key.field = d.id;
        key.component = comp;
        switch (d.collection)
        {
        case FieldCollection::NONE:
        {
            break;
        }
        case FieldCollection::NEON_RECTS:
        {
            key.rect = neonTarget;
            break;
        }
        case FieldCollection::ARCS:
        case FieldCollection::SEGMENTS:
        {
            key.rect = neonTarget;
            key.item = index.item;
            break;
        }
        case FieldCollection::RECT_STOPS:
        {
            key.rect = neonTarget;
            key.stop = index.stop;
            break;
        }
        case FieldCollection::ARC_STOPS:
        case FieldCollection::SEGMENT_STOPS:
        {
            key.rect = neonTarget;
            key.item = index.item;
            key.stop = index.stop;
            break;
        }
        case FieldCollection::LAMPS:
        {
            key.item = index.item;
            break;
        }
        case FieldCollection::SHAPES:
        {
            // Two routes to one shape (its id, or 0 through the targeted rect)
            // must be ONE channel, or an ADD / MULTIPLY term would apply once
            // per route: with the config at hand the key holds the real id and
            // no rect. Without one the key keeps the route as given (0 + the
            // target), which still locates, and still compares equal to itself.
            if (cfg)
            {
                // 0 means "nothing to name" (no rect at the target): the key then
                // holds -1, which locates nothing - a 0 would be read back as
                // "the target rect's shape" and write the first shape.
                const uint32_t id = canonicalShapeId(*cfg, neonTarget, index.item);
                key.item = id == 0 ? -1 : static_cast<int>(id);
            }
            else
            {
                key.item = index.item;
                key.rect = index.item == 0 ? neonTarget : 0;
            }
            break;
        }
        }
        return key;
    }

    float *LocateChannel(Config &cfg, const FieldDescriptor &d, const ChannelKey &key)
    {
        FieldIndex index;
        if (!toFieldIndex(cfg, d, key, index))
        {
            return nullptr;
        }
        void *leaf = d.locate(cfg, index);
        return leaf ? componentOf(leaf, d.type, key.component) : nullptr;
    }

    const float *LocateChannel(const Config &cfg, const FieldDescriptor &d, const ChannelKey &key)
    {
        FieldIndex index;
        if (!toFieldIndex(cfg, d, key, index))
        {
            return nullptr;
        }
        const void *leaf = d.locateConst(cfg, index);
        return leaf ? componentOf(const_cast<void *>(leaf), d.type, key.component) : nullptr;
    }

    void ChannelComposer::Clear()
    {
        for (size_t i = 0; i < mUsed; ++i)
        {
            mEntries[i].adds.clear();
            mEntries[i].muls.clear();
        }
        mUsed = 0;
    }

    void ChannelComposer::Accumulate(const ChannelKey &key, ComposeMode mode, float value)
    {
        if (mode == ComposeMode::OVERRIDE || !std::isfinite(value))
        {
            return;
        }
        Entry *entry = nullptr;
        for (size_t i = 0; i < mUsed; ++i)
        {
            if (mEntries[i].key == key)
            {
                entry = &mEntries[i];
                break;
            }
        }
        if (!entry)
        {
            if (mUsed == mEntries.size())
            {
                mEntries.emplace_back();
            }
            entry = &mEntries[mUsed++];
            entry->key = key;
        }
        (mode == ComposeMode::ADD ? entry->adds : entry->muls).push_back(value);
    }

    void ChannelComposer::Resolve(Config &cfg)
    {
        for (size_t i = 0; i < mUsed; ++i)
        {
            Entry &entry = mEntries[i];
            const FieldDescriptor *descriptor = FindField(entry.key.field);
            float *leaf = descriptor ? LocateChannel(cfg, *descriptor, entry.key) : nullptr;
            if (!leaf)
            {
                continue;
            }
            // Ascending order, so the same terms give the same bits however they
            // were attached: float addition and multiplication are not associative.
            float value = *leaf;
            if (!entry.adds.empty())
            {
                std::sort(entry.adds.begin(), entry.adds.end());
                float sum = 0.0f;
                for (float a : entry.adds)
                {
                    sum += a;
                }
                value += sum;
            }
            if (!entry.muls.empty())
            {
                std::sort(entry.muls.begin(), entry.muls.end());
                float product = 1.0f;
                for (float m : entry.muls)
                {
                    product *= m;
                }
                value *= product;
            }
            if (!std::isfinite(value))
            {
                // Finite terms can still overflow (two 3e38 adds, a product past
                // FLT_MAX, a 0 * inf): a non-finite channel would make every
                // frame a config change forever (I118), so the terms are
                // dropped like a non-finite one and the channel keeps its
                // value (I130). Logged once, not per frame.
                static bool logged = false;
                if (!logged)
                {
                    logged = true;
                    LOG_W("ChannelComposer: the ADD / MULTIPLY terms of field %d overflowed to a non-finite value; "
                          "the channel keeps its value.",
                          static_cast<int>(entry.key.field));
                }
                continue;
            }
            *leaf = value;
        }
        Clear();
    }

} // namespace EdgeLighting
