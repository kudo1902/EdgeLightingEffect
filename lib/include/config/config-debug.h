#ifndef _EDGE_LIGHTING_CONFIG_DEBUG_H_
#define _EDGE_LIGHTING_CONFIG_DEBUG_H_

// The debug layer's configuration. Include config/config.h, which includes this.

#include "config/config-types.h"

namespace EdgeLighting
{
    /// Debug configuration: what exists to inspect the effect rather than be
    /// part of it. @c showGradientLUT, @c showColorStops, @c showWireframe and
    /// @c showSharedBuffer are annotations @ref DebugRenderer draws on top;
    /// @c opaqueOnly is a mode of the neon layer, which reads it to pick its
    /// passes.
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

        /// Draw ONLY the @c NeonRectConfig::opaqueMode fill - no filament, halo or
        /// bloom - to compare the fill's silhouette with where the light reaches (at
        /// a sharp corner the fill is square and the glow radial). The LUT strip and
        /// stop markers go with the glow; the bounding box stays. Nothing is drawn
        /// with @c opaqueMode NONE. Read at draw time, rebuilds nothing.
        bool opaqueOnly = false;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const DebugConfig &o) const;
        bool operator!=(const DebugConfig &o) const { return !(*this == o); }
    } DebugConfig;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_DEBUG_H_
