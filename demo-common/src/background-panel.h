#ifndef _EDGE_LIGHTING_DEMO_COMMON_BACKGROUND_PANEL_H_
#define _EDGE_LIGHTING_DEMO_COMMON_BACKGROUND_PANEL_H_

namespace DemoCommon
{
    /// The debug checker background both demos draw behind the effect to show
    /// how the neon composites. The demo reads these and draws the quad.
    typedef struct BackgroundSettings
    {
        bool show = false;
        float checkerSize = 24.0f;
        float colorA[3] = {0.55f, 0.55f, 0.58f}; ///< Light checker square
        float colorB[3] = {0.20f, 0.20f, 0.23f}; ///< Dark checker square
    } BackgroundSettings;

    /// The "Background (debug)" section.
    void DrawBackgroundPanel(BackgroundSettings &settings);
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_COMMON_BACKGROUND_PANEL_H_
