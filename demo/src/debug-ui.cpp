#include "debug-ui.h"
#include "animation/animation-group.h"
#include "animation/animation-manager.h"
#include "config/config.h"
#include "config/config-fields.h"
#include "core/edge-lighting.h"
#include "animation-row.h"
#include "background-panel.h"
#include "color-picker-panel.h"
#include "layer-order-panel.h"
#include "panel-hooks.h"
#include "shape-rect-model.h"
#include "shape-rect-panel.h"
#include "slider-controls.h"
#include "spotlight-tools.h"
#include "ui-controls.h"
#include "util/log-util.h"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <algorithm>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>

namespace
{
    using DemoCommon::SliderIntWithInput;
    using DemoCommon::SliderWithInput;

    // The shared layer-order panel names layers by flag value: they are the
    // library's RendererLayer values.
    static_assert(static_cast<uint32_t>(EdgeLighting::RendererLayer::NEON) == DemoCommon::LayerBit::NEON, "");
    static_assert(static_cast<uint32_t>(EdgeLighting::RendererLayer::DROPLETS) == DemoCommon::LayerBit::DROPLETS, "");
    static_assert(static_cast<uint32_t>(EdgeLighting::RendererLayer::LENS_FLARE) == DemoCommon::LayerBit::LENS_FLARE, "");
    static_assert(static_cast<uint32_t>(EdgeLighting::RendererLayer::SPOTLIGHT) == DemoCommon::LayerBit::SPOTLIGHT, "");
    static_assert(static_cast<uint32_t>(EdgeLighting::RendererLayer::DEBUG) == DemoCommon::LayerBit::DEBUG_OVERLAYS, "");

    static_assert(static_cast<int>(EdgeLighting::EndAction::HOLD_CURRENT) == DemoCommon::RowEndAction::HOLD_CURRENT, "");
    static_assert(static_cast<int>(EdgeLighting::EndAction::HOLD_END) == DemoCommon::RowEndAction::HOLD_END, "");
    static_assert(static_cast<int>(EdgeLighting::EndAction::HOLD_START) == DemoCommon::RowEndAction::HOLD_START, "");
    static_assert(static_cast<int>(EdgeLighting::EndAction::RESTORE) == DemoCommon::RowEndAction::RESTORE, "");

    /// One Animation as the animation row (animation-row.h) sees it.
    class AnimationAdapter : public DemoCommon::AnimationRowModel
    {
    public:
        AnimationAdapter(EdgeLighting::Animation &anim, EdgeLighting::Config &cfg) : mAnim(anim), mConfig(cfg) {}

        DemoCommon::RowState GetState() const override
        {
            switch (mAnim.GetState())
            {
            case EdgeLighting::AnimationState::PLAYING:
            {
                return DemoCommon::RowState::PLAYING;
            }
            case EdgeLighting::AnimationState::PAUSED:
            {
                return DemoCommon::RowState::PAUSED;
            }
            default:
            {
                return DemoCommon::RowState::STOPPED;
            }
            }
        }
        void Play() override { mAnim.Play(); }
        void Pause() override { mAnim.Pause(); }
        void Stop() override { mAnim.Stop(); }
        void Reset() override { mAnim.Reset(mConfig); }
        float GetSpeed() const override { return mAnim.GetSpeed(); }
        void SetSpeed(float speed) override { mAnim.SetSpeed(speed); }
        bool IsLooping() const override { return mAnim.GetPlaybackMode() == EdgeLighting::PlaybackMode::LOOP; }
        void SetLooping(bool looping) override
        {
            mAnim.SetPlaybackMode(looping ? EdgeLighting::PlaybackMode::LOOP : EdgeLighting::PlaybackMode::ONE_SHOT);
        }
        int GetEndAction() const override { return static_cast<int>(mAnim.GetEndAction()); }
        void SetEndAction(int action) override { mAnim.SetEndAction(static_cast<EdgeLighting::EndAction>(action)); }
        float GetDuration() const override { return mAnim.GetDuration(); }
        void SetDuration(float seconds) override { mAnim.SetDuration(seconds); }
        float GetElapsed() const override { return static_cast<float>(mAnim.GetElapsed()); }

    private:
        EdgeLighting::Animation &mAnim;
        EdgeLighting::Config &mConfig;
    };

