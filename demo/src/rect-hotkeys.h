#ifndef _EDGE_LIGHTING_DEMO_RECT_HOTKEYS_H_
#define _EDGE_LIGHTING_DEMO_RECT_HOTKEYS_H_

#include "ui-controls.h"

#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE // glad is the only GL header
#endif
#include <GLFW/glfw3.h> // the key codes only
#include <algorithm>

namespace EdgeLightingDemo
{
    /// The main window's keys that edit ONE rect: @p rect, or, for the winding, the
    /// shape it is drawn on (so every rect on that shape). An index past the list is
    /// the last rect; an empty list is left alone.
    /// @return false when @p key is not one of them, and nothing was changed.
    inline bool ApplyRectHotkey(EdgeLighting::Config &config, size_t rect, int key)
    {
        if (config.neon.rects.empty())
        {
            return false;
        }
        const size_t index = std::min(rect, config.neon.rects.size() - 1);
        EdgeLighting::NeonRectConfig &neon = config.neon.rects[index];
        switch (key)
        {
        case GLFW_KEY_R:
        {
            neon.lineWidth = std::min(20.0f, neon.lineWidth + 1.0f);
            return true;
        }
        case GLFW_KEY_F:
        {
            neon.lineWidth = std::max(1.0f, neon.lineWidth - 1.0f);
            return true;
        }
        case GLFW_KEY_I:
        {
            neon.intensity = std::min(3.0f, neon.intensity + 0.1f);
            return true;
        }
        case GLFW_KEY_O:
        {
            neon.intensity = std::max(0.0f, neon.intensity - 0.1f);
            return true;
        }
        case GLFW_KEY_LEFT_BRACKET:
        {
            neon.glowRadius = std::max(1.0f, neon.glowRadius - 1.0f);
            return true;
        }
        case GLFW_KEY_RIGHT_BRACKET:
        {
            neon.glowRadius = std::min(80.0f, neon.glowRadius + 1.0f);
            return true;
        }
        case GLFW_KEY_P:
        {
            neon.hueRotationRate = std::min(5.0f, neon.hueRotationRate + 0.1f);
            return true;
        }
        case GLFW_KEY_L:
        {
            neon.hueRotationRate = std::max(0.0f, neon.hueRotationRate - 0.1f);
            return true;
        }
        case GLFW_KEY_W:
        {
            EdgeLighting::RectGeometry &geometry = ShapeOfRect(config, index).geometry;
            geometry.winding = (geometry.winding == EdgeLighting::Winding::CLOCKWISE)
                                   ? EdgeLighting::Winding::COUNTER_CLOCKWISE
                                   : EdgeLighting::Winding::CLOCKWISE;
            return true;
        }
        default:
        {
            return false;
        }
        }
    }
} // namespace EdgeLightingDemo

#endif // _EDGE_LIGHTING_DEMO_RECT_HOTKEYS_H_
