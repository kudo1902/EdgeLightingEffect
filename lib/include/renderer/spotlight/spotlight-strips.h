#ifndef _EDGE_LIGHTING_SPOTLIGHT_STRIPS_H_
#define _EDGE_LIGHTING_SPOTLIGHT_STRIPS_H_

#include "config/config.h"
#include "renderer/spotlight/spotlight-tuning.h"
#include <glm/glm.hpp>
#include <vector>

namespace EdgeLighting
{
    /// The spotlight's geometry on the CPU: how far each lamp's light reaches, solved
    /// by inverting spotlight.frag's falloff, and the strips built round it. No GL
    /// call, so a CPU test can hold the bound to the falloff
    /// (tests/spotlight-strips-test.cpp). @ref SpotlightRenderer uploads and draws
    /// the result.
    namespace SpotlightStrips
    {
        /// One vertex of a lamp's strip. Everything but @c pos and @c local is
        /// constant across the strip.
        typedef struct StripVertex
        {
            float pos[2];   ///< App px, top-left origin, +y down.
            float local[2]; ///< (along, across) px in the lamp's frame.
            float p0[4];    ///< tanHalfBeam, throwLength, softK, intensity.
            float p1[4];    ///< apertureWidth, bloom, bloomRadius, bloomWindow.
            float color[3]; ///< Linear RGB.
            /// How much of @c SpotlightConfig::clipArea this lamp honours: 1 for a
            /// clipped lamp, 0 for one that crosses the area freely. The shader
            /// blends by it (`mix(1.0, mask, w)`).
            float clipWeight;
            /// Exponent on the cone's spread term: @c SpotLight::spreadFalloff,
            /// clamped by the solve.
            float spreadFalloff;
        } StripVertex;

        static_assert(sizeof(StripVertex) == 17 * sizeof(float),
                      "StripVertex must be tightly packed - SpotlightRenderer::ensureAttributes' "
                      "attribute pointers use sizeof(StripVertex) as the stride.");

        inline constexpr int VERTS_PER_LAMP = SPOT_STRIP_SEGMENTS * 6;    ///< Two triangles per segment.
        inline constexpr int MAX_VERTS = SPOT_MAX_LAMPS * VERTS_PER_LAMP; ///< The most @ref BuildStrips writes.

        /// @c ClipArea resolved into the form the shader uniforms and the strip
        /// solve want: a CENTRED box with a clamped radius. Shared across the rig;
        /// the only per-lamp part of the clip is @c SpotLight::clipped.
        typedef struct ClipSolve
        {
            bool keepInside;  ///< Which side of the area survives.
            glm::vec2 center; ///< App px.
            glm::vec2 half;   ///< Half extent, app px, never negative.
            float radius;     ///< Corner radius, clamped to the shorter half extent.
            float softness;   ///< Feather width in px, never negative.
        } ClipSolve;

        /// Derive the clip area. ONE function for two callers that must not
        /// disagree: @ref SpotlightRenderer uploads it and @ref BuildStrips bounds
        /// geometry against it.
        ///
        /// A zero or negative size is derived like any other rather than read as
        /// "no clip": under KEEP_INSIDE a lamp clipped to nothing writes nothing.
        /// Whether the clip APPLIES is @c SpotLight::clipped's alone, per lamp.
        ClipSolve DeriveClip(const ClipArea &area);

        /// Replace @p out with the strips of every lamp of @p spotlight that draws:
        /// VERTS_PER_LAMP vertices each, at most MAX_VERTS. The clip area must be
        /// resolved already (a followed shape's outline copied in).
        ///
        /// Outside its strip a lamp writes less than its share of
        /// SPOT_VISIBILITY_FLOOR, so the rig's whole clipped remainder stays under
        /// half an 8-bit step. @p out keeps its capacity: under an animation this
        /// runs every frame.
        void BuildStrips(const SpotlightConfig &spotlight, std::vector<StripVertex> &out);
    } // namespace SpotlightStrips
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_SPOTLIGHT_STRIPS_H_
