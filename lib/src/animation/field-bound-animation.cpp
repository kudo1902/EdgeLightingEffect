#include "animation/field-bound-animation.h"
#include "util/light-ids.h"
#include "util/log-util.h"

#include <cmath>

namespace EdgeLighting
{
    namespace
    {
        int componentCount(FieldType type)
        {
            switch (type)
            {
            case FieldType::FLOAT:
            {
                return 1;
            }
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
            case FieldType::BOOL:
            case FieldType::INT:
            case FieldType::UINT:
            case FieldType::ENUM:
            {
                return 0;
            }
            }
            return 0;
        }

        // Whether a missing element is worth a log line. The neon scalar of a rect
        // that is not there stays silent; every other missing element logs once.
        bool logsMissing(const FieldDescriptor &d)
        {
            switch (d.collection)
            {
            case FieldCollection::NONE:
            case FieldCollection::NEON_RECTS:
            {
                return false;
            }
            case FieldCollection::ARCS:
            case FieldCollection::SEGMENTS:
            case FieldCollection::RECT_STOPS:
            case FieldCollection::ARC_STOPS:
            case FieldCollection::SEGMENT_STOPS:
            case FieldCollection::LAMPS:
            case FieldCollection::SHAPES:
            {
                return true;
            }
            }
            return false;
        }

        ChannelKey keyOf(const FieldBoundAnimation::FieldBinding &b, int neonTarget, const Config &cfg)
        {
            return MakeChannelKey(*b.descriptor, b.index, neonTarget, b.component, &cfg);
        }

        // A shape binding that follows the target rect's shape (item 0) when there
        // is no rect at the target: nothing to follow, silent like every neon
        // binding of a rect that is not there.
        bool followsMissingRect(const FieldBoundAnimation::FieldBinding &b, const Config &cfg, int neonTarget)
        {
            return b.descriptor->collection == FieldCollection::SHAPES && b.index.item == 0 &&
                   !cfg.GetNeonRect(neonTarget);
        }

        // Whether a field lives under a neon rect (so a missing rect is why it
        // cannot be found, and that is a no-op, not a mistake worth a log line).
        bool underNeonRect(FieldCollection collection)
        {
            return collection != FieldCollection::NONE && collection != FieldCollection::LAMPS &&
                   collection != FieldCollection::SHAPES;
        }

        // The collections an animation may grow BY COUNT. The rect group is the
        // host's, and the lights are required by id through RequireLight: a count
        // would name whichever light happens to sit at that slot.
        bool isGrowable(FieldCollection collection)
        {
            switch (collection)
            {
            case FieldCollection::RECT_STOPS:
            case FieldCollection::ARC_STOPS:
            case FieldCollection::SEGMENT_STOPS:
            case FieldCollection::LAMPS:
            {
                return true;
            }
            case FieldCollection::ARCS:
            case FieldCollection::SEGMENTS:
            case FieldCollection::SHAPES:
            case FieldCollection::NONE:
            case FieldCollection::NEON_RECTS:
            {
                return false;
            }
            }
            return false;
        }

        bool isLightCollection(FieldCollection collection)
        {
            return collection == FieldCollection::ARCS || collection == FieldCollection::SEGMENTS;
        }

        bool isStopCollection(FieldCollection collection)
        {
            return collection == FieldCollection::RECT_STOPS ||
                   collection == FieldCollection::ARC_STOPS ||
                   collection == FieldCollection::SEGMENT_STOPS;
        }

        // Whether the parent's @c item addresses the vector (the two stop
        // collections under an arc or a segment).
        bool usesParentItem(FieldCollection collection)
        {
            return collection == FieldCollection::ARC_STOPS ||
                   collection == FieldCollection::SEGMENT_STOPS;
        }

        // The element at @p i of the vector @p items points to, or nullptr (no
        // vector, or an index outside it). Works for const and non-const.
        template <typename V>
        auto elementOf(V *items, int i) -> decltype(&(*items)[0])
        {
            return (items && i >= 0 && static_cast<size_t>(i) < items->size()) ? &(*items)[i] : nullptr;
        }

