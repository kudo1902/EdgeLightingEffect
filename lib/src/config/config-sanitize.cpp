#include "config/config-fields.h"

#include "util/log-util.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace EdgeLighting
{
    namespace
    {
        /// Every FieldId is below this, so a flag per id fits a plain array (no set that
        /// allocates, which the per-frame call below cannot afford).
        constexpr size_t LOGGED_IDS = 1024;
        static_assert(static_cast<size_t>(FieldId::SPOTLIGHT_LAMP_CLIPPED) < LOGGED_IDS, "FieldId grew past the logged-once array");
        bool gLogged[LOGGED_IDS] = {};

        /// A Config with one element in every collection, each the element a resize
        /// seeds (a colour stop is position 0, colour 1). The default of a leaf is read
        /// from here with index {0, 0, 0}, so a default never drifts from the structs.
        const Config &GetDefaultFrame()
        {
            static const Config frame = []
            {
                Config c;
                // Emptied first: a default rect's own stops would survive the resize to 1.
                GetCollectionInfo(FieldCollection::RECT_STOPS)->resize(c, FieldIndex{}, 0);
                for (const CollectionInfo *info : {GetCollectionInfo(FieldCollection::ARCS), GetCollectionInfo(FieldCollection::SEGMENTS),
                                                   GetCollectionInfo(FieldCollection::RECT_STOPS), GetCollectionInfo(FieldCollection::LAMPS)})
                {
                    info->resize(c, FieldIndex{}, 1);
                }
                for (const CollectionInfo *info : {GetCollectionInfo(FieldCollection::ARC_STOPS), GetCollectionInfo(FieldCollection::SEGMENT_STOPS)})
                {
                    info->resize(c, FieldIndex{}, 1);
                }
                return c;
            }();
            return frame;
        }

        /// What one component did, for the log.
        typedef enum class Fix
        {
            NONE,
            NAN_TO_DEFAULT,
            INF_TO_BOUND,
            CLAMPED
        } Fix;

        Fix SanitizeFloat(float &value, double min, double max, float fallback, SanitizeMode mode)
        {
            if (std::isnan(value))
            {
                value = fallback;
                return Fix::NAN_TO_DEFAULT;
            }
            if (std::isinf(value))
            {
                value = static_cast<float>(value > 0.0f ? max : min);
                return Fix::INF_TO_BOUND;
            }
            if (mode == SanitizeMode::NON_FINITE_ONLY)
            {
                return Fix::NONE;
            }
            const double v = static_cast<double>(value);
            if (v < min)
            {
                value = static_cast<float>(min);
                return Fix::CLAMPED;
            }
            if (v > max)
            {
                value = static_cast<float>(max);
                return Fix::CLAMPED;
            }
            return Fix::NONE;
        }

        template <typename Int>
        Fix SanitizeInteger(Int &value, double min, double max, SanitizeMode mode)
        {
            if (mode == SanitizeMode::NON_FINITE_ONLY)
            {
                return Fix::NONE;
            }
            const double v = static_cast<double>(value);
            if (v < min)
            {
                value = static_cast<Int>(min);
                return Fix::CLAMPED;
            }
            if (v > max)
            {
                value = static_cast<Int>(max);
                return Fix::CLAMPED;
            }
            return Fix::NONE;
        }

        /// Sanitises the leaf @p field at @p index and returns what it did to it (the
        /// strongest fix over a vector's components).
        Fix SanitizeLeaf(Config &config, const FieldDescriptor &field, const FieldIndex &index, const Config &defaults, bool apply, SanitizeMode mode)
        {
            void *address = field.locate(config, index);
            if (!address)
            {
                return Fix::NONE;
            }
            Fix worst = Fix::NONE;
            const auto note = [&worst](Fix fix)
            {
                if (fix != Fix::NONE && (worst == Fix::NONE || fix == Fix::NAN_TO_DEFAULT))
                {
                    worst = fix;
                }
            };
            switch (field.type)
            {
            case FieldType::FLOAT:
            {
                const float fallback = *static_cast<const float *>(field.locateConst(defaults, FieldIndex{}));
                float value = *static_cast<float *>(address);
                note(SanitizeFloat(value, field.min, field.max, fallback, mode));
                if (apply)
                {
                    *static_cast<float *>(address) = value;
                }
                break;
            }
            case FieldType::VEC2:
            case FieldType::VEC3:
            case FieldType::VEC4:
            {
                const int components = field.type == FieldType::VEC2 ? 2 : (field.type == FieldType::VEC3 ? 3 : 4);
                float *value = static_cast<float *>(address);
                const float *fallback = static_cast<const float *>(field.locateConst(defaults, FieldIndex{}));
                for (int k = 0; k < components; ++k)
                {
                    float component = value[k];
                    note(SanitizeFloat(component, field.min, field.max, fallback[k], mode));
                    if (apply)
                    {
                        value[k] = component;
                    }
                }
                break;
            }
            case FieldType::INT:
            {
                int value = *static_cast<int *>(address);
                note(SanitizeInteger(value, field.min, field.max, mode));
                if (apply)
                {
                    *static_cast<int *>(address) = value;
                }
                break;
            }
            case FieldType::UINT:
            {
                uint32_t value = *static_cast<uint32_t *>(address);
                note(SanitizeInteger(value, field.min, field.max, mode));
                if (apply)
                {
                    *static_cast<uint32_t *>(address) = value;
                }
                break;
            }
            default:
            {
                break;
            }
            }
            return worst;
        }

        void LogOnce(const FieldDescriptor &field, Fix fix)
        {
            bool &logged = gLogged[static_cast<size_t>(field.id)];
            if (logged)
            {
                return;
            }
            logged = true;
            const char *what = fix == Fix::NAN_TO_DEFAULT ? "NaN replaced by the default"
                               : fix == Fix::INF_TO_BOUND ? "infinity replaced by the bound"
                                                          : "clamped to [min, max]";
            LOG_W("SanitizeConfig: %s: %s (logged once per field)", field.path, what);
        }

        int Count(FieldCollection collection, const Config &config, const FieldIndex &parent)
        {
            const CollectionInfo *info = GetCollectionInfo(collection);
            return info ? info->count(config, parent) : -1;
        }

        bool SanitizeField(Config &config, const FieldDescriptor &field, const Config &defaults, bool apply, SanitizeMode mode)
        {
            bool changed = false;
            const auto visit = [&](const FieldIndex &index)
            {
                const Fix fix = SanitizeLeaf(config, field, index, defaults, apply, mode);
                if (fix != Fix::NONE)
                {
                    if (apply)
                    {
                        LogOnce(field, fix);
                    }
                    changed = true;
                }
            };
            // The default is read at index 0 of every level, which GetDefaultFrame fills.
            const int rects = static_cast<int>(config.neon.rects.size());
            FieldIndex index;
            switch (field.collection)
            {
            case FieldCollection::NONE:
            {
                visit(index);
                break;
            }
            case FieldCollection::LAMPS:
            case FieldCollection::SHAPES:
            {
                const int items = Count(field.collection, config, index);
                for (index.item = 0; index.item < items; ++index.item)
                {
                    visit(index);
                }
                break;
            }
            default:
            {
                for (index.rect = 0; index.rect < rects; ++index.rect)
                {
                    if (field.collection == FieldCollection::NEON_RECTS)
                    {
                        visit(index);
                        continue;
                    }
                    const FieldCollection own = field.collection == FieldCollection::ARC_STOPS ? FieldCollection::ARCS
                                                : field.collection == FieldCollection::SEGMENT_STOPS ? FieldCollection::SEGMENTS
                                                                                                     : field.collection;
                    const bool stops = field.collection == FieldCollection::RECT_STOPS || own != field.collection;
                    const int items = own == FieldCollection::RECT_STOPS ? 1 : Count(own, config, index);
                    for (index.item = 0; index.item < items; ++index.item)
                    {
                        if (!stops)
                        {
                            visit(index);
                            continue;
                        }
                        const int count = Count(field.collection, config, index);
                        for (index.stop = 0; index.stop < count; ++index.stop)
                        {
                            visit(index);
                        }
                        index.stop = 0;
                    }
                    index.item = 0;
                }
                break;
            }
            }
            return changed;
        }
    } // namespace

    namespace
    {
        bool Walk(Config &config, bool apply, SanitizeMode mode)
        {
            const Config &defaults = GetDefaultFrame();
            size_t count = 0;
            const FieldDescriptor *fields = GetFieldDescriptors(count);
            bool changed = false;
            for (size_t i = 0; i < count; ++i)
            {
                const FieldDescriptor &field = fields[i];
                const bool numeric = field.type == FieldType::FLOAT || field.type == FieldType::VEC2 || field.type == FieldType::VEC3 ||
                                     field.type == FieldType::VEC4 || field.type == FieldType::INT || field.type == FieldType::UINT;
                if (!numeric || field.readOnly)
                {
                    continue;
                }
                changed = SanitizeField(config, field, defaults, apply, mode) || changed;
                if (changed && !apply)
                {
                    return true;
                }
            }
            return changed;
        }
    } // namespace

    bool SanitizeConfig(Config &config, SanitizeMode mode)
    {
        return Walk(config, true, mode);
    }

    bool NeedsSanitizing(const Config &config, SanitizeMode mode)
    {
        // Walk(false) only reads: apply is false, so no leaf is written.
        return Walk(const_cast<Config &>(config), false, mode);
    }

} // namespace EdgeLighting
