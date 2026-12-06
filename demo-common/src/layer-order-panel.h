#ifndef _EDGE_LIGHTING_DEMO_COMMON_LAYER_ORDER_PANEL_H_
#define _EDGE_LIGHTING_DEMO_COMMON_LAYER_ORDER_PANEL_H_

#include <cstdint>
#include <vector>

namespace DemoCommon
{
    /// The renderer layers' flag values (RendererLayer / el_renderer_flags_e;
    /// the demos static_assert them).
    namespace LayerBit
    {
        constexpr uint32_t NEON = 1u << 0;
        constexpr uint32_t DROPLETS = 1u << 1;
        constexpr uint32_t LENS_FLARE = 1u << 2;
        constexpr uint32_t SPOTLIGHT = 1u << 3;
        constexpr uint32_t DEBUG_OVERLAYS = 1u << 30;
    } // namespace LayerBit

    /// The "Layer order" section: the compositing stack, top first, with a swap
    /// button per row, Default and "Spotlight at bottom". @p order is the
    /// effect's order (bottom first); @p defaultOrder what Default restores.
    /// @return true, with the new order in @p order, when the user changed it.
    bool DrawLayerOrderPanel(std::vector<uint32_t> &order, const std::vector<uint32_t> &defaultOrder);
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_COMMON_LAYER_ORDER_PANEL_H_