        // A function that writes @p saved back into the vector @p locate finds in
        // a Config (and does nothing when that vector is not there).
        template <typename V, typename Locate>
        std::function<void(Config &)> restorerOf(const V &saved, Locate locate)
        {
            return [saved, locate](Config &c)
            {
                if (V *vec = locate(c))
                {
                    *vec = saved;
                }
            };
        }

        // A function that writes a whole collection back as it was in @p cfg. The
        // rect-based ones copy from the default rect when the config has none
        // there; the write-back needs the rect to exist.
        std::function<void(Config &)> snapshotOf(const Config &cfg, FieldCollection collection,
                                                 const FieldIndex &parent, int target)
        {
            const NeonRectConfig &rect = cfg.GetNeonRectOrDefault(target);
            const int item = parent.item;
            auto rectIn = [target](Config &c)
            {
                return c.GetNeonRect(target);
            };
            switch (collection)
            {
            case FieldCollection::ARCS:
            {
                return restorerOf(rect.arcs, [rectIn](Config &c) { NeonRectConfig *r = rectIn(c); return r ? &r->arcs : nullptr; });
            }
            case FieldCollection::SEGMENTS:
            {
                return restorerOf(rect.segmentBoosts, [rectIn](Config &c) { NeonRectConfig *r = rectIn(c); return r ? &r->segmentBoosts : nullptr; });
            }
            case FieldCollection::RECT_STOPS:
            {
                return restorerOf(rect.colorStops, [rectIn](Config &c) { NeonRectConfig *r = rectIn(c); return r ? &r->colorStops : nullptr; });
            }
            case FieldCollection::ARC_STOPS:
            {
                // item is the arc's id: the slot is looked up at write-back too,
                // so a reorder between capture and restore still finds the arc.
                const Arc *arc = elementOf(&rect.arcs, LightIds::FindIndex(rect.arcs, static_cast<uint32_t>(item)));
                return arc ? restorerOf(arc->colorStops, [rectIn, item](Config &c)
                                        { NeonRectConfig *r = rectIn(c); Arc *a = r ? elementOf(&r->arcs, LightIds::FindIndex(r->arcs, static_cast<uint32_t>(item))) : nullptr; return a ? &a->colorStops : nullptr; })
                           : nullptr;
            }
            case FieldCollection::SEGMENT_STOPS:
            {
                const SegmentBoost *segment = elementOf(&rect.segmentBoosts, LightIds::FindIndex(rect.segmentBoosts, static_cast<uint32_t>(item)));
                return segment ? restorerOf(segment->colorStops, [rectIn, item](Config &c)
                                            { NeonRectConfig *r = rectIn(c); SegmentBoost *sb = r ? elementOf(&r->segmentBoosts, LightIds::FindIndex(r->segmentBoosts, static_cast<uint32_t>(item))) : nullptr; return sb ? &sb->colorStops : nullptr; })
                               : nullptr;
            }
            case FieldCollection::LAMPS:
            {
                return restorerOf(cfg.spotlight.lamps, [](Config &c) { return &c.spotlight.lamps; });
            }
            case FieldCollection::NONE:
            case FieldCollection::NEON_RECTS:
            case FieldCollection::SHAPES:
            {
                return nullptr;
            }
            }
            return nullptr;
        }
    } // namespace