    /// One row of controls for @p anim. Returns true if the user hit Remove
    /// (the caller does the detach). Per-animation params here are the base
    /// class's; subclass constructor arguments stay baked in at Add time.
    bool DrawAnimationRow(const char *label, EdgeLighting::Animation &anim, EdgeLighting::Config &cfg,
                          bool allowRemove)
    {
        AnimationAdapter adapter(anim, cfg);
        return DemoCommon::DrawAnimationRow(label, adapter, allowRemove);
    }

    // Recursively render an AnimationGroup's children as indented sub-rows.
    // Each child gets a full row (state badge, control buttons, Speed / Mode /
    // Duration sliders) so per-child parameters like SegmentTravel's revolution
    // time or IntensityPulse's period are reachable even when the outer group
    // is what the user added. Nested groups keep nesting.
    //
    // Removing a sub-row detaches from the innermost group, leaving siblings
    // intact. The outer preset row keeps its own Remove button for the whole
    // composite.
    void DrawGroupChildren(EdgeLighting::AnimationGroup &group,
                           EdgeLighting::Config &cfg)
    {
        // Iterate a snapshot so an inline Remove from within a child row
        // doesn't invalidate our loop over the group's children vector.
        const auto children = group.GetChildren();
        if (children.empty())
            return;

        ImGui::Indent(18.0f);
        for (size_t i = 0; i < children.size(); ++i)
        {
            char childLabel[48];
            std::snprintf(childLabel, sizeof(childLabel), "Child #%zu", i + 1);
            if (DrawAnimationRow(childLabel, *children[i], cfg,
                                 /*allowRemove=*/true))
            {
                group.Remove(children[i]);
            }
            // Recurse for nested groups.
            if (auto sub = std::dynamic_pointer_cast<EdgeLighting::AnimationGroup>(
                    children[i]))
            {
                DrawGroupChildren(*sub, cfg);
            }
        }
        ImGui::Unindent(18.0f);
    }
}

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

DebugUI::~DebugUI()
{
    Shutdown();
}

bool DebugUI::Init(GLFWwindow *mainWindow, int mainW, int mainH)
{
    int dbgW = 420, dbgH = 700;
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
    glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
    mWindow = glfwCreateWindow(dbgW, dbgH, "Debug Controls", nullptr, mainWindow);
    if (!mWindow)
    {
        LOG_E("Failed to create debug window");
        return false;
    }
    glfwSetWindowPos(mWindow, mainW + 20, 40);
    glfwSetWindowAttrib(mWindow, GLFW_FLOATING, GLFW_TRUE);

    mMainWindow = mainWindow;

    // Seed the capture size from the main window's FRAMEBUFFER size, not its
    // logical size: a Shape's geometry is in framebuffer pixels, so a capture
    // that is half the framebuffer (as it would be on a 2x display) shows only
    // the top-left quadrant of the scene. This is a starting value the user can
    // edit, not a live binding - the capture itself never reads the drawable,
    // which is what keeps it reproducible on a machine with a different scale.
    int mainFbW = mainW, mainFbH = mainH;
    glfwGetFramebufferSize(mainWindow, &mainFbW, &mainFbH);
    mCaptureSize[0] = mainFbW;
    mCaptureSize[1] = mainFbH;

    // Keep main context current after window creation (shared context)
    glfwMakeContextCurrent(mainWindow);

    // Second ImGui context for the debug window
    IMGUI_CHECKVERSION();
    mContext = ImGui::CreateContext();
    ImGui::SetCurrentContext(mContext);
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui_ImplGlfw_InitForOpenGL(mWindow, true);
    ImGui_ImplOpenGL3_Init(GLSL_VERSION);

    return true;
}

void DebugUI::Shutdown()
{
    if (mContext)
    {
        ImGui::SetCurrentContext(mContext);
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext(mContext);
        mContext = nullptr;
    }
    if (mWindow)
    {
        glfwDestroyWindow(mWindow);
        mWindow = nullptr;
    }
}

// ---------------------------------------------------------------------------
// Per-frame
// ---------------------------------------------------------------------------

