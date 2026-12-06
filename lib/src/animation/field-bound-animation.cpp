#include "animation/field-bound-animation.h"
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

        // Whether a missing element is worth a log line. The neon scalar of a
        // rect that is not there stays silent (it always was), as does a
        // preserved id that is not there; every other missing element logs once.
        bool logsMissing(const FieldDescriptor &d)
        {
            switch (d.collection)
            {
            case FieldCollection::NONE:
            case FieldCollection::NEON_RECTS:
            case FieldCollection::PRESERVED_SEGMENTS:
            {
                return false;
            }
            case FieldCollection::ARCS:
            case FieldCollection::SEGMENTS:
            case FieldCollection::RECT_STOPS:
            case FieldCollection::ARC_STOPS:
            case FieldCollection::SEGMENT_STOPS:
            case FieldCollection::PRESERVED_STOPS:
            case FieldCollection::LAMPS:
            {
                return true;
            }
            }
            return false;
        }

        ChannelKey keyOf(const FieldBoundAnimation::FieldBinding &b, int neonTarget)
        {
            return MakeChannelKey(*b.descriptor, b.index, neonTarget, b.component);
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

    void FieldBoundAnimation::ClearBindings()
    {
        mBindings.clear();
        mSaved.clear();
    }

    void FieldBoundAnimation::ApplyAt(Config &cfg, double elapsed) const
    {
        ChannelComposer *composer = ChannelComposer::GetActiveFor(cfg);
        for (const FieldBoundAnimation::FieldBinding &b : mBindings)
        {
            const ChannelKey key = keyOf(b, GetNeonTarget());
            float *leaf = LocateChannel(cfg, *b.descriptor, key);
            if (!leaf)
            {
                if (!b.missingLogged && logsMissing(*b.descriptor))
                {
                    b.missingLogged = true;
                    LOG_E("FieldBoundAnimation: no element for %s (rect=%d item=%d stop=%d); skipping",
                          b.descriptor->path, key.rect, key.item, key.stop);
                }
                continue;
            }
            b.missingLogged = false;
            const float value = b.modulator->Evaluate(elapsed);
            if (b.mode != ComposeMode::OVERRIDE && !std::isfinite(value))
            {
                if (!b.nonFiniteLogged)
                {
                    b.nonFiniteLogged = true;
                    LOG_E("FieldBoundAnimation: %s modulator gave a non-finite value; term dropped",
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
        mSaved.assign(mBindings.size(), SavedChannel());
        for (size_t i = 0; i < mBindings.size(); ++i)
        {
            const FieldBoundAnimation::FieldBinding &b = mBindings[i];
            if (b.mode != ComposeMode::OVERRIDE)
            {
                continue;
            }
            const float *leaf = LocateChannel(cfg, *b.descriptor, keyOf(b, GetNeonTarget()));
            if (leaf)
            {
                mSaved[i].captured = true;
                mSaved[i].value = *leaf;
            }
        }
    }

    void FieldBoundAnimation::RestoreBaseline(Config &cfg) const
    {
        const size_t n = mSaved.size() < mBindings.size() ? mSaved.size() : mBindings.size();
        for (size_t i = 0; i < n; ++i)
        {
            const FieldBoundAnimation::FieldBinding &b = mBindings[i];
            if (!mSaved[i].captured || b.mode != ComposeMode::OVERRIDE)
            {
                continue;
            }
            float *leaf = LocateChannel(cfg, *b.descriptor, keyOf(b, GetNeonTarget()));
            if (leaf)
            {
                *leaf = mSaved[i].value;
            }
        }
    }

} // namespace EdgeLighting