    bool FieldBoundAnimation::Bind(FieldId field, const FieldIndex &index, int component,
                                   ModulatorPtr modulator, ComposeMode mode)
    {
        const FieldDescriptor *descriptor = FindField(field);
        if (!descriptor)
        {
            LOG_E("FieldBoundAnimation::Bind: unknown field %d", static_cast<int>(field));
            return false;
        }
        const int components = componentCount(descriptor->type);
        if (components == 0)
        {
            LOG_E("FieldBoundAnimation::Bind: %s is not a float field (a bool, int, enum or id cannot be animated)",
                  descriptor->path);
            return false;
        }
        if (descriptor->readOnly)
        {
            LOG_E("FieldBoundAnimation::Bind: %s is identity, not configuration", descriptor->path);
            return false;
        }
        if (component < 0 || component >= components)
        {
            LOG_E("FieldBoundAnimation::Bind: component %d is outside %s (%d components)",
                  component, descriptor->path, components);
            return false;
        }
        if (!modulator)
        {
            LOG_E("FieldBoundAnimation::Bind: %s given a null modulator", descriptor->path);
            return false;
        }
        if (descriptor->collection == FieldCollection::SHAPES && index.item < 0)
        {
            LOG_E("FieldBoundAnimation::Bind: %s given a negative shape id", descriptor->path);
            return false;
        }
        const int modeValue = static_cast<int>(mode);
        if (modeValue < 0 || modeValue >= COMPOSE_MODE_COUNT)
        {
            LOG_E("FieldBoundAnimation::Bind: %s given compose mode %d", descriptor->path, modeValue);
            return false;
        }
        FieldBinding binding;
        binding.field = field;
        binding.index = index;
        binding.component = component;
        binding.modulator = std::move(modulator);
        binding.mode = mode;
        binding.descriptor = descriptor;
        mBindings.push_back(std::move(binding));
        return true;
    }

    bool FieldBoundAnimation::RequireElements(FieldCollection collection, const FieldIndex &parent,
                                              int minCount, std::vector<SeedValue> seed)
    {
        const CollectionInfo *info = GetCollectionInfo(collection);
        if (isLightCollection(collection))
        {
            LOG_E("FieldBoundAnimation::RequireElements: lights are required by id; use RequireLight");
            return false;
        }
        if (!info || !isGrowable(collection))
        {
            LOG_E("FieldBoundAnimation::RequireElements: collection %d cannot be grown by an animation",
                  static_cast<int>(collection));
            return false;
        }
        if (minCount < 0)
        {
            LOG_E("FieldBoundAnimation::RequireElements: %s given a count of %d", info->name, minCount);
            return false;
        }
        for (const SeedValue &v : seed)
        {
            const FieldDescriptor *d = FindField(v.field);
            if (!d || d->collection != collection || v.component < 0 ||
                v.component >= componentCount(d->type))
            {
                LOG_E("FieldBoundAnimation::RequireElements: a seed value does not fit %s", info->name);
                return false;
            }
        }
        ElementRequirement requirement;
        requirement.collection = collection;
        requirement.parent = parent;
        requirement.minCount = minCount;
        requirement.seed = std::move(seed);
        mRequirements.push_back(std::move(requirement));
        return true;
    }

    bool FieldBoundAnimation::RequireLight(FieldCollection collection, uint32_t id, std::vector<SeedValue> seed)
    {
        const CollectionInfo *info = GetCollectionInfo(collection);
        if (!info || !isLightCollection(collection))
        {
            LOG_E("FieldBoundAnimation::RequireLight: collection %d holds no lights", static_cast<int>(collection));
            return false;
        }
        if (id == 0 || id > static_cast<uint32_t>(INT32_MAX))
        {
            LOG_E("FieldBoundAnimation::RequireLight: %s given id %u (0 is anonymous and an id must fit a FieldIndex item)",
                  info->name, id);
            return false;
        }
        for (const SeedValue &v : seed)
        {
            const FieldDescriptor *d = FindField(v.field);
            if (!d || d->collection != collection || v.component < 0 ||
                v.component >= componentCount(d->type))
            {
                LOG_E("FieldBoundAnimation::RequireLight: a seed value does not fit %s", info->name);
                return false;
            }
        }
        ElementRequirement requirement;
        requirement.collection = collection;
        requirement.parent.item = static_cast<int>(id);
        requirement.minCount = 0;
        requirement.id = id;
        requirement.byId = true;
        requirement.seed = std::move(seed);
        mRequirements.push_back(std::move(requirement));
        return true;
    }

