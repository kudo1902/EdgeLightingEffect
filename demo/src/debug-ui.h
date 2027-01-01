#ifndef _EDGE_LIGHTING_DEMO_DEBUG_UI_H_
#define _EDGE_LIGHTING_DEMO_DEBUG_UI_H_

#include "gl/gl-header.h"
#include "animation-presets.h"
#include "animation/animation.h"
#include "border-color-picker.h"
#include "config-field-backend.h"
#include "background-panel.h"
#include "color-picker-panel.h"
#include "field-panel.h"
#include "gl/texture-2d.h"
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <memory>
#include <string>
#include <vector>

struct ImGuiContext;

namespace EdgeLighting
{
    struct Config;
    class EdgeLightingEffect;
    class AnimationManager;
}

class DebugUI
{
public:
    DebugUI() = default;
    ~DebugUI();

    bool Init(GLFWwindow *mainWindow, int mainW, int mainH);
    void Shutdown();

    /// Build ImGui widgets for the given config. Mutates @p config in place to
    /// reflect slider drags and preset selections. Caller is responsible for
    /// pushing the resulting config back to the effect.
    void Build(EdgeLighting::Config &config, EdgeLighting::EdgeLightingEffect &effect);

    /// Feed the last frame's render time (only gEffect->Render, no ImGui) for display.
    void SetLastRenderTimeMs(float ms) { mLastRenderTimeMs = ms; }

    /// Render the ImGui frame into the debug window. Must be called after Build() each frame.
    void Render();

    GLFWwindow *GetWindow() const { return mWindow; }

    /// @name Offscreen frame capture
    /// The Capture button cannot read pixels itself: Build() runs while the
    /// debug window's context is current and before this frame has been drawn,
    /// so anything it read back would be the wrong buffer. It only raises a
    /// request; the demo's render loop draws the scene into an offscreen
    /// framebuffer at the requested size and saves that.
    ///@{
    /// Consumes a pending capture request, if any, and reports the size the
    /// frame should be rendered at. @return @c true exactly once per click.
    bool ConsumeCaptureRequest(int &outWidth, int &outHeight);
    ///@}

    /// @name Debug background quad (demo verification aid)
    /// Drawn by the demo behind the effect to visualise neon compositing.
    ///@{
    bool IsBackgroundEnabled() const { return mBackground.show; }
    float GetBackgroundCheckerSize() const { return mBackground.checkerSize; }
    glm::vec3 GetBackgroundColorA() const { return glm::make_vec3(mBackground.colorA); }
    glm::vec3 GetBackgroundColorB() const { return glm::make_vec3(mBackground.colorB); }
    ///@}

    /// @name Border color picker image backdrop
    /// When enabled and an image is loaded, the demo draws the source image
    /// inside the rect geometry behind the neon effect so the sampled border
    /// colours can be verified visually against the source.
    ///@{
    bool IsImageBackdropEnabled() const
    {
        return mColorPickerPanel.WantsBackdrop() && mColorPicker.HasImage() &&
               mColorPickerThumb && mColorPickerThumb->IsValid();
    }
    /// Index of the rect the hand-written tools act on: the picker samples for
    /// its shape, so the backdrop goes there. Always a rect of the config.
    size_t GetNeonTarget() const { return static_cast<size_t>(mNeonTarget); }
    GLuint GetImageBackdropTextureId() const
    {
        return mColorPickerThumb ? mColorPickerThumb->GetId() : 0;
    }
    ///@}

private:
    /// Keep the rect the hand-written tools address inside the rect list.
    void clampNeonTarget(EdgeLighting::Config &cfg);
    /// Compositing order of the registered layers. Reorders through
    /// EdgeLightingEffect::SetLayerOrder - no config write, no
    /// re-init.
    void buildLayerOrderSection(EdgeLighting::EdgeLightingEffect &effect);
    void buildAnimationSection(EdgeLighting::Config &cfg,
                               EdgeLighting::AnimationManager &manager);
    void buildBackgroundSection();
    void buildColorPickerSection(EdgeLighting::Config &cfg);

private:
    GLFWwindow *mWindow = nullptr;
    GLFWwindow *mMainWindow = nullptr;
    ImGuiContext *mContext = nullptr;

    float mLastRenderTimeMs = 0.0f;

    // --- Offscreen frame capture ---
    /// Set by the Capture button, cleared by ConsumeCaptureRequest.
    bool mCaptureRequested = false;
    /// Capture resolution. Fixed rather than window-derived on purpose: the
    /// window framebuffer is 2x on Retina and 1x elsewhere, so a
    /// window-sized capture is not comparable across machines.
    int mCaptureSize[2] = {1280, 720};

    // --- Every Config field: the table-driven panel (field-panel.h) ---
    ConfigFieldBackend mFieldBackend;
    DemoCommon::FieldPanel mFieldPanel;
    bool mHooksInstalled = false;

    // --- Animation state ---
    // Animations are owned by the effect's AnimationManager (via
    // effect.GetAnimationManager()); this section only attaches/detaches presets to it
    // and drives each row's per-animation controls. The effect advances and
    // composites them each Update.
    /// Preset index selected in the Add combo.
    int mAddPresetIdx = 0;
    int mNeonTarget = 0; ///< The neon rect the hand-written tools edit (and new animations target)

    // --- Debug background quad (demo verification aid), border colour picker ---
    DemoCommon::BackgroundSettings mBackground;
    DemoCommon::ColorPickerPanel mColorPickerPanel;
    BorderColorPicker mColorPicker;
    /// Thumbnail texture for the loaded image, created lazily after Load()
    /// (needs a live GL context). Reused across loads.
    std::unique_ptr<EdgeLighting::Texture2D> mColorPickerThumb;
};

#endif