void DebugUI::Build(EdgeLighting::Config &cfg, EdgeLighting::EdgeLightingEffect &effect)
{
    ImGui::SetCurrentContext(mContext);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    bool playing = effect.GetClock().IsPlaying();

    ImGui::Begin("Debug Controls");

    // --- Perf readout (always visible, sticky at the top) ---
    const ImGuiIO &io = ImGui::GetIO();
    ImGui::Text("FPS: %.1f  |  %.2f ms (frame)  |  %.2f ms (render)",
                io.Framerate, 1000.0f / io.Framerate, mLastRenderTimeMs);
    ImGui::Separator();

    // The active config carries every animation's current overlay values
    const EdgeLighting::Config &active = effect.GetActiveConfig();
    clampNeonTarget(cfg);
    int fbW = 0;
    int fbH = 0;
    glfwGetFramebufferSize(mMainWindow, &fbW, &fbH);
    if (!mHooksInstalled)
    {
        DemoCommon::InstallPanelHooks(mFieldPanel, [this]() { return mNeonTarget; });
        mHooksInstalled = true;
    }
    mFieldBackend.Bind(&cfg, &active, static_cast<float>(fbW), static_cast<float>(fbH));

    // Geometry, then the renderers and their order, then the tools: what a
    // renderer draws on is set up above it, and nothing splits the renderers.
    ImGui::SeparatorText("Shapes and rects");
    DemoCommon::DrawShapeRectMap(mFieldBackend, mFieldPanel, mNeonTarget);
    // Every Config field, drawn by walking the field table.
    mFieldPanel.Draw(mFieldBackend);
    buildLayerOrderSection(effect);

    // The panel's Remove button can shrink the rect list under the target.
    clampNeonTarget(cfg);
    ImGui::SeparatorText("Tools");
    DemoCommon::DrawSpotlightTools(mFieldBackend, mNeonTarget);
    buildColorPickerSection(cfg);
    buildAnimationSection(cfg, effect.GetAnimationManager());
    buildBackgroundSection();

    ImGui::Separator();
    ImGui::Text("Animation: %s", playing ? "PLAYING" : "PAUSED");
    if (ImGui::Button(playing ? "Pause" : "Play"))
    {
        if (playing)
        {
            effect.GetClock().Pause();
        }
        else
        {
            effect.GetClock().Play();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Stop"))
    {
        effect.GetClock().Stop();
    }
    ImGui::SameLine();
    if (ImGui::Button("Capture"))
    {
        // Deferred to the render loop - see ConsumeCaptureRequest.
        mCaptureRequested = true;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Renders one frame into an offscreen RGBA8 framebuffer at the size below\n"
                          "and writes it to RES_DIR as a PNG. Independent of the window and of the\n"
                          "display's DPI scale, so the same config gives the same pixels anywhere.\n"
                          "Geometry is in framebuffer pixels, so the capture size also decides\n"
                          "the framing - shrink it and you crop rather than zoom out.");
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    ImGui::InputInt2("Capture size", mCaptureSize);
    ImGui::SameLine();
    if (ImGui::Button("Dump Config"))
    {
        EdgeLightingDemo::PrintFullConfig(effect.GetConfig(), effect.GetClock().IsPlaying());
    }
    ImGui::End();
}

bool DebugUI::ConsumeCaptureRequest(int &outWidth, int &outHeight)
{
    if (!mCaptureRequested)
    {
        return false;
    }
    mCaptureRequested = false;

    if (mCaptureSize[0] <= 0 || mCaptureSize[1] <= 0)
    {
        LOG_W("Capture size %dx%d is invalid; ignoring the request.", mCaptureSize[0], mCaptureSize[1]);
        return false;
    }

    outWidth = mCaptureSize[0];
    outHeight = mCaptureSize[1];
    return true;
}

void DebugUI::Render()
{
    ImGui::Render();

    glfwMakeContextCurrent(mWindow);
    int fbDW, fbDH;
    glfwGetFramebufferSize(mWindow, &fbDW, &fbDH);
    glViewport(0, 0, fbDW, fbDH);
    glClearColor(0.12f, 0.12f, 0.14f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(mWindow);
}

// ---------------------------------------------------------------------------
// Sections
// ---------------------------------------------------------------------------

void DebugUI::clampNeonTarget(EdgeLighting::Config &cfg)
{
    // The demo keeps at least one rect so every per-rect tool has one to
    // address; the library itself allows an empty group.
    if (cfg.neon.rects.empty())
    {
        cfg.neon.rects.resize(1);
    }
    mNeonTarget = std::min(std::max(mNeonTarget, 0), static_cast<int>(cfg.neon.rects.size()) - 1);
}

void DebugUI::buildLayerOrderSection(EdgeLighting::EdgeLightingEffect &effect)
{
    std::vector<uint32_t> order;
    for (EdgeLighting::RendererId id : effect.GetLayerOrder())
    {
        order.push_back(static_cast<uint32_t>(id));
    }

    // The library's default order, narrowed to what is registered here, then
    // any host-registered renderer (not in the default) on top in its current
    // relative order - the layer calls take ONE permutation of everything
    // registered, so Default must not drop them.
    std::vector<uint32_t> defaults;
    for (EdgeLighting::RendererId id : EdgeLighting::EdgeLightingEffect::GetDefaultLayerOrder())
    {
        if (std::find(order.begin(), order.end(), static_cast<uint32_t>(id)) != order.end())
        {
            defaults.push_back(static_cast<uint32_t>(id));
        }
    }
    for (uint32_t id : order)
    {
        if (std::find(defaults.begin(), defaults.end(), id) == defaults.end())
        {
            defaults.push_back(id);
        }
    }

    if (DemoCommon::DrawLayerOrderPanel(order, defaults))
    {
        std::vector<EdgeLighting::RendererId> ids;
        for (uint32_t id : order)
        {
            ids.push_back(static_cast<EdgeLighting::RendererId>(id));
        }
        effect.SetLayerOrder(ids);
    }
}

void DebugUI::buildAnimationSection(EdgeLighting::Config &cfg,
                                    EdgeLighting::AnimationManager &manager)
{
    if (!ImGui::CollapsingHeader("Animations", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }

    // --- Add row: preset combo (no separate Add button - changing the
    // selection commits immediately, so picking a preset is a single click). ---
    static constexpr int PRESET_COUNT = static_cast<int>(EdgeLightingDemo::AnimationPreset::COUNT);
    const char *names[PRESET_COUNT];
    for (int i = 0; i < PRESET_COUNT; ++i)
    {
        names[i] = EdgeLightingDemo::PresetName(
            static_cast<EdgeLightingDemo::AnimationPreset>(i));
    }
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::Combo("Add animation", &mAddPresetIdx, names, PRESET_COUNT))
    {
        auto preset = static_cast<EdgeLightingDemo::AnimationPreset>(mAddPresetIdx);
        if (auto anim = EdgeLightingDemo::CreateAnimation(preset))
        {
            anim->SetName(EdgeLightingDemo::PresetName(preset));
            anim->SetNeonTarget(mNeonTarget); // a group forwards it to its children

            std::weak_ptr<EdgeLighting::Animation> weakAnim = anim;
            anim->OnComplete = [weakAnim]()
            {
                if (auto a = weakAnim.lock())
                {
                    LOG_I("Animation '%s' completed.", a->GetName().c_str());
                }
            };
            anim->OnStateChanged =
                [weakAnim](EdgeLighting::AnimationState /*prev*/,
                           EdgeLighting::AnimationState now)
            {
                const char *stateName = "?";
                switch (now)
                {
                case EdgeLighting::AnimationState::PLAYING:
                {
                    stateName = "Playing";
                    break;
                }
                case EdgeLighting::AnimationState::PAUSED:
                {
                    stateName = "Paused";
                    break;
                }
                case EdgeLighting::AnimationState::STOPPED:
                {
                    stateName = "Stopped";
                    break;
                }
                }
                if (auto a = weakAnim.lock())
                {
                    LOG_I("Animation '%s' -> %s", a->GetName().c_str(), stateName);
                }
            };
            manager.Attach(anim);
        }
    }

    ImGui::TextDisabled("A new animation acts on %s.", DemoCommon::GetRectLabel(mFieldBackend, mNeonTarget).c_str());
    ImGui::Separator();

    // --- Added animation rows ---
    // Snapshot the manager's attached animations so a Detach during iteration
    // stays safe (Detach erases from the manager's own vector).
    std::vector<EdgeLighting::AnimationPtr> children;
    children.reserve(manager.GetCount());
    for (size_t i = 0; i < manager.GetCount(); ++i)
    {
        children.push_back(manager.GetAnimation(i));
    }
    if (children.empty())
    {
        ImGui::TextDisabled("No animations added. Pick a preset above to add one.");
    }
    for (size_t i = 0; i < children.size(); ++i)
    {
        const std::string &name = children[i]->GetName();
        const char *presetName = name.empty() ? "Animation" : name.c_str();
        char label[96];
        std::snprintf(label, sizeof(label), "%s (Rect %d)##%zu", presetName, children[i]->GetNeonTarget(), i);
        if (DrawAnimationRow(label, *children[i], cfg, /*allowRemove=*/true))
        {
            manager.Detach(children[i]);
            continue;
        }
        if (auto sub = std::dynamic_pointer_cast<EdgeLighting::AnimationGroup>(
                children[i]))
        {
            DrawGroupChildren(*sub, cfg);
        }
    }

    ImGui::TextDisabled(
        "Animated fields revert to their base (slider) value on Stop.");
}

// ---------------------------------------------------------------------------
// Background and border colour picker (the panels in color-picker-panel and background-panel)
// ---------------------------------------------------------------------------

namespace
{
    /// The C++ side of the border colour picker: the stb decoder and Texture2D
    /// thumbnail, the target rect's geometry, and the config the stops land in.
    class PickerHost : public DemoCommon::ColorPickerHost
    {
    public:
        PickerHost(BorderColorPicker &picker, std::unique_ptr<EdgeLighting::Texture2D> &thumb,
                   EdgeLighting::NeonRectConfig &rect, const EdgeLighting::RectGeometry &geometry,
                   const std::string &targetLabel)
            : mPicker(picker), mThumb(thumb), mRect(rect), mGeometry(geometry), mTargetLabel(targetLabel)
        {
        }

        std::string GetTargetLabel() const override { return mTargetLabel; }

        bool LoadImage(const std::string &path) override
        {
            if (!mPicker.Load(path))
            {
                return false;
            }
            if (!mThumb)
            {
                mThumb = std::make_unique<EdgeLighting::Texture2D>();
                mThumb->SetParams(GL_LINEAR, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE);
            }
            while (glGetError() != GL_NO_ERROR)
            {
            }
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            mThumb->SetData(mPicker.Pixels().data(), mPicker.Width(), mPicker.Height());
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            const GLenum err = glGetError();
            if (err != GL_NO_ERROR)
            {
                LOG_E("BorderColorPicker: glTexImage2D(%dx%d) failed: 0x%04x", mPicker.Width(), mPicker.Height(),
                      err);
            }
            return true;
        }

        bool HasImage() const override { return mPicker.HasImage(); }
        void GetImageSize(int &width, int &height) const override
        {
            width = mPicker.Width();
            height = mPicker.Height();
        }
        uintptr_t GetThumbnailId() const override
        {
            return (mThumb && mThumb->IsValid()) ? static_cast<uintptr_t>(mThumb->GetId()) : 0;
        }
        int GetMaxStops() const override { return EdgeLighting::MAX_COLOR_STOPS; }

        std::vector<DemoCommon::PickerStop> SampleBorder(int count) const override
        {
            const auto sampled = mPicker.SampleBorder(count, mGeometry.winding,
                                                      static_cast<int>(mGeometry.width),
                                                      static_cast<int>(mGeometry.height));
            std::vector<DemoCommon::PickerStop> out;
            out.reserve(sampled.size());
            for (const EdgeLighting::ColorStop &stop : sampled)
            {
                out.push_back({stop.position, stop.color.r, stop.color.g, stop.color.b, stop.color.a});
            }
            return out;
        }

        void ApplyStops(const std::vector<DemoCommon::PickerStop> &stops, bool setIntensity,
                        float intensity) override
        {
            mRect.colorStops.clear();
            for (const DemoCommon::PickerStop &stop : stops)
            {
                EdgeLighting::ColorStop made;
                made.position = stop.position;
                made.color = glm::vec4(stop.r, stop.g, stop.b, stop.a);
                mRect.colorStops.push_back(made);
            }
            // Picker colours are pinned to perimeter positions: a rotating hue would drift the halo away.
            mRect.hueRotationRate = 0.0f;
            if (setIntensity)
            {
                mRect.intensity = intensity;
            }
        }

    private:
        BorderColorPicker &mPicker;
        std::unique_ptr<EdgeLighting::Texture2D> &mThumb;
        EdgeLighting::NeonRectConfig &mRect;
        const EdgeLighting::RectGeometry &mGeometry; ///< The outline of the rect's shape.
        std::string mTargetLabel;
    };
} // namespace

void DebugUI::buildBackgroundSection()
{
    DemoCommon::DrawBackgroundPanel(mBackground);
}

void DebugUI::buildColorPickerSection(EdgeLighting::Config &cfg)
{
    EdgeLighting::NeonRectConfig &targetRect = cfg.neon.rects[static_cast<size_t>(mNeonTarget)];
    PickerHost host(mColorPicker, mColorPickerThumb, targetRect, cfg.GetShapeOf(targetRect).geometry,
                    DemoCommon::GetRectLabel(mFieldBackend, mNeonTarget));
    mColorPickerPanel.Draw(host, RES_DIR);
}