    bool FieldBoundAnimation::SetBindingModulator(size_t binding, ModulatorPtr modulator)
    {
        if (binding >= mBindings.size() || !modulator)
        {
            return false;
        }
        mBindings[binding].modulator = std::move(modulator);
        return true;
    }

    void FieldBoundAnimation::OnDurationChanged(float duration)
    {
        if (mDurationRebuild)
        {
            // A copy, so the hook may clear or replace itself (ClearBindings drops it)
            // without destroying the callable it is running in.
            const DurationRebuild rebuild = mDurationRebuild;
            rebuild(*this, duration);
        }
    }

    bool FieldBoundAnimation::isCovered(const FieldBinding &binding) const
    {
        const FieldCollection collection = binding.descriptor->collection;
        for (const ElementRequirement &r : mRequirements)
        {
            if (r.collection == collection &&
                (!usesParentItem(collection) || r.parent.item == binding.index.item))
            {
                return true;
            }
        }
        return false;
    }

    void FieldBoundAnimation::applyRequirement(Config &cfg, const ElementRequirement &r) const
    {
        const CollectionInfo *info = GetCollectionInfo(r.collection);
        NeonRectConfig *rect = cfg.GetNeonRect(GetNeonTarget());
        FieldIndex parent = r.parent;
        parent.rect = GetNeonTarget();
        int have = 0;
        int target = 0; // the count the collection must reach
        if (r.byId)
        {
            if (!rect)
            {
                return; // a rect past the group
            }
            const int found = r.collection == FieldCollection::ARCS
                                  ? LightIds::FindIndex(rect->arcs, r.id)
                                  : LightIds::FindIndex(rect->segmentBoosts, r.id);
            if (found >= 0)
            {
                return; // the light is there: never touched
            }
            have = info->count(cfg, parent);
            target = have + 1;
        }
        else
        {
            if (usesParentItem(r.collection))
            {
                // parent.item is the light's id; the table addresses its stops by slot.
                if (!rect)
                {
                    return;
                }
                const uint32_t id = static_cast<uint32_t>(r.parent.item);
                parent.item = r.collection == FieldCollection::ARC_STOPS
                                  ? LightIds::FindIndex(rect->arcs, id)
                                  : LightIds::FindIndex(rect->segmentBoosts, id);
                if (parent.item < 0)
                {
                    return; // the light is gone: nothing to grow
                }
            }
            have = info->count(cfg, parent);
            target = r.minCount;
        }
        if (have < 0 || have >= target)
        {
            return; // no parent (a rect past the group), or nothing to add
        }
        if (!info->resize(cfg, parent, target))
        {
            if (!r.failedLogged)
            {
                r.failedLogged = true;
                LOG_E("FieldBoundAnimation: %s cannot grow to %d (cap %d); skipping", info->name,
                      target, info->cap);
            }
            return;
        }
        if (r.byId)
        {
            // The resize handed the new light a fresh id; it takes the one asked for.
            if (r.collection == FieldCollection::ARCS)
            {
                rect->arcs.back().id = r.id;
            }
            else
            {
                rect->segmentBoosts.back().id = r.id;
            }
        }
        for (int i = have; i < target; ++i)
        {
            FieldIndex element = parent;
            if (r.byId)
            {
                element.item = static_cast<int>(r.id);
            }
            else if (usesParentItem(r.collection))
            {
                element.item = r.parent.item; // the stops' parent light, by id
                element.stop = i;
            }
            else
            {
                (isStopCollection(r.collection) ? element.stop : element.item) = i;
            }
            for (const SeedValue &v : r.seed)
            {
                const FieldDescriptor *d = FindField(v.field);
                float *leaf = LocateChannel(cfg, *d, MakeChannelKey(*d, element, GetNeonTarget(), v.component, &cfg));
                if (leaf)
                {
                    *leaf = v.value;
                }
            }
        }
    }

