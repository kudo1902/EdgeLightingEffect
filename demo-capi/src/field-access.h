#ifndef _EDGE_LIGHTING_CAPI_DEMO_FIELD_ACCESS_H_
#define _EDGE_LIGHTING_CAPI_DEMO_FIELD_ACCESS_H_

// Thin wrappers over the generic field surface (el-field.h). The panels stay
// hand-written; these only spare each call site the index plumbing. Everything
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

        inline void GetVec2(el_effect_handle_t e, int32_t field, float *out, el_field_index_t idx = At())
        {
            el_effect_get_vec2(e, field, &idx, out);
        }
        inline void SetVec2(el_effect_handle_t e, int32_t field, const float *v, el_field_index_t idx = At())
        {
            el_effect_set_vec2(e, field, &idx, v);
        }
        inline void GetVec3(el_effect_handle_t e, int32_t field, float *out, el_field_index_t idx = At())
        {
            el_effect_get_vec3(e, field, &idx, out);
        }
        inline void SetVec3(el_effect_handle_t e, int32_t field, const float *v, el_field_index_t idx = At())
        {
            el_effect_set_vec3(e, field, &idx, v);
        }
        inline void GetVec4(el_effect_handle_t e, int32_t field, float *out, el_field_index_t idx = At())
        {
            el_effect_get_vec4(e, field, &idx, out);
        }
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
            GetVec2(e, EL_CFG_NEON_RECT_GEOMETRY_POSITION, pos);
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
            SetVec2(e, EL_CFG_NEON_RECT_GEOMETRY_POSITION, pos);
            SetFloat(e, EL_CFG_NEON_RECT_GEOMETRY_CORNER_RADIUS, g.cornerRadius);
        }

        // --- Cutoffs: (enable, size, softness) triples ----------------------

        struct CutoffFields
        {
            int32_t enable;
            int32_t size;
            int32_t softness;
        };

        constexpr CutoffFields GLOW_INSIDE_CUTOFF = {EL_CFG_NEON_RECT_INSIDE_CUTOFF_ENABLE,
                                                     EL_CFG_NEON_RECT_INSIDE_CUTOFF_SIZE,
                                                     EL_CFG_NEON_RECT_INSIDE_CUTOFF_SOFTNESS};
        constexpr CutoffFields GLOW_OUTSIDE_CUTOFF = {EL_CFG_NEON_RECT_OUTSIDE_CUTOFF_ENABLE,
                                                      EL_CFG_NEON_RECT_OUTSIDE_CUTOFF_SIZE,
                                                      EL_CFG_NEON_RECT_OUTSIDE_CUTOFF_SOFTNESS};
        constexpr CutoffFields FILL_INSIDE_CUTOFF = {EL_CFG_NEON_RECT_OPAQUE_INSIDE_CUTOFF_ENABLE,
                                                     EL_CFG_NEON_RECT_OPAQUE_INSIDE_CUTOFF_SIZE,
                                                     EL_CFG_NEON_RECT_OPAQUE_INSIDE_CUTOFF_SOFTNESS};
        constexpr CutoffFields FILL_OUTSIDE_CUTOFF = {EL_CFG_NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_ENABLE,
                                                      EL_CFG_NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SIZE,
                                                      EL_CFG_NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SOFTNESS};

        inline void GetCutoff(el_effect_handle_t e, const CutoffFields &f,
                              bool *enable, float *size, float *softness)
        {
            *enable = GetBool(e, f.enable);
            *size = GetFloat(e, f.size);
            *softness = GetFloat(e, f.softness);
        }

        inline void SetCutoff(el_effect_handle_t e, const CutoffFields &f,
                              bool enable, float size, float softness)
        {
            SetBool(e, f.enable, enable);
            SetFloat(e, f.size, size);
            SetFloat(e, f.softness, softness);
        }

        // --- Colour stops of the rect, an arc or a segment ------------------

        enum class StopList
        {
            RECT,
            ARC,
            SEGMENT
        };

        struct StopFields
        {
            int32_t collection;
            int32_t position;
            int32_t color;
        };

        inline StopFields StopFieldsOf(StopList list)
        {
            switch (list)
            {
            case StopList::ARC:
            {
                return {EL_COLLECTION_ARC_STOPS, EL_CFG_NEON_RECT_ARC_STOP_POSITION,
                        EL_CFG_NEON_RECT_ARC_STOP_COLOR};
            }
            case StopList::SEGMENT:
            {
                return {EL_COLLECTION_SEGMENT_STOPS, EL_CFG_NEON_RECT_SEGMENT_STOP_POSITION,
                        EL_CFG_NEON_RECT_SEGMENT_STOP_COLOR};
            }
            case StopList::RECT:
            default:
            {
                return {EL_COLLECTION_RECT_STOPS, EL_CFG_NEON_RECT_STOP_POSITION,
                        EL_CFG_NEON_RECT_STOP_COLOR};
            }
            }
        }

        /// A stop as {position, r, g, b, a}. @p item is the arc / segment the
        /// stop belongs to (ignored for the rect's own stops).
        struct Stop
        {
            float position = 0.0f;
            float rgba[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        };

        inline int32_t StopCount(el_effect_handle_t e, StopList list, int32_t item = 0)
        {
            const el_field_index_t parent = At(item);
            int32_t n = 0;
            el_effect_get_count(e, StopFieldsOf(list).collection, &parent, &n);
            return n;
        }

        /// Grown stops are seeded by the library (position 0, white).
        inline void ResizeStops(el_effect_handle_t e, StopList list, int32_t item, int32_t n)
        {
            const el_field_index_t parent = At(item);
            el_effect_resize(e, StopFieldsOf(list).collection, &parent, n);
        }

        inline Stop GetStop(el_effect_handle_t e, StopList list, int32_t item, int32_t stop)
        {
            const StopFields f = StopFieldsOf(list);
            Stop s;
            s.position = GetFloat(e, f.position, At(item, stop));
            GetVec4(e, f.color, s.rgba, At(item, stop));
            return s;
        }

        inline void SetStop(el_effect_handle_t e, StopList list, int32_t item, int32_t stop, const Stop &s)
        {
            const StopFields f = StopFieldsOf(list);
            SetFloat(e, f.position, s.position, At(item, stop));
            SetVec4(e, f.color, s.rgba, At(item, stop));
        }

        // --- Collections ----------------------------------------------------

        inline int32_t Count(el_effect_handle_t e, int32_t collection)
        {
            const el_field_index_t parent = At();
            int32_t n = 0;
            el_effect_get_count(e, collection, &parent, &n);
            return n;
        }

        inline void Resize(el_effect_handle_t e, int32_t collection, int32_t n)
        {
            const el_field_index_t parent = At();
            el_effect_resize(e, collection, &parent, n);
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
