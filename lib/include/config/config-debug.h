#ifndef _EDGE_LIGHTING_CONFIG_DEBUG_H_
#define _EDGE_LIGHTING_CONFIG_DEBUG_H_

// The debug layer's configuration. Include config/config.h, which includes this.

#include "config/config-types.h"

namespace EdgeLighting
{
    /// Debug configuration - everything that exists to inspect the effect
    /// rather than to be part of it.
    ///
    /// Two kinds live here, and they reach the frame differently:
    ///
    ///   - @c showGradientLUT / @c showColorStops / @c showWireframe are
    ///     ANNOTATIONS, drawn on top of the neon layer by @ref DebugRenderer.
    ///     Nothing in the neon renderer knows about them.
    ///   - @c opaqueOnly is a debug MODE of the neon layer: it changes which
    ///     of that renderer's passes run. @ref NeonRenderer reads it directly.
    ///
    /// So the read arrows point both ways across this struct and
    /// @ref NeonConfig - the debug renderer reads neon state to know what it
    /// is annotating, and the neon renderer reads this one flag to know
    /// whether to stop after the fill. That is the cost of collecting the
    /// debug surface in one place, and it is the right trade: a host looking
    /// for "the debug knobs" finds all of them here, and none of them are
    /// mixed in among the fields that describe how the effect should look.
    typedef struct DebugConfig
    {
        /// Master switch for the overlay layer. Defaults ON, and so does
        /// @c showWireframe, so a registered @ref DebugRenderer draws the
        /// bounding box out of the box exactly as the old WireframeRenderer
        /// did. This is the mute for turning the whole layer off without
        /// disturbing which overlays were selected.
        ///
        /// Applies to the four overlays only. @c opaqueOnly is a mode of the
        /// neon renderer, not something this layer draws, so it is not gated
        /// by this flag.
        bool enable = true;

        /// Draw the baked gradient LUT texture as a horizontal strip at the
        /// centre of the rectangle, so the colour ring actually going to the
        /// shader can be eyeballed.
        bool showGradientLUT = false;

        /// Draw a coloured dot at each colour-stop position on the perimeter,
        /// so the mapping (perimeter position -> colour) can be verified
        /// against the LUT strip and the on-screen glow.
        bool showColorStops = false;

        /// Draw a 1 px bounding box around the rectangle. Deliberately SHARP
        /// even when @c RectGeometry::cornerRadius is set: it shows the extent
        /// the config asked for, not the rounded outline the neon traces, so
        /// the two can be compared.
        ///
        /// Defaults ON, unlike the two overlays above - this is the old
        /// @c WireframeConfig::enable, kept at its original default so a host
        /// that had the box sees no change. Still gated by @c enable.
        bool showWireframe = true;

        /// Colour of that box. Opaque green by default: it reads against the
        /// dark backdrop and against most glow colours, and it is obviously
        /// not part of the effect.
        glm::vec4 wireframeColor = glm::vec4(0.0f, 1.0f, 0.0f, 1.0f);

        /// The shape the bounding box is drawn around: a @c Shape::id, 0 meaning
        /// the first shape. A disabled shape hides the box.
        uint32_t shape = 0;

        /// Which neon rect the colour strip, the stop dots and the hue are drawn
        /// for: an INDEX into @c NeonConfig::rects, clamped to the group (an
        /// empty group annotates a default rect). The debug layer is the one
        /// layer that reads a neon rect's colour stops, blend space and hue
        /// rate, because annotating the glow needs exactly what the glow drew.
        int rect = 0;

        /// Draw the neon's shared buffer (@c SharedBufferId::NEON - the
        /// reduced buffer the other renderers read) as an inset in the
        /// bottom-left corner: its texels as they are, one block per texel,
        /// over black, in a 1 px frame. Shows what a reader of the buffer is
        /// handed - the line and the glow over the whole viewport at the
        /// resolution scale, no opaque fill, no cut or cutoffs. Nothing is
        /// drawn while the buffer is not ready (the neon off, or
        /// @c opaqueOnly). Still gated by @c enable. Not exposed through the C
        /// API.
        bool showSharedBuffer = false;

        /// The inset's width as a share of the viewport's, its height following
        /// the buffer's aspect - and shrunk to fit the viewport's height if
        /// that would not. Clamped to [0.1, 1].
        float sharedBufferInsetSize = 0.35f;

        /// Render ONLY the @c NeonRectConfig::opaqueMode fill and skip the neon
        /// emission entirely - no filament, no halo, no bloom. Isolates the
        /// fill's silhouette so it can be compared against where the light
        /// actually reaches.
        ///
        /// @ref DebugRenderer suppresses its two glow overlays while this is
        /// set - the LUT strip and the stop markers annotate the glow, and
        /// there is no glow to annotate here. The bounding box is NOT
        /// suppressed: it annotates the geometry, which is there whether or
        /// not anything is lit, so a fill-only frame still carries it unless
        /// @c showWireframe or @c enable is cleared. See the gating in
        /// @c DebugRenderer::Render.
        ///
        /// The two disagree at a sharp corner: @c cornerRadius 0 makes the
        /// fill's outer boundary square (the band is offset per-axis, see
        /// bandOuterDistance in the shaders) while the emission is shaped by
        /// the plain Euclidean SDF distance and stays radial. The wedge
        /// between the square mask and the round glow renders as fill with no
        /// light on it, and this flag is how you see its extent directly.
        ///
        /// No-ops when @c opaqueMode is NONE - there is no fill pass to keep,
        /// so nothing is drawn at all. The renderers read it at draw time and
        /// it triggers no rebuilds, so it is safe to toggle per-frame. Not
        /// exposed through the C API.
        bool opaqueOnly = false;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const DebugConfig &o) const;
        bool operator!=(const DebugConfig &o) const { return !(*this == o); }
    } DebugConfig;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_DEBUG_H_
