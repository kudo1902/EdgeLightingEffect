#ifndef _EDGE_LIGHTING_CAPI_DEMO_UI_CONTROLS_H_
#define _EDGE_LIGHTING_CAPI_DEMO_UI_CONTROLS_H_

#include "edge-lighting-capi.h"
#include "field-access.h"

#include <cstdio>

namespace EdgeLightingCapiDemo
{
    inline void PrintControls()
    {
        std::printf("\n=========================================\n");
        std::printf("     Neon Edge Lighting (capi demo)\n");
        std::printf("=========================================\n");
        std::printf("Controls:\n");
        std::printf("  [R / F]        - Inc / Dec Neon Line Width\n");
        std::printf("  [I / O]        - Inc / Dec Neon Intensity\n");
        std::printf("  [[ / ]]        - Dec / Inc Neon Glow Radius\n");
        std::printf("  [P / L]        - Inc / Dec Neon Hue Sweep Speed\n");
        std::printf("  [N]            - Toggle Neon\n");
        std::printf("  [G]            - Toggle Wireframe Bounding Box\n");
        std::printf("  [SHIFT+O]      - Toggle Neon Resolution (full / half)\n");
        std::printf("  [W]            - Toggle Winding (CW / CCW)\n");
        std::printf("  [SPACE]        - Pause / Resume Clock\n");
        std::printf("  [ESC]          - Exit\n");
        std::printf("=========================================\n\n");
    }

    inline void PrintCurrentStatus(el_effect_handle_t effect)
    {
        if (!effect)
        {
            return;
        }
        using namespace Field;
        const float lineW = GetFloat(effect, EL_CFG_NEON_RECT_LINE_WIDTH);
        const float intensity = GetFloat(effect, EL_CFG_NEON_RECT_INTENSITY);
        const float glowR = GetFloat(effect, EL_CFG_NEON_RECT_GLOW_RADIUS);
        const float bloom = GetFloat(effect, EL_CFG_NEON_RECT_BLOOM_STRENGTH);
        const float hueRate = GetFloat(effect, EL_CFG_NEON_RECT_HUE_ROTATION_RATE);
        const int32_t winding = GetInt(effect, EL_CFG_SHAPE_GEOMETRY_WINDING, ShapeIdx(effect));
        const bool neonOn = GetBool(effect, EL_CFG_NEON_ENABLE);
        const bool wireOn = GetBool(effect, EL_CFG_DEBUG_SHOW_WIREFRAME);
        el_bool_t playing = 0;
        el_effect_clock_is_playing(effect, &playing);
        const int32_t blend = GetInt(effect, EL_CFG_NEON_RECT_BLEND_SPACE);

        const char *blendNames[] = {"RGB", "HSV", "HSL"};
        std::printf("\r[Neon] LW: %.0f | En: %s | Int: %.2f | GR: %.0f | Bl: %.2f | HR: %.2f | %s | %s | %s | Wire: %s      ",
                    lineW, neonOn ? "ON " : "OFF", intensity, glowR, bloom, hueRate,
                    winding == EL_WINDING_CLOCKWISE ? "CW " : "CCW",
                    blendNames[blend],
                    playing ? "PLAY" : "PAUS",
                    wireOn ? "ON " : "OFF");
        std::fflush(stdout);
    }
} // namespace EdgeLightingCapiDemo

#endif // _EDGE_LIGHTING_CAPI_DEMO_UI_CONTROLS_H_
