#ifndef _EDGE_LIGHTING_CAPI_DEMO_FIELD_ACCESS_H_
#define _EDGE_LIGHTING_CAPI_DEMO_FIELD_ACCESS_H_

// Thin wrappers over the generic field surface (el-field.h) for the hotkeys and
// the colour picker, the hand-written parts that still address fields by name
// (the field panel itself goes through capi-field-backend.cpp). They only spare
// each call site the index plumbing. Everything
// here goes through the public C ABI - a refused call is logged by the library
// and leaves the staging config untouched, so the wrappers return nothing.

#include "edge-lighting-capi.h"

namespace EdgeLightingCapiDemo
{
    namespace Field
    {
        /// Index of neon rect 0 (the only rect the C ABI addresses), @p item an
        /// arc / segment / lamp, @p stop a colour stop.
        inline el_field_index_t At(int32_t item = 0, int32_t stop = 0)
        {
            return el_field_index_t{0, item, stop};
        }

        // --- Scalars ------------------------------------------------------

        inline bool GetBool(el_effect_handle_t e, int32_t field, el_field_index_t idx = At())
        {
            el_bool_t v = 0;
            el_effect_get_bool(e, field, &idx, &v);
            return v != 0;
        }
        inline void SetBool(el_effect_handle_t e, int32_t field, bool v, el_field_index_t idx = At())
        {
            el_effect_set_bool(e, field, &idx, v ? 1 : 0);
        }

        inline int32_t GetInt(el_effect_handle_t e, int32_t field, el_field_index_t idx = At())
        {
            int32_t v = 0;
            el_effect_get_i32(e, field, &idx, &v);
            return v;
        }
        inline void SetInt(el_effect_handle_t e, int32_t field, int32_t v, el_field_index_t idx = At())
        {
            el_effect_set_i32(e, field, &idx, v);
        }

        inline float GetFloat(el_effect_handle_t e, int32_t field, el_field_index_t idx = At())
        {
            float v = 0.0f;
            el_effect_get_f32(e, field, &idx, &v);
            return v;
        }
        inline void SetFloat(el_effect_handle_t e, int32_t field, float v, el_field_index_t idx = At())
        {
            el_effect_set_f32(e, field, &idx, v);
        }

        /// A float read that reports whether it succeeded, for the hotkey nudge.
        inline bool TryGetFloat(el_effect_handle_t e, int32_t field, float *out)
        {
            const el_field_index_t idx = At();
            return el_effect_get_f32(e, field, &idx, out) == EL_SUCCESS;
        }

        // --- Vectors ------------------------------------------------------

        inline void SetVec4(el_effect_handle_t e, int32_t field, const float *v, el_field_index_t idx = At())
        {
            el_effect_set_vec4(e, field, &idx, v);
        }

        // --- Geometry (the neon rect) --------------------------------------

        struct Geometry
        {
            float width = 0.0f;
            float height = 0.0f;
            float x = 0.0f;
            float y = 0.0f;
            float cornerRadius = 0.0f;
        };

        inline Geometry GetGeometry(el_effect_handle_t e)
        {
            Geometry g;
            float pos[2] = {0.0f, 0.0f};
            g.width = GetFloat(e, EL_CFG_NEON_RECT_GEOMETRY_WIDTH);
            g.height = GetFloat(e, EL_CFG_NEON_RECT_GEOMETRY_HEIGHT);
            const el_field_index_t idx = At();
            el_effect_get_vec2(e, EL_CFG_NEON_RECT_GEOMETRY_POSITION, &idx, pos);
            g.x = pos[0];
            g.y = pos[1];
            g.cornerRadius = GetFloat(e, EL_CFG_NEON_RECT_GEOMETRY_CORNER_RADIUS);
            return g;
        }

        inline void SetGeometry(el_effect_handle_t e, const Geometry &g)
        {
            const float pos[2] = {g.x, g.y};
            SetFloat(e, EL_CFG_NEON_RECT_GEOMETRY_WIDTH, g.width);
            SetFloat(e, EL_CFG_NEON_RECT_GEOMETRY_HEIGHT, g.height);
            const el_field_index_t idx = At();
            el_effect_set_vec2(e, EL_CFG_NEON_RECT_GEOMETRY_POSITION, &idx, pos);
            SetFloat(e, EL_CFG_NEON_RECT_GEOMETRY_CORNER_RADIUS, g.cornerRadius);
        }

        // --- The rect's own colour stops (what the colour picker applies) ----

        /// A stop as {position, r, g, b, a}.
        struct Stop
        {
            float position = 0.0f;
            float rgba[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        };

        /// Grown stops are seeded by the library (position 0, white).
        inline void ResizeStops(el_effect_handle_t e, int32_t n)
        {
            const el_field_index_t parent = At();
            el_effect_resize(e, EL_COLLECTION_RECT_STOPS, &parent, n);
        }

        inline void SetStop(el_effect_handle_t e, int32_t stop, const Stop &s)
        {
            SetFloat(e, EL_CFG_NEON_RECT_STOP_POSITION, s.position, At(0, stop));
            SetVec4(e, EL_CFG_NEON_RECT_STOP_COLOR, s.rgba, At(0, stop));
        }

        // --- Caps, read from the library rather than hard-coded -----------------

        inline int32_t Cap(int32_t collection)
        {
            el_collection_info_t info = {};
            el_collection_info(collection, &info);
            return info.cap;
        }
    } // namespace Field
} // namespace EdgeLightingCapiDemo

#endif // _EDGE_LIGHTING_CAPI_DEMO_FIELD_ACCESS_H_
