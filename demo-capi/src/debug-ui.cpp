#include "debug-ui.h"
#include "animation-presets.h"
#include "field-access.h"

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
    const int MAX_SEGMENT_BOOSTS = CapOrWarn(EL_COLLECTION_SEGMENTS, "segments");
    const int MAX_ARCS = CapOrWarn(EL_COLLECTION_ARCS, "arcs");
    constexpr int MAX_GRADIENT_LUT_SIZE = 256;
    constexpr int MAX_LOOP_SAMPLES = 128;

#if defined(PLATFORM_MACOS)
    constexpr const char *GLSL_VERSION = "#version 330 core";
#else
    constexpr const char *GLSL_VERSION = "#version 300 es";
#endif

    // --- Blend-space combo used by Neon / Optimized / segment / arc rows.
    bool BlendCombo(const char *label, el_blend_space_e &space)
    {
        const char *items[] = {"RGB", "HSV", "HSL"};
        int idx = static_cast<int>(space);
        if (ImGui::Combo(label, &idx, items, IM_ARRAYSIZE(items)))
        {
            space = static_cast<el_blend_space_e>(idx);
            return true;
        }
        return false;
    }

    const char *AnimStateName(el_animation_state_e s)
    {
        switch (s)
        {
        case EL_ANIM_STATE_PLAYING:
        {
            return "PLAYING";
        }
        case EL_ANIM_STATE_PAUSED:
        {
            return "PAUSED";
        }
        case EL_ANIM_STATE_STOPPED:
        {
            return "STOPPED";
        }
        default:
        {
            return "?";
        }
        }
    }

    ImVec4 AnimStateColor(el_animation_state_e s)
    {
        switch (s)
        {
        case EL_ANIM_STATE_PLAYING:
        {
            return ImVec4(0.30f, 0.85f, 0.35f, 1.0f);
        }
        case EL_ANIM_STATE_PAUSED:
        {
            return ImVec4(0.95f, 0.75f, 0.15f, 1.0f);
        }
        case EL_ANIM_STATE_STOPPED:
        {
            return ImVec4(0.55f, 0.55f, 0.60f, 1.0f);
        }
        default:
        {
            return ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        }
        }
    }

    // One row per cutoff: enable checkbox, then size + softness sliders
    // indented under it and greyed out while it is off. Serves both the glow's
    // pair and the opaque fill's own pair - @p fields names the three fields.
    // @p subsumed - glowSide already culls this side, so the renderer ignores
    // this GLOW cutoff. Always false for a fill cutoff.
    void DrawCutoffRow(el_effect_handle_t effect, const char *base, const char *idSuffix,
                       const F::CutoffFields &fields, bool subsumed)
    {
        bool en = false;
        float size = 0.0f, soft = 0.0f;
        F::GetCutoff(effect, fields, &en, &size, &soft);
        char enableLabel[64], sizeLabel[64], softLabel[64];
        std::snprintf(enableLabel, sizeof(enableLabel), "%s##%s", base, idSuffix);
        std::snprintf(sizeLabel, sizeof(sizeLabel), "%s size##%s", base, idSuffix);
        std::snprintf(softLabel, sizeof(softLabel), "%s softness##%s", base, idSuffix);
        bool changed = ImGui::Checkbox(enableLabel, &en);
        ImGui::Indent();
        if (!en)
        {
            ImGui::BeginDisabled();
        }
        changed |= ImGui::SliderFloat(sizeLabel, &size, 0.0f, 200.0f, "%.0f");
        changed |= ImGui::SliderFloat(softLabel, &soft, 0.0f, 20.0f, "%.1f");
        if (!en)
        {
            ImGui::EndDisabled();
        }
        if (en && subsumed)
        {
            ImGui::TextDisabled("subsumed by Glow Side - no effect");
        }
        ImGui::Unindent();
        if (changed)
        {
            F::SetCutoff(effect, fields, en, size, soft);
        }
    }

    // Draw the sliders shared between Neon and Optimized Neon sections. Reads
    // via getters and writes via setters. Suffix distinguishes ID scopes.
    void DrawSharedNeonSliders(el_effect_handle_t effect, const char *idSuffix)
    {
        auto slider = [&](const char *base, int32_t field,
                          float lo, float hi, const char *fmt = "%.2f")
        {
            char label[64];
            std::snprintf(label, sizeof(label), "%s##%s", base, idSuffix);
            float v = F::GetFloat(effect, field);
            if (ImGui::SliderFloat(label, &v, lo, hi, fmt))
            {
                F::SetFloat(effect, field, v);
            }
        };

        slider("Line Width", EL_CFG_NEON_RECT_LINE_WIDTH, 0.0f, 20.0f, "%.0f");
        // The floor is the field's own minimum (0.001); a lower value is refused.
        slider("Filament Falloff", EL_CFG_NEON_RECT_FILAMENT_FALLOFF, 0.001f, 5.0f);
        slider("Intensity", EL_CFG_NEON_RECT_INTENSITY, 0.0f, 3.0f);
        slider("Glow Radius", EL_CFG_NEON_RECT_GLOW_RADIUS, 0.0f, 80.0f, "%.0f");
        slider("Bloom Strength", EL_CFG_NEON_RECT_BLOOM_STRENGTH, 0.0f, 2.0f);
        slider("Hue Rotation Rate", EL_CFG_NEON_RECT_HUE_ROTATION_RATE, 0.0f, 2.0f);

        const el_glow_side_e side = static_cast<el_glow_side_e>(F::GetInt(effect, EL_CFG_NEON_RECT_GLOW_SIDE));
        const char *sideItems[] = {"Both", "Inside", "Outside"};
        int sideIdx = static_cast<int>(side);
        char sideLabel[64];
        std::snprintf(sideLabel, sizeof(sideLabel), "Glow Side##%s", idSuffix);
        if (ImGui::Combo(sideLabel, &sideIdx, sideItems, IM_ARRAYSIZE(sideItems)))
        {
            F::SetInt(effect, EL_CFG_NEON_RECT_GLOW_SIDE, sideIdx);
        }
        // Hidden at BOTH, where the field is ignored - matching demo/, which
        // has always gated it. The two UIs are hand-maintained forks and this
        // one had drifted: the slider was live here and moved nothing.
        if (side != EL_GLOW_SIDE_BOTH)
        {
            float softness = F::GetFloat(effect, EL_CFG_NEON_RECT_GLOW_SIDE_SOFTNESS);
            char softLabel[64];
            std::snprintf(softLabel, sizeof(softLabel), "Side Softness##%s", idSuffix);
            if (ImGui::SliderFloat(softLabel, &softness, 0.0f, 20.0f, "%.1f"))
            {
                F::SetFloat(effect, EL_CFG_NEON_RECT_GLOW_SIDE_SOFTNESS, softness);
            }
        }

        // The GLOW's cutoffs. One on the side glowSide culls is ignored (see
        // neon.frag's band-distance block and docs/design/glow-side-comparison.md
        // section 4.3); neither reaches the opaque fill, which has its own
        // pair in the opaque section.
        DrawCutoffRow(effect, "Inside Cutoff", idSuffix, F::GLOW_INSIDE_CUTOFF,
                      side == EL_GLOW_SIDE_OUTSIDE);
        DrawCutoffRow(effect, "Outside Cutoff", idSuffix, F::GLOW_OUTSIDE_CUTOFF,
                      side == EL_GLOW_SIDE_INSIDE);
    }

    // The stop editor shared by a segment's and an arc's own stops: one row per
    // stop (position slider, colour, remove) and an Add button. @p tag names
    // the ImGui ids ("Seg" / "Arc").
    void DrawOwnStops(el_effect_handle_t effect, F::StopList list, int32_t item,
                      const char *tag, const char *idSuffix, int32_t stopCount)
    {
        char posLabel[32], colLabel[32];
        std::snprintf(posLabel, sizeof(posLabel), "Pos##%sStop", tag);
        std::snprintf(colLabel, sizeof(colLabel), "Col##%sStop", tag);
        for (int32_t j = 0; j < stopCount; ++j)
        {
            ImGui::PushID(j);
            F::Stop st = F::GetStop(effect, list, item, j);
            bool sc = false;
            ImGui::SetNextItemWidth(90.0f);
            sc |= ImGui::SliderFloat(posLabel, &st.position, 0.0f, 1.0f, "%.2f");
            ImGui::SameLine();
            sc |= ImGui::ColorEdit4(colLabel, st.rgba, ImGuiColorEditFlags_NoInputs);
            if (sc)
            {
                F::SetStop(effect, list, item, j, st);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("X"))
            {
                // Shift-down + shrink for one entry.
                for (int32_t k = j; k < stopCount - 1; ++k)
                {
                    F::SetStop(effect, list, item, k, F::GetStop(effect, list, item, k + 1));
                }
                F::ResizeStops(effect, list, item, stopCount - 1);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        char addLabel[64];
        std::snprintf(addLabel, sizeof(addLabel), "+ Add Stop##%sAdd%s%d", tag, idSuffix, item);
        if (stopCount < MAX_COLOR_STOPS && ImGui::Button(addLabel))
        {
            float lastPos = 0.0f;
            if (stopCount > 0)
            {
                lastPos = F::GetStop(effect, list, item, stopCount - 1).position;
            }
            F::ResizeStops(effect, list, item, stopCount + 1);
            F::Stop added;
            added.position = std::min(1.0f, lastPos + 0.25f);
            added.rgba[0] = added.rgba[1] = added.rgba[2] = added.rgba[3] = 1.0f;
            F::SetStop(effect, list, item, stopCount, added);
        }
    }

    // Segment boost row: reads/writes one segment through the field surface.
    // Returns true if the row's Remove button was clicked (caller handles the
    // shift-down + count-shrink).
    bool DrawSegmentRow(el_effect_handle_t effect, int32_t segIdx, const char *idSuffix)
    {
        const el_field_index_t at = F::At(segIdx);
        float p = F::GetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_POSITION, at);
        float l = F::GetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_LENGTH, at);
        float b = F::GetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_BOOST, at);

        char id[32];
        std::snprintf(id, sizeof(id), "##Seg%s%d", idSuffix, segIdx);

        ImGui::PushID(segIdx);
        ImGui::SetNextItemWidth(90.0f);
        bool changed = ImGui::SliderFloat((std::string("Pos") + id).c_str(), &p, 0.0f, 1.0f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90.0f);
        changed |= ImGui::SliderFloat((std::string("Len") + id).c_str(), &l, 0.02f, 0.5f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90.0f);
        changed |= ImGui::SliderFloat((std::string("Boost") + id).c_str(), &b, 0.0f, 10.0f, "%.1f");
        ImGui::SameLine();
        bool remove = ImGui::SmallButton("X");

        if (changed)
        {
            F::SetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_POSITION, p, at);
            F::SetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_LENGTH, l, at);
            F::SetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_BOOST, b, at);
        }

        // Per-segment stops + blend space
        char header[64];
        const int32_t stopCount = F::StopCount(effect, F::StopList::SEGMENT, segIdx);
        std::snprintf(header, sizeof(header),
                      "Stops (%d)%s##SegHdr%s%d",
                      stopCount, stopCount == 0 ? " - inherits base" : "", idSuffix, segIdx);

        ImGui::Indent();
        if (ImGui::CollapsingHeader(header))
        {
            el_blend_space_e blend = static_cast<el_blend_space_e>(
                F::GetInt(effect, EL_CFG_NEON_RECT_SEGMENT_BLEND_SPACE, at));
            ImGui::SetNextItemWidth(120.0f);
            char blendLabel[64];
            std::snprintf(blendLabel, sizeof(blendLabel), "Blend##SegBlend%s%d", idSuffix, segIdx);
            if (BlendCombo(blendLabel, blend))
            {
                F::SetInt(effect, EL_CFG_NEON_RECT_SEGMENT_BLEND_SPACE, static_cast<int32_t>(blend), at);
            }
            DrawOwnStops(effect, F::StopList::SEGMENT, segIdx, "Seg", idSuffix, stopCount);
        }
        ImGui::Unindent();
        ImGui::PopID();
        return remove;
    }

    bool DrawArcRow(el_effect_handle_t effect, int32_t arcIdx, const char *idSuffix)
    {
        const el_field_index_t at = F::At(arcIdx);
        float st = F::GetFloat(effect, EL_CFG_NEON_RECT_ARC_START, at);
        float ln = F::GetFloat(effect, EL_CFG_NEON_RECT_ARC_LENGTH, at);
        float in = F::GetFloat(effect, EL_CFG_NEON_RECT_ARC_INTENSITY, at);

        char id[32];
        std::snprintf(id, sizeof(id), "##Arc%s%d", idSuffix, arcIdx);

        ImGui::PushID(arcIdx);
        ImGui::SetNextItemWidth(80.0f);
        bool changed = ImGui::SliderFloat((std::string("Start") + id).c_str(), &st, 0.0f, 1.0f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.0f);
        changed |= ImGui::SliderFloat((std::string("Len") + id).c_str(), &ln, 0.0f, 1.0f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.0f);
        changed |= ImGui::SliderFloat((std::string("Int") + id).c_str(), &in, 0.0f, 4.0f, "%.2f");
        ImGui::SameLine();
        bool remove = ImGui::SmallButton("X");

        if (changed)
        {
            F::SetFloat(effect, EL_CFG_NEON_RECT_ARC_START, st, at);
            F::SetFloat(effect, EL_CFG_NEON_RECT_ARC_LENGTH, ln, at);
            F::SetFloat(effect, EL_CFG_NEON_RECT_ARC_INTENSITY, in, at);
        }

        const int32_t stopCount = F::StopCount(effect, F::StopList::ARC, arcIdx);
        char header[64];
        std::snprintf(header, sizeof(header),
                      "Stops (%d)%s##ArcHdr%s%d",
                      stopCount, stopCount == 0 ? " - inherits base" : "", idSuffix, arcIdx);

        ImGui::Indent();
        if (ImGui::CollapsingHeader(header))
        {
            el_blend_space_e blend = static_cast<el_blend_space_e>(
                F::GetInt(effect, EL_CFG_NEON_RECT_ARC_BLEND_SPACE, at));
            ImGui::SetNextItemWidth(120.0f);
            char blendLabel[64];
            std::snprintf(blendLabel, sizeof(blendLabel), "Blend##ArcBlend%s%d", idSuffix, arcIdx);
            if (BlendCombo(blendLabel, blend))
            {
                F::SetInt(effect, EL_CFG_NEON_RECT_ARC_BLEND_SPACE, static_cast<int32_t>(blend), at);
            }
            DrawOwnStops(effect, F::StopList::ARC, arcIdx, "Arc", idSuffix, stopCount);
        }
        ImGui::Unindent();
        ImGui::PopID();
        return remove;
    }

    // Removes segment @p removeIdx by shifting later entries down then shrinking count.
    // The shift copies the segment's own fields; its stops and blend space stay
    // with the slot, as they did through the per-field calls.
    void RemoveSegment(el_effect_handle_t effect, int32_t removeIdx, int32_t count)
    {
        for (int32_t k = removeIdx; k < count - 1; ++k)
        {
            const el_field_index_t from = F::At(k + 1);
            const el_field_index_t to = F::At(k);
            F::SetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_POSITION,
                        F::GetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_POSITION, from), to);
            F::SetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_LENGTH,
                        F::GetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_LENGTH, from), to);
            F::SetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_BOOST,
                        F::GetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_BOOST, from), to);
        }
        F::Resize(effect, EL_COLLECTION_SEGMENTS, count - 1);
    }

    void RemoveArc(el_effect_handle_t effect, int32_t removeIdx, int32_t count)
    {
        for (int32_t k = removeIdx; k < count - 1; ++k)
        {
            const el_field_index_t from = F::At(k + 1);
            const el_field_index_t to = F::At(k);
            F::SetFloat(effect, EL_CFG_NEON_RECT_ARC_START,
                        F::GetFloat(effect, EL_CFG_NEON_RECT_ARC_START, from), to);
            F::SetFloat(effect, EL_CFG_NEON_RECT_ARC_LENGTH,
                        F::GetFloat(effect, EL_CFG_NEON_RECT_ARC_LENGTH, from), to);
            F::SetFloat(effect, EL_CFG_NEON_RECT_ARC_INTENSITY,
                        F::GetFloat(effect, EL_CFG_NEON_RECT_ARC_INTENSITY, from), to);
            F::SetInt(effect, EL_CFG_NEON_RECT_ARC_BLEND_SPACE,
                      F::GetInt(effect, EL_CFG_NEON_RECT_ARC_BLEND_SPACE, from), to);
        }
        F::Resize(effect, EL_COLLECTION_ARCS, count - 1);
    }

    void DrawSegmentAndArcRows(el_effect_handle_t effect, const char *idSuffix)
    {
        const int32_t segCount = F::Count(effect, EL_COLLECTION_SEGMENTS);
        ImGui::TextDisabled("Segment Lights (%d / %d) - additive",
                            segCount, MAX_SEGMENT_BOOSTS);
        for (int32_t i = 0; i < segCount; ++i)
        {
            if (DrawSegmentRow(effect, i, idSuffix))
            {
                RemoveSegment(effect, i, segCount);
                break;
            }
        }
        char addSegLabel[64];
        std::snprintf(addSegLabel, sizeof(addSegLabel), "+ Add Segment##%s", idSuffix);
        if (segCount < MAX_SEGMENT_BOOSTS && ImGui::Button(addSegLabel))
        {
            const el_field_index_t at = F::At(segCount);
            F::Resize(effect, EL_COLLECTION_SEGMENTS, segCount + 1);
            F::SetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_POSITION, 0.0f, at);
            F::SetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_LENGTH, 0.15f, at);
            F::SetFloat(effect, EL_CFG_NEON_RECT_SEGMENT_BOOST, 4.0f, at);
        }

        const int32_t arcCount = F::Count(effect, EL_COLLECTION_ARCS);
        ImGui::TextDisabled("Arcs (%d / %d) - winner-take-all", arcCount, MAX_ARCS);
        for (int32_t i = 0; i < arcCount; ++i)
        {
            if (DrawArcRow(effect, i, idSuffix))
            {
                RemoveArc(effect, i, arcCount);
                break;
            }
        }
        char addArcLabel[64];
        std::snprintf(addArcLabel, sizeof(addArcLabel), "+ Add Arc##%s", idSuffix);
        if (arcCount < MAX_ARCS && ImGui::Button(addArcLabel))
        {
            const el_field_index_t at = F::At(arcCount);
            F::Resize(effect, EL_COLLECTION_ARCS, arcCount + 1);
            F::SetFloat(effect, EL_CFG_NEON_RECT_ARC_START, 0.0f, at);
            F::SetFloat(effect, EL_CFG_NEON_RECT_ARC_LENGTH, 0.25f, at);
            F::SetFloat(effect, EL_CFG_NEON_RECT_ARC_INTENSITY, 1.0f, at);
            F::SetInt(effect, EL_CFG_NEON_RECT_ARC_BLEND_SPACE, EL_BLEND_SPACE_RGB, at);
        }
    }

    void DrawColorStopsList(el_effect_handle_t effect, const char *idSuffix)
    {
        const F::StopList list = F::StopList::RECT;
        const int32_t stopCount = F::StopCount(effect, list);
        for (int32_t i = 0; i < stopCount; ++i)
        {
            ImGui::PushID(i);
            F::Stop st = F::GetStop(effect, list, 0, i);
            bool changed = false;
            char posLabel[64];
            std::snprintf(posLabel, sizeof(posLabel), "Pos##%s", idSuffix);
            changed |= ImGui::SliderFloat(posLabel, &st.position, 0.0f, 1.0f, "%.2f");
            ImGui::SameLine();
            char colLabel[64];
            std::snprintf(colLabel, sizeof(colLabel), "Col##%s", idSuffix);
            changed |= ImGui::ColorEdit4(colLabel, st.rgba, ImGuiColorEditFlags_NoInputs);
            if (changed)
            {
                F::SetStop(effect, list, 0, i, st);
            }
            ImGui::SameLine();
            if (stopCount > 1 && ImGui::SmallButton("X"))
            {
                for (int32_t k = i; k < stopCount - 1; ++k)
                {
                    F::SetStop(effect, list, 0, k, F::GetStop(effect, list, 0, k + 1));
                }
                F::ResizeStops(effect, list, 0, stopCount - 1);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        char addLabel[64];
        std::snprintf(addLabel, sizeof(addLabel), "+ Add Stop##%s", idSuffix);
        if (stopCount < MAX_COLOR_STOPS && ImGui::Button(addLabel))
        {
            float lastPos = 0.0f;
            if (stopCount > 0)
            {
                lastPos = F::GetStop(effect, list, 0, stopCount - 1).position;
            }
            F::ResizeStops(effect, list, 0, stopCount + 1);
            F::Stop added;
            added.position = std::min(1.0f, lastPos + 0.1f);
            added.rgba[0] = added.rgba[1] = added.rgba[2] = added.rgba[3] = 1.0f;
            F::SetStop(effect, list, 0, stopCount, added);
        }
    }

    const char *LayerName(uint32_t layer)
    {
        switch (layer)
        {
        case EL_RENDERER_NEON:
        {
            return "Neon";
        }
        case EL_RENDERER_DROPLETS:
        {
            return "Droplets";
        }
        case EL_RENDERER_LENS_FLARE:
        {
            return "Lens flare";
        }
        case EL_RENDERER_SPOTLIGHT:
        {
            return "Spotlight";
        }
        case EL_RENDERER_DEBUG:
        {
            return "Debug overlays";
        }
        default:
        {
            return "Unknown";
        }
        }
    }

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

    buildGeometrySection(effect);
    buildLayerOrderSection(effect);
    buildNeonSection(effect);
    buildDebugSection(effect);
    buildDropletsSection(effect);
    buildLensFlareSection(effect);
    buildSpotlightSection(effect);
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
// Geometry
// ---------------------------------------------------------------------------

void DebugUI::buildGeometrySection(el_effect_handle_t effect)
{
    if (!ImGui::CollapsingHeader("Geometry", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }

    F::Geometry g = F::GetGeometry(effect);
    bool changed = false;
    changed |= ImGui::SliderFloat("Width", &g.width, 100.0f, 1600.0f, "%.0f");
    changed |= ImGui::SliderFloat("Height", &g.height, 100.0f, 1200.0f, "%.0f");
    changed |= ImGui::SliderFloat("Pos X", &g.x, 0.0f, 1600.0f, "%.0f");
    changed |= ImGui::SliderFloat("Pos Y", &g.y, 0.0f, 1200.0f, "%.0f");
    changed |= ImGui::SliderFloat("Corner Radius", &g.cornerRadius, 0.0f, 200.0f, "%.0f");
    if (changed)
    {
        F::SetGeometry(effect, g);
    }

    const el_winding_e winding = static_cast<el_winding_e>(F::GetInt(effect, EL_CFG_NEON_RECT_GEOMETRY_WINDING));
    const char *items[] = {"CW", "CCW"};
    int idx = static_cast<int>(winding);
    if (ImGui::Combo("Winding", &idx, items, IM_ARRAYSIZE(items)))
    {
        F::SetInt(effect, EL_CFG_NEON_RECT_GEOMETRY_WINDING, idx);
    }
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

    if (!ImGui::CollapsingHeader("Layer order"))
    {
        return;
    }

    ImGui::TextDisabled("Top of the list draws last, over everything below it.");

    const int count = static_cast<int>(order.size());
    int swapWith = -1;
    int swapAt = -1;

    // Listed TOP first, the way a layer stack reads; the ABI's order is
    // bottom first, so row r shows index count - 1 - r.
    for (int row = 0; row < count; row++)
    {
        const int i = count - 1 - row;
        ImGui::PushID(i);
        ImGui::BeginDisabled(i == count - 1);
        if (ImGui::ArrowButton("##Up", ImGuiDir_Up))
        {
            swapAt = i;
            swapWith = i + 1;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(i == 0);
        if (ImGui::ArrowButton("##Down", ImGuiDir_Down))
        {
            swapAt = i;
            swapWith = i - 1;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Text("%d  %s%s", i, LayerName(order[static_cast<size_t>(i)]),
                    i == 0 ? "  (bottom)" : (i == count - 1 ? "  (top)" : ""));
        ImGui::PopID();
    }

    // Applied after the loop so the rows above all read the same order.
    // Swapping two neighbours always leaves a valid order to hand back whole.
    if (swapAt >= 0)
    {
        std::swap(order[static_cast<size_t>(swapAt)], order[static_cast<size_t>(swapWith)]);
        el_effect_set_renderer_order(effect, order.data(), static_cast<int32_t>(order.size()));
    }

    if (ImGui::Button("Default##LayerOrder"))
    {
        el_effect_set_renderer_order(effect, mDefaultLayerOrder.data(),
                                     static_cast<int32_t>(mDefaultLayerOrder.size()));
    }
    ImGui::SameLine();
    if (ImGui::Button("Spotlight at bottom##LayerOrder"))
    {
        // The spotlight first, everything else in its current order. Nothing to
        // do if the spotlight layer was not registered.
        auto spot = std::find(order.begin(), order.end(), static_cast<uint32_t>(EL_RENDERER_SPOTLIGHT));
        if (spot != order.end())
        {
            std::rotate(order.begin(), spot, spot + 1);
            el_effect_set_renderer_order(effect, order.data(), static_cast<int32_t>(order.size()));
        }
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Draws the cones first, so the neon composites over them by its own\n"
                          "coverage instead of the cones adding onto the neon. The neon's opaque\n"
                          "fill, if on, then covers any cone inside the rect.");
    }
}

// ---------------------------------------------------------------------------
// Neon
// ---------------------------------------------------------------------------

void DebugUI::buildNeonSection(el_effect_handle_t effect)
{
    if (!ImGui::CollapsingHeader("Neon", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }

    bool en = F::GetBool(effect, EL_CFG_NEON_ENABLE);
    if (ImGui::Checkbox("Enable##Neon", &en))
    {
        F::SetBool(effect, EL_CFG_NEON_ENABLE, en);
    }
    if (!en)
    {
        return;
    }

    // --- Performance ------------------------------------------------------
    // The half-res path is a resolution scale on the one neon renderer, not a
    // second renderer. Res Scale is the size of the buffer the glow is shaded
    // into (1.0 = full size).
    if (ImGui::TreeNodeEx("Performance##Neon", ImGuiTreeNodeFlags_DefaultOpen))
    {
        float scale = F::GetFloat(effect, EL_CFG_NEON_RESOLUTION_SCALE);
        if (ImGui::SliderFloat("Res Scale##Neon", &scale, 0.125f, 1.0f, "%.3f"))
        {
            F::SetFloat(effect, EL_CFG_NEON_RESOLUTION_SCALE, scale);
        }

        int32_t samples = F::GetInt(effect, EL_CFG_NEON_RECT_NUM_SAMPLES);
        if (ImGui::SliderInt("Samples##Neon", &samples, 8, MAX_LOOP_SAMPLES))
        {
            F::SetInt(effect, EL_CFG_NEON_RECT_NUM_SAMPLES, samples);
        }

        int32_t lutSize = F::GetInt(effect, EL_CFG_NEON_RECT_GRADIENT_LUT_SIZE);
        if (ImGui::SliderInt("LUT Size##Neon", &lutSize, 32, MAX_GRADIENT_LUT_SIZE))
        {
            F::SetInt(effect, EL_CFG_NEON_RECT_GRADIENT_LUT_SIZE, lutSize);
        }
        ImGui::TreePop();
    }

    const el_opaque_mode_e opaqueMode = static_cast<el_opaque_mode_e>(F::GetInt(effect, EL_CFG_NEON_RECT_OPAQUE_MODE));
    const char *opaqueItems[] = {"None", "Outside", "Inside", "Both", "All"};
    int opaqueIdx = static_cast<int>(opaqueMode);
    if (ImGui::Combo("Opaque##Neon", &opaqueIdx, opaqueItems, IM_ARRAYSIZE(opaqueItems)))
    {
        F::SetInt(effect, EL_CFG_NEON_RECT_OPAQUE_MODE, opaqueIdx);
    }
    if (opaqueMode != EL_OPAQUE_MODE_NONE)
    {
        float col[4] = {0, 0, 0, 0};
        F::GetVec4(effect, EL_CFG_NEON_RECT_OPAQUE_COLOR, col);
        ImGui::SameLine();
        if (ImGui::ColorEdit4("Opaque Color##Neon", col,
                              ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreview))
        {
            F::SetVec4(effect, EL_CFG_NEON_RECT_OPAQUE_COLOR, col);
        }
        // The fill's OWN cutoffs, independent of the glow's. Only the sides
        // the current mode fills are shown - ALL has neither.
        if (opaqueMode == EL_OPAQUE_MODE_INSIDE || opaqueMode == EL_OPAQUE_MODE_BOTH)
        {
            DrawCutoffRow(effect, "Fill Inside Cutoff", "Neon", F::FILL_INSIDE_CUTOFF, false);
        }
        if (opaqueMode == EL_OPAQUE_MODE_OUTSIDE || opaqueMode == EL_OPAQUE_MODE_BOTH)
        {
            DrawCutoffRow(effect, "Fill Outside Cutoff", "Neon", F::FILL_OUTSIDE_CUTOFF, false);
        }
    }

    DrawSharedNeonSliders(effect, "Neon");
    DrawSegmentAndArcRows(effect, "Neon");

    el_blend_space_e blend = static_cast<el_blend_space_e>(F::GetInt(effect, EL_CFG_NEON_RECT_BLEND_SPACE));
    if (BlendCombo("Blend Space##Neon", blend))
    {
        F::SetInt(effect, EL_CFG_NEON_RECT_BLEND_SPACE, static_cast<int32_t>(blend));
    }

    float transDur = F::GetFloat(effect, EL_CFG_NEON_RECT_COLOR_TRANSITION_DURATION);
    if (ImGui::SliderFloat("Color Transition (s)##Neon", &transDur, 0.0f, 2.0f, "%.2f"))
    {
        F::SetFloat(effect, EL_CFG_NEON_RECT_COLOR_TRANSITION_DURATION, transDur);
    }

    DrawColorStopsList(effect, "Neon");
}

void DebugUI::buildDebugSection(el_effect_handle_t effect)
{
    if (!ImGui::CollapsingHeader("Debug Overlays"))
    {
        return;
    }

    // Drawn by DebugRenderer, which the C ABI registers under
    // EL_RENDERER_DEBUG (included in EL_RENDERER_ALL). The three flags below
    // are the whole surface this panel uses.
    bool sl = F::GetBool(effect, EL_CFG_DEBUG_SHOW_GRADIENT_LUT);
    if (ImGui::Checkbox("Show Gradient LUT##Debug", &sl))
    {
        F::SetBool(effect, EL_CFG_DEBUG_SHOW_GRADIENT_LUT, sl);
    }
    bool ss = F::GetBool(effect, EL_CFG_DEBUG_SHOW_COLOR_STOPS);
    if (ImGui::Checkbox("Show Color Stops##Debug", &ss))
    {
        F::SetBool(effect, EL_CFG_DEBUG_SHOW_COLOR_STOPS, ss);
    }

    // The bounding box - one of this layer's overlays.
    bool w = F::GetBool(effect, EL_CFG_DEBUG_SHOW_WIREFRAME);
    if (ImGui::Checkbox("Show Wireframe##Debug", &w))
    {
        F::SetBool(effect, EL_CFG_DEBUG_SHOW_WIREFRAME, w);
    }
    if (w)
    {
        float col[4] = {0, 0, 0, 0};
        F::GetVec4(effect, EL_CFG_DEBUG_WIREFRAME_COLOR, col);
        ImGui::SameLine();
        if (ImGui::ColorEdit4("##WireColor", col,
                              ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaPreview))
        {
            F::SetVec4(effect, EL_CFG_DEBUG_WIREFRAME_COLOR, col);
        }
    }

    if (!F::GetBool(effect, EL_CFG_NEON_ENABLE))
    {
        ImGui::TextDisabled("Neon is off - LUT / stops have nothing to annotate.");
    }
}

// ---------------------------------------------------------------------------
// Droplets
// ---------------------------------------------------------------------------

void DebugUI::buildDropletsSection(el_effect_handle_t effect)
{
    if (!ImGui::CollapsingHeader("Droplets (rain on glass)", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }

    bool en = F::GetBool(effect, EL_CFG_DROPLETS_ENABLE);
    if (ImGui::Checkbox("Enable##Drop", &en))
    {
        F::SetBool(effect, EL_CFG_DROPLETS_ENABLE, en);
    }
    if (!en)
        return;

    float amount = F::GetFloat(effect, EL_CFG_DROPLETS_AMOUNT);
    if (ImGui::SliderFloat("Rain Amount##Drop", &amount, 0.0f, 1.0f))
    {
        F::SetFloat(effect, EL_CFG_DROPLETS_AMOUNT, amount);
    }

    float speed = F::GetFloat(effect, EL_CFG_DROPLETS_SPEED);
    if (ImGui::SliderFloat("Speed##Drop", &speed, 0.0f, 4.0f))
    {
        F::SetFloat(effect, EL_CFG_DROPLETS_SPEED, speed);
    }

    int lanes = F::GetInt(effect, EL_CFG_DROPLETS_LANES);
    if (ImGui::SliderInt("Lanes##Drop", &lanes, 1, 6))
    {
        F::SetInt(effect, EL_CFG_DROPLETS_LANES, lanes);
    }

    float tint[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    F::GetVec4(effect, EL_CFG_DROPLETS_TINT, tint);
    if (ImGui::ColorEdit4("Tint##Drop", tint,
                          ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreview))
    {
        F::SetVec4(effect, EL_CFG_DROPLETS_TINT, tint);
    }

    ImGui::TextDisabled("Side follows Neon > Glow Side / Softness");
}

// ---------------------------------------------------------------------------
// Spotlights
// ---------------------------------------------------------------------------

void DebugUI::buildSpotlightSection(el_effect_handle_t effect)
{
    if (!ImGui::CollapsingHeader("Spotlights", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }

    bool en = F::GetBool(effect, EL_CFG_SPOTLIGHT_ENABLE);
    if (ImGui::Checkbox("Enable##Spot", &en))
    {
        F::SetBool(effect, EL_CFG_SPOTLIGHT_ENABLE, en);
    }
    if (!en)
        return;

    float resScale = F::GetFloat(effect, EL_CFG_SPOTLIGHT_RESOLUTION_SCALE);
    if (ImGui::SliderFloat("Res Scale##Spot", &resScale, 0.125f, 1.0f, "%.3f"))
    {
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_RESOLUTION_SCALE, resScale);
    }

    // The ceiling is the library's (el_collection_info), read rather than
    // kept in step by hand; only used to grey out the Add button.
    const int MAX_LAMPS = CapOrWarn(EL_COLLECTION_LAMPS, "lamps");

    // Fetched here rather than after the clip block because two hints need it:
    // the res-scale note just below and the zero-size note after the clip
    // block, both of which have to ask whether any lamp opted in.
    int count = F::Count(effect, EL_COLLECTION_LAMPS);

    if (resScale < 1.0f)
    {
        // The library holds the scale at 1.0 while a clipped lamp is enabled,
        // because the clip edge has to be resolved at full resolution. Say so
        // here, or the slider reads as broken: it moves and the frame does not
        // change. Mirrors the library's own test - the lamps that DRAW, within
        // the ceiling.
        const int drawnLamps = count < MAX_LAMPS ? count : MAX_LAMPS;
        bool anyClippedLamp = false;
        for (int i = 0; i < drawnLamps; i++)
        {
            const bool lampClipped = F::GetBool(effect, EL_CFG_SPOTLIGHT_LAMP_CLIPPED, F::At(i));
            const bool lampEnabled = F::GetBool(effect, EL_CFG_SPOTLIGHT_LAMP_ENABLE, F::At(i));
            const float lampIntensity = F::GetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_INTENSITY, F::At(i));
            if (lampClipped && lampEnabled && lampIntensity > 0.0f)
            {
                anyClippedLamp = true;
                break;
            }
        }

        if (anyClippedLamp)
        {
            ImGui::TextDisabled("Held at 1.0: a clipped lamp is enabled.");
        }
        else
        {
            ImGui::TextDisabled("Below 1.0 only pays above ~6 lamps.");
        }
    }

    // --- Clip area: ONE region for the layer, opted into per lamp below. ---
    //
    // Always shown, never gated behind an enable: the area has none, and
    // whether it bites is each lamp's own "Clip This Lamp". Hiding it behind a
    // checkbox here would invent a second switch in the UI that does not exist
    // in the ABI.
    ImGui::SeparatorText("Clip Area");
    {
        ImGui::Indent();

        const el_clip_mode_e mode = static_cast<el_clip_mode_e>(F::GetInt(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_MODE));
        const char *clipItems[] = {"Keep Inside", "Keep Outside"};
        int modeIdx = static_cast<int>(mode);
        if (ImGui::Combo("Mode##SpotClip", &modeIdx, clipItems, IM_ARRAYSIZE(clipItems)))
        {
            F::SetInt(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_MODE, modeIdx);
        }

        // Same app coordinates as the lamp positions: top-left origin, +y down.
        float cw = F::GetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_WIDTH);
        float ch = F::GetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_HEIGHT);
        float cr = F::GetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_CORNER_RADIUS);
        float cpos[2] = {0.0f, 0.0f};
        F::GetVec2(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_POSITION, cpos);
        float &cx = cpos[0];
        float &cy = cpos[1];
        bool rectDirty = false;
        rectDirty |= ImGui::SliderFloat("X##SpotClip", &cx, -200.0f, 2400.0f, "%.0f px");
        rectDirty |= ImGui::SliderFloat("Y##SpotClip", &cy, -200.0f, 1600.0f, "%.0f px");
        rectDirty |= ImGui::SliderFloat("Width##SpotClip", &cw, 0.0f, 2400.0f, "%.0f px");
        rectDirty |= ImGui::SliderFloat("Height##SpotClip", &ch, 0.0f, 1600.0f, "%.0f px");
        rectDirty |= ImGui::SliderFloat("Corner Radius##SpotClip", &cr, 0.0f, 400.0f, "%.0f px");
        if (rectDirty)
        {
            F::SetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_WIDTH, cw);
            F::SetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_HEIGHT, ch);
            F::SetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_CORNER_RADIUS, cr);
            F::SetVec2(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_POSITION, cpos);
        }

        float edgeSoft = F::GetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_EDGE_SOFTNESS);
        if (ImGui::SliderFloat("Edge Softness##SpotClip", &edgeSoft, 0.0f, 40.0f, "%.1f px"))
        {
            F::SetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_EDGE_SOFTNESS, edgeSoft);
        }

        // The clip is NOT bound to the effect's geometry - the spotlight layer
        // reads nothing but its own sub-config. This button copies the rect
        // across once, on demand.
        if (ImGui::SmallButton("Match Rect##SpotClip"))
        {
            const F::Geometry geo = F::GetGeometry(effect);
            const float pos[2] = {geo.x, geo.y};
            F::SetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_WIDTH, geo.width);
            F::SetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_HEIGHT, geo.height);
            F::SetFloat(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_CORNER_RADIUS, geo.cornerRadius);
            F::SetVec2(effect, EL_CFG_SPOTLIGHT_CLIP_AREA_POSITION, pos);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("copy once - it does not follow the rect");

        // The one trap left now that the area has no enable of its own: the
        // defaults are 0 x 0, and a zero-size KEEP_INSIDE area keeps nothing.
        // Only worth saying when a lamp has actually opted in, since otherwise
        // the area is inert whatever it holds.
        bool anyClipped = false;
        for (int i = 0; i < count && !anyClipped; i++)
        {
            anyClipped = F::GetBool(effect, EL_CFG_SPOTLIGHT_LAMP_CLIPPED, F::At(i));
        }
        if (anyClipped &&
            modeIdx == static_cast<int>(EL_CLIP_KEEP_INSIDE) &&
            (cw <= 0.0f || ch <= 0.0f))
        {
            ImGui::TextDisabled("Zero-size area: every clipped lamp draws nothing.");
        }

        ImGui::Unindent();
    }
    ImGui::Separator();

    ImGui::Text("%d / %d lamps", count, MAX_LAMPS);
    ImGui::SameLine();
    if (ImGui::SmallButton("+ Add##Spot") && count < MAX_LAMPS)
    {
        const F::Geometry geo = F::GetGeometry(effect);
        const el_field_index_t at = F::At(count);
        const float lampPos[2] = {geo.x + geo.width * 0.5f, geo.y - 60.0f};
        F::Resize(effect, EL_COLLECTION_LAMPS, count + 1);
        F::SetVec2(effect, EL_CFG_SPOTLIGHT_LAMP_POSITION, lampPos, at);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_ANGLE, 90.0f, at);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_BEAM_ANGLE, 26.0f, at);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_THROW_LENGTH, 215.0f, at);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_APERTURE_WIDTH, 13.0f, at);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_SOFTNESS, 0.55f, at);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_INTENSITY, 1.15f, at);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_BLOOM, 0.4f, at);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_BLOOM_RADIUS, 20.0f, at);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_COLOR_TEMP, 5600.0f, at);
        mSpotlightSelected = count;
        count += 1;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear##Spot"))
    {
        F::Resize(effect, EL_COLLECTION_LAMPS, 0);
        mSpotlightSelected = 0;
        count = 0;
    }

    if (count <= 0)
    {
        ImGui::TextDisabled("No lamps. Add one to light something.");
        return;
    }

    if (mSpotlightSelected >= count)
    {
        mSpotlightSelected = count - 1;
    }
    if (mSpotlightSelected < 0)
    {
        mSpotlightSelected = 0;
    }

    for (int i = 0; i < count; i++)
    {
        const float angle = F::GetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_ANGLE, F::At(i));
        char label[64];
        std::snprintf(label, sizeof(label), "lamp %d  %.0f deg##SpotPick%d", i, angle, i);
        if (ImGui::RadioButton(label, mSpotlightSelected == i))
        {
            mSpotlightSelected = i;
        }
    }

    // No per-lamp removal here: the ABI resizes the list from the end, and
    // erasing from the middle would need a read-shift-write loop that the C++
    // demo gets for free from std::vector::erase. Clear and rebuild instead.
    ImGui::SameLine();
    if (ImGui::SmallButton("Drop Last##Spot"))
    {
        F::Resize(effect, EL_COLLECTION_LAMPS, count - 1);
        if (mSpotlightSelected >= count - 1)
        {
            mSpotlightSelected = count - 2;
        }
        return;
    }

    const int sel = mSpotlightSelected;

    ImGui::Separator();
    const el_field_index_t lamp = F::At(sel);
    bool lampEn = F::GetBool(effect, EL_CFG_SPOTLIGHT_LAMP_ENABLE, lamp);
    if (ImGui::Checkbox("Lamp Enabled##Spot", &lampEn))
    {
        F::SetBool(effect, EL_CFG_SPOTLIGHT_LAMP_ENABLE, lampEn, lamp);
    }

    bool lampClipEn = F::GetBool(effect, EL_CFG_SPOTLIGHT_LAMP_CLIPPED, lamp);
    if (ImGui::Checkbox("Clip This Lamp##Spot", &lampClipEn))
    {
        F::SetBool(effect, EL_CFG_SPOTLIGHT_LAMP_CLIPPED, lampClipEn, lamp);
    }

    float lampPos[2] = {0.0f, 0.0f};
    F::GetVec2(effect, EL_CFG_SPOTLIGHT_LAMP_POSITION, lampPos, lamp);
    float angle = F::GetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_ANGLE, lamp);
    bool placementDirty = false;
    placementDirty |= ImGui::SliderFloat("Position X##Spot", &lampPos[0], -200.0f, 2400.0f, "%.0f px");
    placementDirty |= ImGui::SliderFloat("Position Y##Spot", &lampPos[1], -200.0f, 1600.0f, "%.0f px");
    placementDirty |= ImGui::SliderFloat("Direction##Spot", &angle, -180.0f, 360.0f, "%.1f deg");
    if (placementDirty)
    {
        F::SetVec2(effect, EL_CFG_SPOTLIGHT_LAMP_POSITION, lampPos, lamp);
        F::SetFloat(effect, EL_CFG_SPOTLIGHT_LAMP_ANGLE, angle, lamp);
    }

    ImGui::Separator();
    // A float slider over one lamp field; writes only when it moved.
    auto lampSlider = [&](const char *label, int32_t field, float lo, float hi, const char *fmt)
    {
        float v = F::GetFloat(effect, field, lamp);
        if (ImGui::SliderFloat(label, &v, lo, hi, fmt))
        {
            F::SetFloat(effect, field, v, lamp);
        }
    };
    lampSlider("Beam Angle##Spot", EL_CFG_SPOTLIGHT_LAMP_BEAM_ANGLE, 3.0f, 120.0f, "%.1f deg");
    // 3000 rather than the old 900 - see the same slider in demo/.
    lampSlider("Throw##Spot", EL_CFG_SPOTLIGHT_LAMP_THROW_LENGTH, 20.0f, 3000.0f, "%.0f px");
    lampSlider("Aperture##Spot", EL_CFG_SPOTLIGHT_LAMP_APERTURE_WIDTH, 2.0f, 120.0f, "%.1f px");
    lampSlider("Softness##Spot", EL_CFG_SPOTLIGHT_LAMP_SOFTNESS, 0.0f, 1.0f, "%.2f");

    // The exponent on the beam's spread loss, and the real reach control -
    // see the same slider in demo/.
    lampSlider("Spread Falloff##Spot", EL_CFG_SPOTLIGHT_LAMP_SPREAD_FALLOFF, 0.0f, 2.0f, "%.2f");

    ImGui::Separator();
    // 8.0 rather than the 3.0 beside it - see the same slider in demo/.
    lampSlider("Intensity##Spot", EL_CFG_SPOTLIGHT_LAMP_INTENSITY, 0.0f, 8.0f, "%.2f");
    lampSlider("Bloom##Spot", EL_CFG_SPOTLIGHT_LAMP_BLOOM, 0.0f, 3.0f, "%.2f");
    lampSlider("Bloom Radius##Spot", EL_CFG_SPOTLIGHT_LAMP_BLOOM_RADIUS, 4.0f, 160.0f, "%.0f px");
    lampSlider("Color Temp##Spot", EL_CFG_SPOTLIGHT_LAMP_COLOR_TEMP, 1800.0f, 8000.0f, "%.0f K");

    // Multiplied onto the colour temperature above rather than replacing it:
    // blackbody cannot reach a saturated green or magenta at any Kelvin.
    // Unclamped on purpose - above 1 brightens, and the renderer's strip solve
    // folds the brightest channel into its bound so the geometry follows.
    float tint[3] = {1.0f, 1.0f, 1.0f};
    F::GetVec3(effect, EL_CFG_SPOTLIGHT_LAMP_TINT, tint, lamp);
    if (ImGui::ColorEdit3("Tint##Spot", tint,
                          ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR))
    {
        // The HDR editor can drag below 0, which the field refuses (a WARN per
        // frame while dragging): clamp each component first.
        for (float &component : tint)
        {
            component = std::max(component, 0.0f);
        }
        F::SetVec3(effect, EL_CFG_SPOTLIGHT_LAMP_TINT, tint, lamp);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Reset##SpotTint"))
    {
        const float white[3] = {1.0f, 1.0f, 1.0f};
        F::SetVec3(effect, EL_CFG_SPOTLIGHT_LAMP_TINT, white, lamp);
    }

    ImGui::TextDisabled("Positions are app coords (0,0 = top-left).");
    ImGui::TextDisabled("Lamps do not follow the rect when it moves.");
}

