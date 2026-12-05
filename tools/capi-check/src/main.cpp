// capi-check: the C ABI's neon rect group, headless. See CMakeLists.txt and
// README.md. Exit code 0 when every assertion held.

#include "edge-lighting-capi.h"

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
    int gFailures = 0;
    int gChecks = 0;
    bool gVerbose = false;

    void Expect(bool ok, const char *what)
    {
        ++gChecks;
        if (!ok)
        {
            ++gFailures;
        }
        if (!ok || gVerbose)
        {
            std::printf("  %s: %s\n", ok ? "ok  " : "FAIL", what);
        }
    }

    int32_t Count(el_effect_handle_t e)
    {
        int32_t n = -99;
        el_effect_get_neon_count(e, &n);
        return n;
    }
    int32_t Target(el_effect_handle_t e)
    {
        int32_t n = -99;
        el_effect_get_neon_target(e, &n);
        return n;
    }
    float Intensity(el_effect_handle_t e)
    {
        float v = -99.0f;
        el_effect_get_intensity(e, &v);
        return v;
    }
    float GlowRadius(el_effect_handle_t e)
    {
        float v = -99.0f;
        el_effect_get_glow_radius(e, &v);
        return v;
    }
    el_bool_t RectEnabled(el_effect_handle_t e)
    {
        el_bool_t v = 77;
        el_effect_get_neon_rect_enabled(e, &v);
        return v;
    }

    void CheckCountAndTarget()
    {
        std::printf("count and target\n");
        el_effect_handle_t e = el_effect_create();
        Expect(Count(e) == 1 && Target(e) == 0, "a fresh effect has one rect and target 0");
        Expect(RectEnabled(e) == 1, "a rect is enabled by default");
        const float defaultIntensity = Intensity(e);
        const float defaultGlow = GlowRadius(e);

        Expect(el_effect_set_neon_count(e, -1) == EL_ERROR_INVALID_PARAMETER && Count(e) == 1, "count -1 is refused, no change");
        Expect(el_effect_set_neon_count(e, EL_MAX_NEON_RECTS + 1) == EL_ERROR_INVALID_PARAMETER && Count(e) == 1,
               "count above the maximum is refused, no change");
        Expect(el_effect_set_neon_target(e, -1) == EL_ERROR_INVALID_PARAMETER && Target(e) == 0, "target -1 is refused, no change");
        Expect(el_effect_set_neon_target(e, EL_MAX_NEON_RECTS) == EL_ERROR_INVALID_PARAMETER && Target(e) == 0,
               "target at the maximum is refused, no change");

        Expect(el_effect_set_intensity(e, 3.0f) == EL_SUCCESS, "rect 0 intensity set");
        Expect(el_effect_set_neon_count(e, 3) == EL_SUCCESS && Count(e) == 3, "grow to 3");
        Expect(Intensity(e) == 3.0f, "growing keeps rect 0");
        el_effect_set_neon_target(e, 1);
        Expect(Target(e) == 1 && Intensity(e) == defaultIntensity, "target 1 reads a default rect (what growing appends)");
        el_effect_set_neon_target(e, 2);
        Expect(Intensity(e) == defaultIntensity && GlowRadius(e) == defaultGlow, "target 2 reads a default rect too");

        // Every setter addresses the target, and only it.
        el_effect_set_neon_target(e, 1);
        Expect(el_effect_set_intensity(e, 5.0f) == EL_SUCCESS && el_effect_set_glow_radius(e, 44.0f) == EL_SUCCESS, "set on rect 1");
        Expect(el_effect_set_geometry(e, 123.0f, 77.0f, 7.0f, 9.0f, 3.0f) == EL_SUCCESS, "geometry on rect 1");
        Expect(el_effect_set_winding(e, EL_WINDING_CLOCKWISE) == EL_SUCCESS, "winding on rect 1");
        Expect(el_effect_set_arc_count(e, 2) == EL_SUCCESS, "arc count on rect 1");
        Expect(el_effect_set_neon_rect_enabled(e, 0) == EL_SUCCESS && RectEnabled(e) == 0, "rect 1 switched off");
        el_effect_set_neon_target(e, 0);
        float w = 0, h = 0, x = 0, y = 0, r = 0;
        el_effect_get_geometry(e, &w, &h, &x, &y, &r);
        el_winding_e wind;
        el_effect_get_winding(e, &wind);
        int32_t arcs = -1;
        el_effect_get_arc_count(e, &arcs);
        int32_t arcsDefault = arcs;
        Expect(Intensity(e) == 3.0f && GlowRadius(e) == defaultGlow, "rect 0 scalars untouched by rect 1's writes");
        Expect(!(w == 123.0f && h == 77.0f) && wind == EL_WINDING_COUNTER_CLOCKWISE && RectEnabled(e) == 1,
               "rect 0 geometry, winding and switch untouched");
        el_effect_set_neon_target(e, 1);
        el_effect_get_geometry(e, &w, &h, &x, &y, &r);
        el_effect_get_winding(e, &wind);
        el_effect_get_arc_count(e, &arcs);
        Expect(Intensity(e) == 5.0f && GlowRadius(e) == 44.0f && w == 123.0f && h == 77.0f && x == 7.0f && y == 9.0f && r == 3.0f &&
                   wind == EL_WINDING_CLOCKWISE && arcs == 2 && arcsDefault != 2,
               "rect 1 holds what was written to it");

        // The layer-wide calls ignore the target.
        el_effect_set_neon_target(e, 2);
        Expect(el_effect_set_neon_resolution_scale(e, 0.25f) == EL_SUCCESS && el_effect_set_neon_renderer_enabled(e, 1) == EL_SUCCESS,
               "layer-wide setters under target 2");
        for (int t = 0; t < 3; ++t)
        {
            el_effect_set_neon_target(e, t);
            float scale = 0;
            el_bool_t on = 0;
            el_effect_get_neon_resolution_scale(e, &scale);
            el_effect_get_neon_renderer_enabled(e, &on);
            char msg[80];
            std::snprintf(msg, sizeof(msg), "layer scale and switch read the same under target %d", t);
            Expect(scale == 0.25f && on == 1, msg);
        }

        // Shrink below the target: the target stays, addresses nothing.
        el_effect_set_neon_target(e, 2);
        Expect(el_effect_set_neon_count(e, 1) == EL_SUCCESS && Count(e) == 1 && Target(e) == 2, "shrink to 1 leaves target 2 alone");
        Expect(el_effect_set_intensity(e, 9.0f) == EL_ERROR_INVALID_HANDLE, "a setter on a missing rect returns EL_ERROR_INVALID_HANDLE");
        Expect(el_effect_set_neon_rect_enabled(e, 0) == EL_ERROR_INVALID_HANDLE, "the per-rect switch too");
        Expect(Intensity(e) == defaultIntensity && RectEnabled(e) == 1, "a getter on a missing rect reads a default rect");
        el_effect_set_neon_target(e, 0);
        Expect(Intensity(e) == 3.0f, "the setter that failed changed nothing");
        el_effect_set_neon_target(e, 2);
        el_effect_set_neon_count(e, 3);
        Expect(Intensity(e) == defaultIntensity, "growing again appends a DEFAULT rect, not the one dropped");

        // Zero rects (D10).
        Expect(el_effect_set_neon_count(e, 0) == EL_SUCCESS && Count(e) == 0, "count 0 is legal");
        el_effect_set_neon_target(e, 0);
        Expect(el_effect_set_intensity(e, 1.0f) == EL_ERROR_INVALID_HANDLE && Intensity(e) == defaultIntensity,
               "empty group: setter refused, getter reads a default rect");
        Expect(el_effect_set_neon_count(e, EL_MAX_NEON_RECTS) == EL_SUCCESS && Count(e) == EL_MAX_NEON_RECTS, "count at the maximum");

        // Argument checks.
        Expect(el_effect_set_neon_count(nullptr, 1) == EL_ERROR_INVALID_HANDLE, "null handle: set count");
        Expect(el_effect_get_neon_count(e, nullptr) == EL_ERROR_INVALID_PARAMETER, "null out pointer: get count");
        Expect(el_effect_set_neon_target(nullptr, 0) == EL_ERROR_INVALID_HANDLE, "null handle: set target");
        Expect(el_effect_get_neon_target(e, nullptr) == EL_ERROR_INVALID_PARAMETER, "null out pointer: get target");
        Expect(el_effect_get_neon_rect_enabled(nullptr, nullptr) == EL_ERROR_INVALID_HANDLE, "null handle: get rect enabled");
        el_effect_set_neon_target(e, 3);
        Expect(el_effect_set_intensity(e, NAN) == EL_ERROR_INVALID_PARAMETER, "NaN is refused on a targeted setter");
        Expect(el_effect_set_neon_rect_enabled(e, 0) == EL_SUCCESS && RectEnabled(e) == 0, "rect 3 (the last one) is addressable");
        el_effect_destroy(e);
    }

    void CheckAnimationTarget()
    {
        std::printf("animation target\n");
        el_animation_handle_t a = el_animation_create_intensity_pulse(1.0f, 0.5f, 1.0f);
        int32_t t = -99;
        Expect(el_animation_get_neon_target(a, &t) == EL_SUCCESS && t == 0, "default target is 0");
        Expect(el_animation_set_neon_target(a, 2) == EL_SUCCESS && el_animation_get_neon_target(a, &t) == EL_SUCCESS && t == 2,
               "set and read back");
        Expect(el_animation_set_neon_target(a, -1) == EL_ERROR_INVALID_PARAMETER, "negative refused");
        Expect(el_animation_set_neon_target(a, EL_MAX_NEON_RECTS) == EL_ERROR_INVALID_PARAMETER, "at the maximum refused");
        el_animation_get_neon_target(a, &t);
        Expect(t == 2, "a refused set changes nothing");
        Expect(el_animation_set_neon_target(nullptr, 0) == EL_ERROR_INVALID_HANDLE, "null handle");
        Expect(el_animation_get_neon_target(a, nullptr) == EL_ERROR_INVALID_PARAMETER, "null out pointer");
        el_animation_destroy(a);
        el_animation_handle_t group = el_animation_create(EL_ANIM_SHIMMER);
        Expect(group && el_animation_set_neon_target(group, 3) == EL_SUCCESS && el_animation_get_neon_target(group, &t) == EL_SUCCESS &&
                   t == 3,
               "a group preset (Shimmer) takes a target too");
        el_animation_destroy(group);
    }

    bool MakeContext()
    {
        if (!glfwInit())
        {
            return false;
        }
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        GLFWwindow *window = glfwCreateWindow(64, 64, "capi-check", nullptr, nullptr);
        if (!window)
        {
            return false;
        }
        glfwMakeContextCurrent(window);
        // As demo-capi does: the host loads GL for the process.
        return gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress)) != 0;
    }

    void CheckCapture()
    {
        std::printf("el_effect_capture\n");
        el_effect_handle_t e = el_effect_create();
        Expect(el_effect_capture(e) == EL_ERROR_INVALID_HANDLE, "capture before init is refused");
        if (!MakeContext())
        {
            Expect(false, "a GL context for the capture round-trip");
            el_effect_destroy(e);
            return;
        }
        Expect(el_effect_init_with_renderers(e, EL_RENDERER_NEON) == EL_SUCCESS, "init (neon only)");
        el_effect_set_neon_count(e, 3);
        el_effect_set_neon_target(e, 1);
        el_effect_set_intensity(e, 4.5f);
        el_effect_set_neon_target(e, 2);
        el_effect_set_neon_rect_enabled(e, 0);
        Expect(el_effect_update(e, 0.0f) == EL_SUCCESS, "update pushes staging to the effect");

        // Scribble over staging, then capture: staging is the effect's base again.
        el_effect_set_neon_count(e, 2);
        el_effect_set_neon_target(e, 1);
        el_effect_set_intensity(e, 0.1f);
        Expect(el_effect_capture(e) == EL_SUCCESS, "capture");
        Expect(Count(e) == 3, "capture restores the count");
        Expect(Target(e) == 1, "capture leaves the target alone");
        Expect(Intensity(e) == 4.5f, "capture restores the targeted rect's value");
        el_effect_set_neon_target(e, 2);
        Expect(RectEnabled(e) == 0, "capture restores each rect's switch");
        el_effect_set_neon_target(e, 0);
        Expect(RectEnabled(e) == 1, "and rect 0's stays on");
        el_effect_destroy(e);
    }
}

int main(int argc, char **argv)
{
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    for (int i = 1; i < argc; ++i)
    {
        gVerbose = gVerbose || std::strcmp(argv[i], "--verbose") == 0;
    }
    CheckCountAndTarget();
    CheckAnimationTarget();
    CheckCapture();
    std::printf("capi-check: %s (%d checks, %d failure%s)\n", gFailures == 0 ? "PASS" : "FAIL", gChecks, gFailures,
                gFailures == 1 ? "" : "s");
    return gFailures == 0 ? 0 : 1;
}
