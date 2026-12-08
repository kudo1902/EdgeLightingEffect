#ifndef _EDGE_LIGHTING_LIGHT_IDS_H_
#define _EDGE_LIGHTING_LIGHT_IDS_H_

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace EdgeLighting
{
    /// Id helpers for the lights of a rect (@c Arc and @c SegmentBoost: any type
    /// with a @c uint32_t @c id member). The data stays plain: the config holds
    /// the ids and these free functions manage them, so there is no counter to
    /// store and nothing to keep in step through a config rebuild.
    ///
    /// Ids are derived from the list: one past the highest live id. Releasing
    /// the highest id therefore frees it for the next add, so do not keep using
    /// an id after its light is erased. Id 0 means "no identity yet" and is never
    /// handed out or matched. Uniqueness is not enforced by the data model (a
    /// copied element carries its id along); @ref HasUniqueIds checks it.
    namespace LightIds
    {
        /// The first id handed out to an empty list.
        constexpr uint32_t FIRST_ID = 1;

        /// Index of the light owning @p id, or -1. Id 0 never matches.
        template <typename Light>
        int FindIndex(const std::vector<Light> &lights, uint32_t id)
        {
            if (id == 0)
            {
                return -1;
            }
            for (size_t i = 0; i < lights.size(); ++i)
            {
                if (lights[i].id == id)
                {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }

        /// One past the highest live id (FIRST_ID for an empty list), or 0 when the
        /// list is already at @p cap. When the highest id is UINT32_MAX (a config
        /// carrying it from elsewhere) one past it would wrap to 0, so the lowest
        /// free id from FIRST_ID up is taken instead.
        template <typename Light>
        uint32_t NextFreeId(const std::vector<Light> &lights, int cap)
        {
            if (static_cast<int>(lights.size()) >= cap)
            {
                return 0;
            }
            uint32_t highest = FIRST_ID - 1;
            for (const Light &light : lights)
            {
                if (light.id > highest)
                {
                    highest = light.id;
                }
            }
            if (highest != UINT32_MAX)
            {
                return highest + 1;
            }
            uint32_t id = FIRST_ID;
            while (FindIndex(lights, id) >= 0)
            {
                ++id;
            }
            return id;
        }

        /// Append @p light under a fresh id (its own id is overwritten) and return
        /// the id, or 0 with nothing appended when the list is at @p cap.
        template <typename Light>
        uint32_t Add(std::vector<Light> &lights, Light light, int cap)
        {
            const uint32_t id = NextFreeId(lights, cap);
            if (id == 0)
            {
                return 0;
            }
            light.id = id;
            lights.push_back(std::move(light));
            return id;
        }

        /// Erase the light owning @p id; the others keep their ids. False when absent.
        template <typename Light>
        bool EraseById(std::vector<Light> &lights, uint32_t id)
        {
            const int index = FindIndex(lights, id);
            if (index < 0)
            {
                return false;
            }
            lights.erase(lights.begin() + index);
            return true;
        }

        /// Give every element whose id is 0 a fresh id (a hand-built list, or a
        /// generic grow). Stops at @p cap's worth of ids; returns the count assigned.
        template <typename Light>
        int AssignMissingIds(std::vector<Light> &lights)
        {
            int assigned = 0;
            for (Light &light : lights)
            {
                if (light.id != 0)
                {
                    continue;
                }
                uint32_t highest = FIRST_ID - 1;
                for (const Light &other : lights)
                {
                    if (other.id > highest)
                    {
                        highest = other.id;
                    }
                }
                light.id = highest == UINT32_MAX ? 0 : highest + 1;
                assigned += light.id != 0 ? 1 : 0;
            }
            return assigned;
        }

        /// True when no two elements share a non-zero id.
        template <typename Light>
        bool HasUniqueIds(const std::vector<Light> &lights)
        {
            for (size_t i = 0; i < lights.size(); ++i)
            {
                if (lights[i].id == 0)
                {
                    continue;
                }
                for (size_t j = i + 1; j < lights.size(); ++j)
                {
                    if (lights[j].id == lights[i].id)
                    {
                        return false;
                    }
                }
            }
            return true;
        }
    } // namespace LightIds
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_LIGHT_IDS_H_