// ---------------------------------------------------------------------------
// Lens flare
// ---------------------------------------------------------------------------

void DebugUI::buildLensFlareSection(el_effect_handle_t effect)
{
    if (!ImGui::CollapsingHeader("Lens Flare", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }

    bool en = F::GetBool(effect, EL_CFG_LENS_FLARE_ENABLE);
    if (ImGui::Checkbox("Enable##Lens", &en))
    {
        F::SetBool(effect, EL_CFG_LENS_FLARE_ENABLE, en);
    }
    if (!en)
        return;

    float pos = F::GetFloat(effect, EL_CFG_LENS_FLARE_PERIMETER_POSITION);
    if (ImGui::SliderFloat("Perimeter Pos##Lens", &pos, 0.0f, 1.0f, "%.3f"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_PERIMETER_POSITION, pos);
    }

    float offset = F::GetFloat(effect, EL_CFG_LENS_FLARE_PERIMETER_OFFSET);
    if (ImGui::SliderFloat("Perimeter Offset##Lens", &offset, -500.0f, 500.0f, "%.1f px"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_PERIMETER_OFFSET, offset);
    }

    float size = F::GetFloat(effect, EL_CFG_LENS_FLARE_SIZE);
    if (ImGui::SliderFloat("Size##Lens", &size, 0.1f, 5.0f, "%.2f"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_SIZE, size);
    }

    float color[4] = {0, 0, 0, 0};
    F::GetVec4(effect, EL_CFG_LENS_FLARE_COLOR, color);
    if (ImGui::ColorEdit4("Color##Lens", color,
                          ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_HDR |
                              ImGuiColorEditFlags_Float))
    {
        // Same as the spotlight tint: the field is non-negative, the HDR editor is not.
        for (float &component : color)
        {
            component = std::max(component, 0.0f);
        }
        F::SetVec4(effect, EL_CFG_LENS_FLARE_COLOR, color);
    }

    float intensity = F::GetFloat(effect, EL_CFG_LENS_FLARE_INTENSITY);
    if (ImGui::SliderFloat("Intensity##Lens", &intensity, 0.0f, 4.0f, "%.2f"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_INTENSITY, intensity);
    }

    float spread = F::GetFloat(effect, EL_CFG_LENS_FLARE_SPREAD);
    if (ImGui::SliderFloat("Spread##Lens", &spread, 0.0f, 3.0f, "%.2f"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_SPREAD, spread);
    }

    float ghostSpacing = F::GetFloat(effect, EL_CFG_LENS_FLARE_GHOST_SPACING);
    if (ImGui::SliderFloat("Ghost Spacing##Lens", &ghostSpacing, 0.1f, 4.0f, "%.2f"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_GHOST_SPACING, ghostSpacing);
    }

    float ghostSize = F::GetFloat(effect, EL_CFG_LENS_FLARE_GHOST_SIZE);
    if (ImGui::SliderFloat("Ghost Size##Lens", &ghostSize, 1.0f, 5.0f, "%.2f"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_GHOST_SIZE, ghostSize);
    }

    float ghostOffset = F::GetFloat(effect, EL_CFG_LENS_FLARE_GHOST_OFFSET);
    if (ImGui::SliderFloat("Ghost Offset##Lens", &ghostOffset, -4.0f, 3.0f, "%.2f"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_GHOST_OFFSET, ghostOffset);
    }

    float ghostColor[3] = {1.0f, 1.0f, 1.0f};
    F::GetVec3(effect, EL_CFG_LENS_FLARE_GHOST_COLOR, ghostColor);
    if (ImGui::ColorEdit3("Ghost Color##Lens", ghostColor))
    {
        F::SetVec3(effect, EL_CFG_LENS_FLARE_GHOST_COLOR, ghostColor);
    }

    float ghostTint = F::GetFloat(effect, EL_CFG_LENS_FLARE_GHOST_TINT);
    if (ImGui::SliderFloat("Ghost Tint##Lens", &ghostTint, 0.0f, 1.0f, "%.2f"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_GHOST_TINT, ghostTint);
    }

    float flareCenter[2] = {0.5f, 0.5f};
    F::GetVec2(effect, EL_CFG_LENS_FLARE_FLARE_CENTER, flareCenter);
    if (ImGui::SliderFloat2("Flare Center##Lens", flareCenter, 0.0f, 1.0f, "%.2f"))
    {
        F::SetVec2(effect, EL_CFG_LENS_FLARE_FLARE_CENTER, flareCenter);
    }

    float rayDensity = F::GetFloat(effect, EL_CFG_LENS_FLARE_RAY_DENSITY);
    if (ImGui::SliderFloat("Ray Density##Lens", &rayDensity, 0.0f, 1.0f, "%.2f"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_RAY_DENSITY, rayDensity);
    }

    float rotationRate = F::GetFloat(effect, EL_CFG_LENS_FLARE_ROTATION_RATE);
    if (ImGui::SliderFloat("Rotation Rate##Lens", &rotationRate, -2.0f, 2.0f, "%.3f rev/s"))
    {
        F::SetFloat(effect, EL_CFG_LENS_FLARE_ROTATION_RATE, rotationRate);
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

        el_animation_state_e state = EL_ANIM_STATE_STOPPED;
        el_animation_get_state(h, &state);
        ImGui::TextColored(AnimStateColor(state), "%-7s", AnimStateName(state));
        ImGui::SameLine();
        ImGui::Text("%s", entry.name.c_str());

        ImGui::SameLine();
        if (ImGui::SmallButton("Play"))
        {
            el_animation_play(h);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Pause"))
        {
            el_animation_pause(h);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop"))
        {
            el_animation_stop(h);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset"))
        {
            el_animation_reset(h, effect);
        }
        ImGui::SameLine();
        bool wantRemove = ImGui::SmallButton("Remove");

        // Per-animation params
        float speed = 1.0f;
        el_animation_get_speed(h, &speed);
        ImGui::SetNextItemWidth(160.0f);
        if (ImGui::SliderFloat("Speed", &speed, 0.0f, 4.0f, "%.2fx"))
        {
            el_animation_set_speed(h, speed);
        }

        el_playback_mode_e mode = EL_PLAYBACK_LOOP;
        el_animation_get_playback_mode(h, &mode);
        int modeIdx = (mode == EL_PLAYBACK_LOOP) ? 0 : 1;
        const char *modeItems[] = {"Loop", "One-shot"};
        ImGui::SetNextItemWidth(160.0f);
        if (ImGui::Combo("Mode", &modeIdx, modeItems, IM_ARRAYSIZE(modeItems)))
        {
            el_animation_set_playback_mode(h, modeIdx == 0 ? EL_PLAYBACK_LOOP : EL_PLAYBACK_ONE_SHOT);
        }

        el_end_action_e end = EL_END_ACTION_HOLD_CURRENT;
        el_animation_get_end_action(h, &end);
        int endIdx = static_cast<int>(end);
        const char *endItems[] = {"Hold current", "Hold end", "Hold start", "Restore"};
        ImGui::SetNextItemWidth(160.0f);
        if (ImGui::Combo("End action", &endIdx, endItems, IM_ARRAYSIZE(endItems)))
        {
            el_animation_set_end_action(h, static_cast<el_end_action_e>(endIdx));
        }

        float dur = 0.0f;
        el_animation_get_duration(h, &dur);
        ImGui::SetNextItemWidth(160.0f);
        if (dur > 0.0f)
        {
            float editable = dur;
            if (ImGui::SliderFloat("Duration", &editable, 0.05f, 10.0f, "%.2fs"))
            {
                el_animation_set_duration(h, editable);
            }
        }
        else
        {
            ImGui::BeginDisabled();
            float placeholder = 0.0f;
            ImGui::SliderFloat("Duration", &placeholder, 0.0f, 1.0f, "modulator-owned");
            ImGui::EndDisabled();
        }

        float elapsed = 0.0f;
        el_animation_get_elapsed(h, &elapsed);
        if (mode == EL_PLAYBACK_LOOP)
        {
            if (dur > 0.0f)
                ImGui::TextDisabled("t=%.2fs / cycle=%.2fs (looping)", elapsed, dur);
            else
                ImGui::TextDisabled("t=%.2fs (looping)", elapsed);
        }
        else
        {
            const char *status = (state == EL_ANIM_STATE_PLAYING) ? "running" : "stopped";
            ImGui::TextDisabled("t=%.2fs / dur=%.2fs (%s)", elapsed, dur, status);
        }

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
// Background
// ---------------------------------------------------------------------------

void DebugUI::buildBackgroundSection()
{
    if (!ImGui::CollapsingHeader("Background (debug)", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }

    ImGui::Checkbox("Show Checker##Bg", &mShowBackground);
    ImGui::TextDisabled("Toggle Neon > 'Opaque' to see blend vs occlude.");
    if (!mShowBackground)
        return;

    ImGui::SliderFloat("Checker Size##Bg", &mBgCheckerSize, 4.0f, 128.0f, "%.0f");
    ImGui::ColorEdit3("Color A##Bg", mBgColorA, ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit3("Color B##Bg", mBgColorB, ImGuiColorEditFlags_NoInputs);
}

// ---------------------------------------------------------------------------
// Border color picker
// ---------------------------------------------------------------------------

void DebugUI::scanColorPickerFiles()
{
    static const std::vector<std::string> exts = {
        ".png",
        ".jpg",
        ".jpeg",
        ".bmp",
        ".tga",
    };
    std::string prev;
    if (mColorPickerSelectedIdx >= 0 &&
        mColorPickerSelectedIdx < static_cast<int>(mColorPickerFiles.size()))
    {
        prev = mColorPickerFiles[mColorPickerSelectedIdx];
    }
    mColorPickerFiles.clear();

    std::error_code ec;
    for (auto &entry : std::filesystem::directory_iterator(RES_DIR, ec))
    {
        if (ec || !entry.is_regular_file())
        {
            continue;
        }
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c)
                       { return std::tolower(c); });
        if (std::find(exts.begin(), exts.end(), ext) == exts.end())
        {
            continue;
        }
        mColorPickerFiles.push_back(entry.path().filename().string());
    }
    std::sort(mColorPickerFiles.begin(), mColorPickerFiles.end());

    mColorPickerSelectedIdx = 0;
    if (!prev.empty())
    {
        auto it = std::find(mColorPickerFiles.begin(), mColorPickerFiles.end(), prev);
        if (it != mColorPickerFiles.end())
        {
            mColorPickerSelectedIdx = static_cast<int>(std::distance(mColorPickerFiles.begin(), it));
        }
    }
}

void DebugUI::uploadColorPickerTexture()
{
    if (!mColorPickerTex)
    {
        glGenTextures(1, &mColorPickerTex);
        glBindTexture(GL_TEXTURE_2D, mColorPickerTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    else
    {
        glBindTexture(GL_TEXTURE_2D, mColorPickerTex);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA,
                 mColorPicker.Width(), mColorPicker.Height(),
                 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 mColorPicker.Pixels().data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void DebugUI::buildColorPickerSection(el_effect_handle_t effect)
{
    if (!ImGui::CollapsingHeader("Border Color Picker", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }
    ImGui::TextDisabled("Pick an image from res/; sample its border into color stops.");

    if (mColorPickerFiles.empty())
    {
        scanColorPickerFiles();
    }

    ImGui::SetNextItemWidth(-160.0f);
    const char *current =
        (mColorPickerSelectedIdx >= 0 &&
         mColorPickerSelectedIdx < static_cast<int>(mColorPickerFiles.size()))
            ? mColorPickerFiles[mColorPickerSelectedIdx].c_str()
            : "(no images in res/)";
    if (ImGui::BeginCombo("##CPFile", current))
    {
        for (int i = 0; i < static_cast<int>(mColorPickerFiles.size()); ++i)
        {
            bool selected = (i == mColorPickerSelectedIdx);
            if (ImGui::Selectable(mColorPickerFiles[i].c_str(), selected))
            {
                mColorPickerSelectedIdx = i;
            }
            if (selected)
            {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh##CP"))
    {
        scanColorPickerFiles();
    }
    ImGui::SameLine();
    const bool canLoad = mColorPickerSelectedIdx >= 0 &&
                         mColorPickerSelectedIdx < static_cast<int>(mColorPickerFiles.size());
    ImGui::BeginDisabled(!canLoad);
    if (ImGui::Button("Load##CP") && canLoad)
    {
        std::string path = std::string(RES_DIR) + "/" + mColorPickerFiles[mColorPickerSelectedIdx];
        if (mColorPicker.Load(path))
        {
            uploadColorPickerTexture();
        }
    }
    ImGui::EndDisabled();

    if (!mColorPicker.HasImage())
    {
        ImGui::TextDisabled("(no image loaded)");
        return;
    }

    ImGui::Text("Loaded: %dx%d", mColorPicker.Width(), mColorPicker.Height());
    ImGui::Checkbox("Show as backdrop##CP", &mShowImageBackdrop);
    if (mColorPickerTex)
    {
        const float maxW = 200.0f;
        const float aspect = static_cast<float>(mColorPicker.Height()) /
                             static_cast<float>(mColorPicker.Width());
        const ImVec2 size(maxW, maxW * aspect);
        ImGui::Image(static_cast<ImTextureID>(static_cast<uintptr_t>(mColorPickerTex)), size);
    }

    ImGui::SliderInt("Stop Count##CP", &mColorPickerStopCount, 2, MAX_COLOR_STOPS);
    ImGui::TextDisabled("(higher = closer image match)");
    ImGui::SliderFloat("Contrast (gamma)##CP", &mColorPickerGamma, 0.5f, 4.0f, "%.2f");
    ImGui::SameLine();
    ImGui::TextDisabled("(1 = linear, >1 darkens shadows)");

    // Sample stops for preview + apply. Reads rect w/h/winding via capi so the
    // sampler and shader stay in agreement.
    const F::Geometry geo = F::GetGeometry(effect);
    const el_winding_e winding = static_cast<el_winding_e>(F::GetInt(effect, EL_CFG_NEON_RECT_GEOMETRY_WINDING));

    auto stops = mColorPicker.SampleBorder(mColorPickerStopCount, winding,
                                           static_cast<int>(geo.width),
                                           static_cast<int>(geo.height));

    if (std::abs(mColorPickerGamma - 1.0f) > 1e-3f)
    {
        for (auto &s : stops)
        {
            s.r = std::pow(std::clamp(s.r, 0.0f, 1.0f), mColorPickerGamma);
            s.g = std::pow(std::clamp(s.g, 0.0f, 1.0f), mColorPickerGamma);
            s.b = std::pow(std::clamp(s.b, 0.0f, 1.0f), mColorPickerGamma);
        }
    }

    if (!stops.empty())
    {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float stripW = ImGui::GetContentRegionAvail().x;
        const float stripH = 20.0f;
        const float cellW = stripW / static_cast<float>(stops.size());
        for (size_t i = 0; i < stops.size(); ++i)
        {
            ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4(stops[i].r, stops[i].g, stops[i].b, stops[i].a));
            dl->AddRectFilled(ImVec2(p.x + cellW * i, p.y),
                              ImVec2(p.x + cellW * (i + 1), p.y + stripH), col);
        }
        ImGui::Dummy(ImVec2(stripW, stripH));
    }

    // Auto-intensity: hold brightest stop near tone-map knee.
    float maxChan = 0.0f;
    for (const auto &s : stops)
    {
        maxChan = std::max({maxChan, s.r, s.g, s.b});
    }
    const float autoIntensity = maxChan > 1e-3f
                                    ? std::clamp(3.5f / (12.0f * maxChan), 0.05f, 1.0f)
                                    : 1.0f;

    ImGui::Checkbox("Auto-adjust intensity##CP", &mColorPickerAutoIntensity);
    if (mColorPickerAutoIntensity)
    {
        ImGui::SameLine();
        ImGui::TextDisabled("(-> %.2f)", autoIntensity);
    }

    if (ImGui::Button("Apply to Neon##CP") && !stops.empty())
    {
        // Apply picker stops: push count + values, kill hue rotation (fixed
        // stop-to-position mapping breaks under rotation), optionally
        // renormalise intensity.
        F::ResizeStops(effect, F::StopList::RECT, 0, static_cast<int32_t>(stops.size()));
        for (size_t i = 0; i < stops.size(); ++i)
        {
            F::Stop st;
            st.position = stops[i].position;
            st.rgba[0] = stops[i].r;
            st.rgba[1] = stops[i].g;
            st.rgba[2] = stops[i].b;
            st.rgba[3] = stops[i].a;
            F::SetStop(effect, F::StopList::RECT, 0, static_cast<int32_t>(i), st);
        }
        F::SetFloat(effect, EL_CFG_NEON_RECT_HUE_ROTATION_RATE, 0.0f);
        if (mColorPickerAutoIntensity)
        {
            F::SetFloat(effect, EL_CFG_NEON_RECT_INTENSITY, autoIntensity);
        }
    }
}
