#include "debug-ui.h"
#include "animation-presets.h"
#include "field-access.h"
#include "animation-row.h"
#include "background-panel.h"
#include "color-picker-panel.h"
#include "layer-order-panel.h"
#include "panel-hooks.h"
#include "spotlight-tools.h"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace F = EdgeLightingCapiDemo::Field;

namespace
{
    // The collections' caps are the library's (el_collection_info), read once
    // rather than kept in step by hand.
    // A cap that reads 0 means el_collection_info refused the call; say so
    // once, since the Add buttons it gates would otherwise vanish silently.
    int CapOrWarn(int32_t collection, const char *name)
    {
        const int cap = F::Cap(collection);
        if (cap <= 0)
        {
            std::fprintf(stderr, "debug-ui: el_collection_info gave no cap for %s; its Add buttons stay disabled\n", name);
        }
        return cap;
    }

    const int MAX_COLOR_STOPS = CapOrWarn(EL_COLLECTION_RECT_STOPS, "colour stops");

#if defined(PLATFORM_MACOS)
    constexpr const char *GLSL_VERSION = "#version 330 core";
#else
    constexpr const char *GLSL_VERSION = "#version 300 es";
#endif


    static_assert(EL_END_ACTION_HOLD_CURRENT == DemoCommon::RowEndAction::HOLD_CURRENT, "");
    static_assert(EL_END_ACTION_HOLD_END == DemoCommon::RowEndAction::HOLD_END, "");
    static_assert(EL_END_ACTION_HOLD_START == DemoCommon::RowEndAction::HOLD_START, "");
    static_assert(EL_END_ACTION_RESTORE == DemoCommon::RowEndAction::RESTORE, "");

    /// One animation handle as the shared row (demo-common) sees it.
    class AnimationAdapter : public DemoCommon::AnimationRowModel
    {
    public:
        AnimationAdapter(el_animation_handle_t handle, el_effect_handle_t effect) : mHandle(handle), mEffect(effect) {}

        DemoCommon::RowState GetState() const override
        {
            el_animation_state_e state = EL_ANIM_STATE_STOPPED;
            el_animation_get_state(mHandle, &state);
            switch (state)
            {
            case EL_ANIM_STATE_PLAYING:
            {
                return DemoCommon::RowState::PLAYING;
            }
            case EL_ANIM_STATE_PAUSED:
            {
                return DemoCommon::RowState::PAUSED;
            }
            default:
            {
                return DemoCommon::RowState::STOPPED;
            }
            }
        }
        void Play() override { el_animation_play(mHandle); }
        void Pause() override { el_animation_pause(mHandle); }
        void Stop() override { el_animation_stop(mHandle); }
        void Reset() override { el_animation_reset(mHandle, mEffect); }
        float GetSpeed() const override
        {
            float speed = 1.0f;
            el_animation_get_speed(mHandle, &speed);
            return speed;
        }
        void SetSpeed(float speed) override { el_animation_set_speed(mHandle, speed); }
        bool IsLooping() const override
        {
            el_playback_mode_e mode = EL_PLAYBACK_LOOP;
            el_animation_get_playback_mode(mHandle, &mode);
            return mode == EL_PLAYBACK_LOOP;
        }
        void SetLooping(bool looping) override
        {
            el_animation_set_playback_mode(mHandle, looping ? EL_PLAYBACK_LOOP : EL_PLAYBACK_ONE_SHOT);
        }
        int GetEndAction() const override
        {
            el_end_action_e action = EL_END_ACTION_HOLD_CURRENT;
            el_animation_get_end_action(mHandle, &action);
            return static_cast<int>(action);
        }
        void SetEndAction(int action) override
        {
            el_animation_set_end_action(mHandle, static_cast<el_end_action_e>(action));
        }
        float GetDuration() const override
        {
            float duration = 0.0f;
            el_animation_get_duration(mHandle, &duration);
            return duration;
        }
        void SetDuration(float seconds) override { el_animation_set_duration(mHandle, seconds); }
        float GetElapsed() const override
        {
            float elapsed = 0.0f;
            el_animation_get_elapsed(mHandle, &elapsed);
            return elapsed;
        }

    private:
        el_animation_handle_t mHandle;
        el_effect_handle_t mEffect;
    };

    std::vector<uint32_t> ReadLayerOrder(el_effect_handle_t effect)
    {
        int32_t count = 0;
        el_effect_get_renderer_count(effect, &count);
        std::vector<uint32_t> order(static_cast<size_t>(std::max(count, 0)));
        for (int32_t i = 0; i < count; i++)
        {
            el_effect_get_renderer_at(effect, i, &order[static_cast<size_t>(i)]);
        }
        return order;
    }
} // namespace

// ---------------------------------------------------------------------------
// Lifecycle
// ---------------------------------------------------------------------------

