#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include "edge-lighting-capi.h"
#include "debug-ui.h"
#include "background-quad.h"
#include "image-quad.h"
#include "ui-controls.h"
#include "field-access.h"

#include <cstdio>
#include <memory>

namespace
{
    // Effect handle is global so the resize / key callbacks can reach it.
    // Ownership is the main function's - callbacks only borrow.
    el_effect_handle_t gEffect = nullptr;

    void OnResize(GLFWwindow * /*window*/, int width, int height)
    {
        glViewport(0, 0, width, height);
        if (!gEffect)
        {
            return;
        }
        // A minimised window reports a 0 x 0 (or 1 x 1) framebuffer, and the
        // geometry's width and height are refused below 1 (half of 1 is 0.5).
        // Keep the last good rect until the window comes back.
        if (width < 2 || height < 2)
        {
            return;
        }
        // Match the demo/ behaviour: rect fills the middle half of the frame.
        EdgeLightingCapiDemo::Field::Geometry g = EdgeLightingCapiDemo::Field::GetGeometry(gEffect);
        g.width = static_cast<float>(width) / 2.0f;
        g.height = static_cast<float>(height) / 2.0f;
        g.x = static_cast<float>(width) / 4.0f;
        g.y = static_cast<float>(height) / 4.0f;
        EdgeLightingCapiDemo::Field::SetGeometry(gEffect, g);
    }

    // Small helper: `Nudge(field, delta, lo, hi)` reads the current scalar,
    // clamps `value + delta` into [lo, hi], and writes it back. Keeps the
    // OnKey switch legible.
    void Nudge(int32_t field, float delta, float lo, float hi)
    {
        float v = 0.0f;
        if (!EdgeLightingCapiDemo::Field::TryGetFloat(gEffect, field, &v))
        {
            return;
        }
        v += delta;
        if (v < lo) v = lo;
        if (v > hi) v = hi;
        EdgeLightingCapiDemo::Field::SetFloat(gEffect, field, v);
    }

    void OnKey(GLFWwindow *window, int key, int /*sc*/, int action, int mods)
    {
        if (action != GLFW_PRESS && action != GLFW_REPEAT)
        {
            return;
        }
        if (key == GLFW_KEY_ESCAPE)
        {
            glfwSetWindowShouldClose(window, true);
            return;
        }
        if (!gEffect)
        {
            return;
        }

        switch (key)
        {
        case GLFW_KEY_R:
        {
            Nudge(EL_CFG_NEON_RECT_LINE_WIDTH, +1.0f, 1.0f, 20.0f);
            break;
        }
        case GLFW_KEY_F:
        {
            Nudge(EL_CFG_NEON_RECT_LINE_WIDTH, -1.0f, 1.0f, 20.0f);
            break;
        }
        case GLFW_KEY_I:
        {
            Nudge(EL_CFG_NEON_RECT_INTENSITY, +0.1f, 0.0f, 3.0f);
            break;
        }
        case GLFW_KEY_LEFT_BRACKET:
        {
            Nudge(EL_CFG_NEON_RECT_GLOW_RADIUS, -1.0f, 1.0f, 80.0f);
            break;
        }
        case GLFW_KEY_RIGHT_BRACKET:
        {
            Nudge(EL_CFG_NEON_RECT_GLOW_RADIUS, +1.0f, 1.0f, 80.0f);
            break;
        }
        case GLFW_KEY_P:
        {
            Nudge(EL_CFG_NEON_RECT_HUE_ROTATION_RATE, +0.1f, 0.0f, 5.0f);
            break;
        }
        case GLFW_KEY_L:
        {
            Nudge(EL_CFG_NEON_RECT_HUE_ROTATION_RATE, -0.1f, 0.0f, 5.0f);
            break;
        }
        case GLFW_KEY_SPACE:
        {
            el_bool_t playing = 0;
            el_effect_clock_is_playing(gEffect, &playing);
            if (playing)
            {
                el_effect_clock_pause(gEffect);
            }
            else
            {
                el_effect_clock_play(gEffect);
            }
            break;
        }
        case GLFW_KEY_N:
        {
            using namespace EdgeLightingCapiDemo::Field;
            SetBool(gEffect, EL_CFG_NEON_ENABLE, !GetBool(gEffect, EL_CFG_NEON_ENABLE));
            break;
        }
        case GLFW_KEY_G:
        {
            using namespace EdgeLightingCapiDemo::Field;
            SetBool(gEffect, EL_CFG_DEBUG_SHOW_WIREFRAME, !GetBool(gEffect, EL_CFG_DEBUG_SHOW_WIREFRAME));
            break;
        }
        case GLFW_KEY_O:
        {
            if (mods & GLFW_MOD_SHIFT)
            {
                // Toggle the neon layer between full resolution and half.
                // There is no second renderer to switch to any more - this IS
                // the old "optimized on/off", expressed as the scale it always
                // was. Mirrors the same hotkey in demo/src/main.cpp.
                using namespace EdgeLightingCapiDemo::Field;
                const float scale = GetFloat(gEffect, EL_CFG_NEON_RESOLUTION_SCALE);
                SetFloat(gEffect, EL_CFG_NEON_RESOLUTION_SCALE, (scale < 1.0f) ? 1.0f : 0.5f);
            }
            else
            {
                Nudge(EL_CFG_NEON_RECT_INTENSITY, -0.1f, 0.0f, 3.0f);
            }
            break;
        }
        case GLFW_KEY_W:
        {
            using namespace EdgeLightingCapiDemo::Field;
            const el_field_index_t shape = ShapeIdx(gEffect);
            const int32_t w = GetInt(gEffect, EL_CFG_SHAPE_GEOMETRY_WINDING, shape);
            SetInt(gEffect, EL_CFG_SHAPE_GEOMETRY_WINDING,
                   w == EL_WINDING_CLOCKWISE ? EL_WINDING_COUNTER_CLOCKWISE : EL_WINDING_CLOCKWISE, shape);
            break;
        }
        default:
        {
            return;
        }
        }
    }
} // namespace

