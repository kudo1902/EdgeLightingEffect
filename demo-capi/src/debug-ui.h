#ifndef _EDGE_LIGHTING_CAPI_DEMO_DEBUG_UI_H_
#define _EDGE_LIGHTING_CAPI_DEMO_DEBUG_UI_H_

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include "border-color-picker.h"
#include "capi-field-backend.h"
#include "background-panel.h"
#include "color-picker-panel.h"
#include "field-panel.h"
#include "edge-lighting-capi.h"

#include <memory>
#include <string>
#include <vector>

struct ImGuiContext;

class DebugUI
{
public:
    DebugUI() = default;
    ~DebugUI();

    bool Init(GLFWwindow *mainWindow, int mainW, int mainH);
    void Shutdown();

    // Build one frame of widgets. Each widget reads its current value via the
    // generic el_effect_get_* / set_* field calls (see field-access.h) and
    // writes back only when changed.
    void Build(el_effect_handle_t effect);

    void SetLastRenderTimeMs(float ms) { mLastRenderTimeMs = ms; }
    void Render();

    GLFWwindow *GetWindow() const { return mWindow; }

    bool IsBackgroundEnabled() const { return mBackground.show; }
    float GetBackgroundCheckerSize() const { return mBackground.checkerSize; }
    const float *GetBackgroundColorA() const { return mBackground.colorA; }
    const float *GetBackgroundColorB() const { return mBackground.colorB; }

    bool IsImageBackdropEnabled() const
    {
        return mColorPickerPanel.WantsBackdrop() && mColorPicker.HasImage() && mColorPickerTex != 0;
    }
    GLuint GetImageBackdropTextureId() const { return mColorPickerTex; }

private:
    /// Compositing order of the registered layers, through
    /// el_effect_get_renderer_at / el_effect_set_renderer_order.
    void buildLayerOrderSection(el_effect_handle_t effect);
    void buildColorPickerSection(el_effect_handle_t effect);
    void buildAnimationSection(el_effect_handle_t effect);
    void buildBackgroundSection();

private:
    GLFWwindow *mWindow = nullptr;
    GLFWwindow *mMainWindow = nullptr;
    ImGuiContext *mContext = nullptr;

    float mLastRenderTimeMs = 0.0f;

    // --- Every Config field: the table-driven panel (demo-common), over the C ABI ---
    CapiFieldBackend mFieldBackend;
    DemoCommon::FieldPanel mFieldPanel;
    bool mHooksInstalled = false;

    // --- Animation state (demo-owned vector of capi handles) ---
    // Animations are attached to the effect; the effect owns their update cycle,
    // but the demo owns their handles (must destroy on Remove or shutdown).
    struct AnimEntry
    {
        el_animation_handle_t handle;
        std::string name;
    };
    std::vector<AnimEntry> mAnimations;
    int mAddPresetIdx = 0;

    // --- Layer order ---
    /// The order the effect was initialised in, captured the first time the
    /// Layer order section sees it, so "Default" can put it back.
    std::vector<uint32_t> mDefaultLayerOrder;

    // --- Background quad (demo-side), border colour picker ---
    DemoCommon::BackgroundSettings mBackground;
    DemoCommon::ColorPickerPanel mColorPickerPanel;
    EdgeLightingCapiDemo::BorderColorPicker mColorPicker;
    // Thumbnail GL texture (demo owns; created lazily after first successful load).
    GLuint mColorPickerTex = 0;
};

#endif