DebugUI::~DebugUI()
{
    Shutdown();
}

bool DebugUI::Init(GLFWwindow *mainWindow, int mainW, int /*mainH*/)
{
    int dbgW = 420, dbgH = 700;
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
    glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
    mWindow = glfwCreateWindow(dbgW, dbgH, "Debug Controls", nullptr, mainWindow);
    if (!mWindow)
    {
        std::fprintf(stderr, "Failed to create debug window\n");
        return false;
    }
    glfwSetWindowPos(mWindow, mainW + 20, 40);
    glfwSetWindowAttrib(mWindow, GLFW_FLOATING, GLFW_TRUE);

    mMainWindow = mainWindow;
    glfwMakeContextCurrent(mainWindow);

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
    for (auto &e : mAnimations)
    {
        if (e.handle)
        {
            el_animation_destroy(e.handle);
        }
    }
    mAnimations.clear();

    if (mColorPickerTex)
    {
        glDeleteTextures(1, &mColorPickerTex);
        mColorPickerTex = 0;
    }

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

void DebugUI::Build(el_effect_handle_t effect)
{
    ImGui::SetCurrentContext(mContext);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    el_bool_t playing = 0;
    el_effect_clock_is_playing(effect, &playing);

    ImGui::Begin("Debug Controls");

    const ImGuiIO &io = ImGui::GetIO();
    ImGui::Text("FPS: %.1f  |  %.2f ms (frame)  |  %.2f ms (render)",
                io.Framerate, 1000.0f / io.Framerate, mLastRenderTimeMs);
    ImGui::Separator();

    buildLayerOrderSection(effect);

    // Every Config field, drawn by walking the table through the C ABI.
    int fbW = 0;
    int fbH = 0;
    glfwGetFramebufferSize(mMainWindow, &fbW, &fbH);
    if (!mHooksInstalled)
    {
        DemoCommon::InstallPanelHooks(mFieldPanel, []() { return 0; });
        mHooksInstalled = true;
    }
    mFieldBackend.Bind(effect, static_cast<float>(fbW), static_cast<float>(fbH));
    mFieldPanel.Draw(mFieldBackend);
    DemoCommon::DrawSpotlightTools(mFieldBackend, 0); // the C ABI addresses rect 0 only
    buildColorPickerSection(effect);
    buildAnimationSection(effect);
    buildBackgroundSection();

    ImGui::Separator();
    ImGui::Text("Clock: %s", playing ? "PLAYING" : "PAUSED");
    if (ImGui::Button(playing ? "Pause" : "Play"))
    {
        if (playing)
            el_effect_clock_pause(effect);
        else
            el_effect_clock_play(effect);
    }
    ImGui::End();
}

void DebugUI::Render()
{
    ImGui::Render();
    glfwMakeContextCurrent(mWindow);
    int fbW = 0, fbH = 0;
    glfwGetFramebufferSize(mWindow, &fbW, &fbH);
    glViewport(0, 0, fbW, fbH);
    glClearColor(0.12f, 0.12f, 0.14f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(mWindow);
}

// ---------------------------------------------------------------------------
// Layer order
// ---------------------------------------------------------------------------

void DebugUI::buildLayerOrderSection(el_effect_handle_t effect)
{
    std::vector<uint32_t> order = ReadLayerOrder(effect);
    if (mDefaultLayerOrder.empty())
    {
        mDefaultLayerOrder = order;
    }
    if (DemoCommon::DrawLayerOrderPanel(order, mDefaultLayerOrder))
    {
        el_effect_set_renderer_order(effect, order.data(), static_cast<int32_t>(order.size()));
    }
}

// ---------------------------------------------------------------------------
// Animation
// ---------------------------------------------------------------------------

void DebugUI::buildAnimationSection(el_effect_handle_t effect)
{
    if (!ImGui::CollapsingHeader("Animations", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }

    // Add row: picking a preset commits immediately (matches the C++ demo).
    constexpr int PRESET_COUNT = EdgeLightingCapiDemo::PRESET_LAST + 1;
    const char *names[PRESET_COUNT];
    for (int i = 0; i < PRESET_COUNT; ++i)
    {
        names[i] = EdgeLightingCapiDemo::PresetName(static_cast<el_animation_preset_e>(i));
    }
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::Combo("Add animation", &mAddPresetIdx, names, PRESET_COUNT))
    {
        auto preset = static_cast<el_animation_preset_e>(mAddPresetIdx);
        if (preset != EL_ANIM_NONE)
        {
            if (el_animation_handle_t h = el_animation_create(preset))
            {
                el_effect_attach_animation(effect, h);
                mAnimations.push_back({h, EdgeLightingCapiDemo::PresetName(preset)});
            }
        }
    }
    ImGui::Separator();

    if (mAnimations.empty())
    {
        ImGui::TextDisabled("No animations added. Pick a preset above to add one.");
    }

    for (size_t i = 0; i < mAnimations.size(); ++i)
    {
        auto &entry = mAnimations[i];
        el_animation_handle_t h = entry.handle;

        ImGui::PushID(static_cast<int>(i));

        AnimationAdapter adapter(h, effect);
        const bool wantRemove = DemoCommon::DrawAnimationRow(entry.name.c_str(), adapter, true);

        ImGui::PopID();

        if (wantRemove)
        {
            el_effect_detach_animation(effect, h);
            el_animation_destroy(h);
            mAnimations.erase(mAnimations.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
    }

    ImGui::TextDisabled("Animated fields revert to their base value on Stop.");
}

// ---------------------------------------------------------------------------
// Background and border colour picker (shared panels, demo-common)
// ---------------------------------------------------------------------------

namespace
{
    /// The C ABI side of the border colour picker: the stb decoder, a raw GL
    /// thumbnail, the target rect's geometry read through the generic field
    /// calls, and the stops written back through them.
    class PickerHost : public DemoCommon::ColorPickerHost
    {
    public:
        PickerHost(el_effect_handle_t effect, EdgeLightingCapiDemo::BorderColorPicker &picker, GLuint &texture,
                   int maxStops)
            : mEffect(effect), mPicker(picker), mTexture(texture), mMaxStops(maxStops)
        {
        }

        bool LoadImage(const std::string &path) override
        {
            if (!mPicker.Load(path))
            {
                return false;
            }
            uploadTexture();
            return true;
        }

        bool HasImage() const override { return mPicker.HasImage(); }
        void GetImageSize(int &width, int &height) const override
        {
            width = mPicker.Width();
            height = mPicker.Height();
        }
        uintptr_t GetThumbnailId() const override { return static_cast<uintptr_t>(mTexture); }
        int GetMaxStops() const override { return mMaxStops; }

        // Reads the rect's w/h/winding through the C ABI so the sampler and the shader agree.
        std::vector<DemoCommon::PickerStop> SampleBorder(int count) const override
        {
            const F::Geometry geo = F::GetGeometry(mEffect);
            const el_winding_e winding =
                static_cast<el_winding_e>(F::GetInt(mEffect, EL_CFG_SHAPE_GEOMETRY_WINDING, F::ShapeIdx(mEffect)));
            const auto sampled = mPicker.SampleBorder(count, winding, static_cast<int>(geo.width),
                                                      static_cast<int>(geo.height));
            std::vector<DemoCommon::PickerStop> out;
            out.reserve(sampled.size());
            for (const auto &stop : sampled)
            {
                out.push_back({stop.position, stop.r, stop.g, stop.b, stop.a});
            }
            return out;
        }

        void ApplyStops(const std::vector<DemoCommon::PickerStop> &stops, bool setIntensity,
                        float intensity) override
        {
            F::ResizeStops(mEffect, static_cast<int32_t>(stops.size()));
            for (size_t i = 0; i < stops.size(); ++i)
            {
                F::Stop st;
                st.position = stops[i].position;
                st.rgba[0] = stops[i].r;
                st.rgba[1] = stops[i].g;
                st.rgba[2] = stops[i].b;
                st.rgba[3] = stops[i].a;
                F::SetStop(mEffect, static_cast<int32_t>(i), st);
            }
            // A fixed stop-to-position mapping breaks under a rotating hue.
            F::SetFloat(mEffect, EL_CFG_NEON_RECT_HUE_ROTATION_RATE, 0.0f);
            if (setIntensity)
            {
                F::SetFloat(mEffect, EL_CFG_NEON_RECT_INTENSITY, intensity);
            }
        }

    private:
        void uploadTexture()
        {
            if (!mTexture)
            {
                glGenTextures(1, &mTexture);
                glBindTexture(GL_TEXTURE_2D, mTexture);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            }
            else
            {
                glBindTexture(GL_TEXTURE_2D, mTexture);
            }
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, mPicker.Width(), mPicker.Height(), 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, mPicker.Pixels().data());
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glBindTexture(GL_TEXTURE_2D, 0);
        }

        el_effect_handle_t mEffect;
        EdgeLightingCapiDemo::BorderColorPicker &mPicker;
        GLuint &mTexture;
        int mMaxStops;
    };
} // namespace

void DebugUI::buildBackgroundSection()
{
    DemoCommon::DrawBackgroundPanel(mBackground);
}

void DebugUI::buildColorPickerSection(el_effect_handle_t effect)
{
    PickerHost host(effect, mColorPicker, mColorPickerTex, MAX_COLOR_STOPS);
    mColorPickerPanel.Draw(host, RES_DIR);
}