int main()
{
    if (!glfwInit())
    {
        std::fprintf(stderr, "Failed to initialize GLFW\n");
        return -1;
    }

#if defined(PLATFORM_MACOS)
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#else
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_ES_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif

    int mainW = 900, mainH = 700;
    GLFWwindow *window = glfwCreateWindow(mainW, mainH,
                                          "Edge Lighting Effect (capi demo)", nullptr, nullptr);
    if (!window)
    {
        std::fprintf(stderr, "Failed to create main window\n");
        glfwTerminate();
        return -1;
    }
    glfwMakeContextCurrent(window);

#if defined(PLATFORM_MACOS)
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
    {
        std::fprintf(stderr, "Failed to initialize GLAD\n");
        glfwDestroyWindow(window);
        glfwTerminate();
        return -1;
    }
#else
    if (!gladLoadGLES2Loader((GLADloadproc)glfwGetProcAddress))
    {
        std::fprintf(stderr, "Failed to initialize GLAD (GLES 3.0)\n");
        glfwDestroyWindow(window);
        glfwTerminate();
        return -1;
    }
#endif

    int displayW = 0, displayH = 0;
    glfwGetFramebufferSize(window, &displayW, &displayH);
    glViewport(0, 0, displayW, displayH);
    glfwSetFramebufferSizeCallback(window, OnResize);
    glfwSetKeyCallback(window, OnKey);

    // --- Debug UI (separate window, shared context) ---
    DebugUI debugUI;
    if (!debugUI.Init(window, mainW, mainH))
    {
        glfwDestroyWindow(window);
        glfwTerminate();
        return -1;
    }

    // --- Effect setup (all through capi) ---
    gEffect = el_effect_create();
    if (!gEffect)
    {
        std::fprintf(stderr, "el_effect_create failed\n");
        debugUI.Shutdown();
        glfwDestroyWindow(window);
        glfwTerminate();
        return -1;
    }

    if (el_effect_init(gEffect) != EL_SUCCESS)
    {
        std::fprintf(stderr, "el_effect_init failed\n");
        el_effect_destroy(gEffect);
        gEffect = nullptr;
        debugUI.Shutdown();
        glfwDestroyWindow(window);
        glfwTerminate();
        return -1;
    }

    {
        using namespace EdgeLightingCapiDemo::Field;
        Geometry g;
        g.width = static_cast<float>(displayW) / 2.0f;
        g.height = static_cast<float>(displayH) / 2.0f;
        g.x = static_cast<float>(displayW) / 4.0f;
        g.y = static_cast<float>(displayH) / 4.0f;
        g.cornerRadius = 0.0f;
        SetGeometry(gEffect, g);
        SetBool(gEffect, EL_CFG_NEON_ENABLE, true);
        SetBool(gEffect, EL_CFG_DEBUG_SHOW_WIREFRAME, true);
        const float wireColor[4] = {0.0f, 1.0f, 0.0f, 1.0f};
        SetVec4(gEffect, EL_CFG_DEBUG_WIREFRAME_COLOR, wireColor);
    }

    EdgeLightingCapiDemo::BackgroundQuad background;
    if (!background.Init())
    {
        std::fprintf(stderr, "background quad init failed; continuing without it\n");
    }
    EdgeLightingCapiDemo::ImageQuad imageQuad;
    if (!imageQuad.Init())
    {
        std::fprintf(stderr, "image quad init failed; continuing without it\n");
    }

    EdgeLightingCapiDemo::PrintControls();
    EdgeLightingCapiDemo::PrintCurrentStatus(gEffect);

    float lastFrameTime = 0.0f;
    while (!glfwWindowShouldClose(window) && !glfwWindowShouldClose(debugUI.GetWindow()))
    {
        const float now = static_cast<float>(glfwGetTime());
        const float dt = now - lastFrameTime;
        lastFrameTime = now;

        // --- Debug UI (ImGui) ---
        debugUI.Build(gEffect);
        debugUI.Render();

        // --- Main window ---
        glfwMakeContextCurrent(window);
        {
            glClearColor(0.03f, 0.03f, 0.05f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);

            int fbW = 0, fbH = 0;
            glfwGetFramebufferSize(window, &fbW, &fbH);

            if (debugUI.IsBackgroundEnabled())
            {
                background.Draw(debugUI.GetBackgroundCheckerSize(),
                                debugUI.GetBackgroundColorA(),
                                debugUI.GetBackgroundColorB());
            }
            if (debugUI.IsImageBackdropEnabled())
            {
                const EdgeLightingCapiDemo::Field::Geometry geo =
                    EdgeLightingCapiDemo::Field::GetGeometry(gEffect);
                imageQuad.Draw(fbW, fbH, geo.x, geo.y, geo.width, geo.height,
                               debugUI.GetImageBackdropTextureId());
            }

            el_effect_update(gEffect, dt);
            const double t0 = glfwGetTime();
            el_effect_render(gEffect, fbW, fbH);
            const double t1 = glfwGetTime();
            debugUI.SetLastRenderTimeMs(static_cast<float>((t1 - t0) * 1000.0));

            glfwSwapBuffers(window);
        }

        glfwPollEvents();
    }

    debugUI.Shutdown();
    el_effect_destroy(gEffect);
    gEffect = nullptr;
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