    void FieldBoundAnimation::ClearBindings()
    {
        mBindings.clear();
        mSaved.clear();
        mRequirements.clear();
        mSavedCollections.clear();
        // The hook addresses bindings by position, so it goes with them: left
        // behind it would replace a binding added afterwards.
        mDurationRebuild = nullptr;
    }

    void FieldBoundAnimation::ApplyAt(Config &cfg, double elapsed, ChannelComposer *composer) const
    {
        for (const ElementRequirement &requirement : mRequirements)
        {
            applyRequirement(cfg, requirement);
        }
        for (const FieldBoundAnimation::FieldBinding &b : mBindings)
        {
            const ChannelKey key = keyOf(b, GetNeonTarget(), cfg);
            float *leaf = LocateChannel(cfg, *b.descriptor, key);
            if (!leaf)
            {
                if (!b.missingLogged && logsMissing(*b.descriptor) &&
                    (!underNeonRect(b.descriptor->collection) || cfg.GetNeonRect(key.rect)) &&
                    !followsMissingRect(b, cfg, GetNeonTarget()))
                {
                    b.missingLogged = true;
                    LOG_E("FieldBoundAnimation: no element for %s (rect=%d item=%d stop=%d); skipping",
                          b.descriptor->path, key.rect, key.item, key.stop);
                }
                continue;
            }
            b.missingLogged = false;
            const float value = b.modulator->Evaluate(elapsed);
            if (!std::isfinite(value))
            {
                if (!b.nonFiniteLogged)
                {
                    b.nonFiniteLogged = true;
                    LOG_E("FieldBoundAnimation: %s modulator gave a non-finite value; dropped",
                          b.descriptor->path);
                }
                continue;
            }
            switch (b.mode)
            {
            case ComposeMode::OVERRIDE:
            {
                *leaf = value;
                break;
            }
            case ComposeMode::ADD:
            {
                if (composer)
                {
                    composer->Accumulate(key, b.mode, value);
                }
                else
                {
                    *leaf += value;
                }
                break;
            }
            case ComposeMode::MULTIPLY:
            {
                if (composer)
                {
                    composer->Accumulate(key, b.mode, value);
                }
                else
                {
                    *leaf *= value;
                }
                break;
            }
            }
        }
    }

    void FieldBoundAnimation::CaptureBaseline(const Config &cfg)
    {
        mSavedCollections.clear();
        for (const ElementRequirement &r : mRequirements)
        {
            mSavedCollections.push_back(snapshotOf(cfg, r.collection, r.parent, GetNeonTarget()));
        }
        mSaved.assign(mBindings.size(), SavedChannel());
        for (size_t i = 0; i < mBindings.size(); ++i)
        {
            const FieldBoundAnimation::FieldBinding &b = mBindings[i];
            if (b.mode != ComposeMode::OVERRIDE || isCovered(b))
            {
                continue;
            }
            const ChannelKey key = keyOf(b, GetNeonTarget(), cfg);
            const float *leaf = LocateChannel(cfg, *b.descriptor, key);
            if (leaf)
            {
                mSaved[i].captured = true;
                mSaved[i].value = *leaf;
                mSaved[i].key = key;
            }
        }
    }

    void FieldBoundAnimation::RestoreBaseline(Config &cfg) const
    {
        // The whole collections first: a binding inside one is covered and
        // restores nothing of its own.
        for (const std::function<void(Config &)> &restore : mSavedCollections)
        {
            if (restore)
            {
                restore(cfg);
            }
        }
        const size_t n = mSaved.size() < mBindings.size() ? mSaved.size() : mBindings.size();
        for (size_t i = 0; i < n; ++i)
        {
            const FieldBoundAnimation::FieldBinding &b = mBindings[i];
            if (!mSaved[i].captured || b.mode != ComposeMode::OVERRIDE || isCovered(b))
            {
                continue;
            }
            float *leaf = LocateChannel(cfg, *b.descriptor, mSaved[i].key);
            if (leaf)
            {
                *leaf = mSaved[i].value;
            }
        }
    }

} // namespace EdgeLighting
