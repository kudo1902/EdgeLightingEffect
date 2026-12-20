#ifndef _EDGE_LIGHTING_RENDERER_ID_H_
#define _EDGE_LIGHTING_RENDERER_ID_H_

#include <cstdint>

namespace EdgeLighting
{

    /// Which of the library's own visual layers a renderer draws.
    ///
    /// One bit per layer, so a set of layers is a mask: append a new layer on
    /// the next free bit below DEBUG (and below bit 31, which @ref RendererId reserves for a
    /// host's own renderers). DEBUG holds bit 30 so no content layer ever
    /// renumbers it.
    ///
    /// Built-in layers only: a host's own renderer has no enumerator, it is
    /// named by the @ref RendererId its registration returns.
    typedef enum class RendererLayer : uint32_t
    {
        NEON = 1 << 0,
        DROPLETS = 1 << 1,
        LENS_FLARE = 1 << 2,
        SPOTLIGHT = 1 << 3,
        DEBUG = 1 << 30
    } RendererLayer;

    /// A renderer's identity in @ref RendererRegistry and in the effect's
    /// layer calls (@ref EdgeLightingEffect::AddRenderer by id,
    /// @ref EdgeLightingEffect::SetLayerOrder, ...).
    ///
    /// A built-in renderer's id IS its @ref RendererLayer bit, so one converts
    /// to the other by a cast. A host's own renderer gets an id with bit 31 set
    /// (@ref CUSTOM_ID_BIT): the one bit no @ref RendererLayer value carries,
    /// so a custom id can never be mistaken for a layer bit, and a layer
    /// added later on bits 4..29 can never collide with one.
    typedef enum class RendererId : uint32_t
    {
        NONE = 0
    } RendererId;

    /// Bit 31: set on every id the registry allocates for a host's renderer.
    constexpr uint32_t CUSTOM_ID_BIT = 0x80000000u;

    constexpr RendererId ToId(RendererLayer layer)
    {
        return static_cast<RendererId>(layer);
    }

    /// Whether @p id is in the library's own range (a layer bit), as opposed
    /// to one a host registered. @ref RendererId::NONE is neither.
    constexpr bool IsBuiltin(RendererId id)
    {
        return id != RendererId::NONE && (static_cast<uint32_t>(id) & CUSTOM_ID_BIT) == 0;
    }

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_RENDERER_ID_H_
