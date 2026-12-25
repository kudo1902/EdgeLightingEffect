#include "modes.h"
#include "harness.h"
#include "host-common.h"
#include "core/edge-lighting.h"
#include "gl/gl-header.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

// Counts the fixed-function state calls (and the queries that read state) one
// frame makes, by wrapping the glad function pointers - the way
// tools/common's PassRecorder wraps glad_glDrawArrays, and for the same reason:
// no library hook. It builds against any tree, so the same command gives the
// "before" numbers on the parent and the "after" numbers here.

namespace NeonScaleCheck
{
    using namespace EdgeLighting;
    using namespace HostCommon;

    namespace
    {
        std::map<std::string, long> gCounts;

#define COUNTED_CALLS(X)                                                                                              \
    X(glEnable, (GLenum a), (a), a)                                                                                   \
    X(glDisable, (GLenum a), (a), a)                                                                                  \
    X(glBlendFunc, (GLenum a, GLenum b), (a, b), a)                                                                   \
    X(glBlendFuncSeparate, (GLenum a, GLenum b, GLenum c, GLenum d), (a, b, c, d), a)                                 \
    X(glBlendEquation, (GLenum a), (a), a)                                                                            \
    X(glBlendEquationSeparate, (GLenum a, GLenum b), (a, b), a)                                                       \
    X(glColorMask, (GLboolean a, GLboolean b, GLboolean c, GLboolean d), (a, b, c, d), a)                             \
    X(glDepthMask, (GLboolean a), (a), a)                                                                             \
    X(glCullFace, (GLenum a), (a), a)                                                                                 \
    X(glFrontFace, (GLenum a), (a), a)                                                                                \
    X(glScissor, (GLint a, GLint b, GLsizei c, GLsizei d), (a, b, c, d), a)

#define COUNTED_QUERIES(X)                                                                                            \
    X(glIsEnabled, GLboolean, (GLenum a), (a))                                                                        \
    X(glGetIntegerv, void, (GLenum a, GLint *b), (a, b))                                                              \
    X(glGetBooleanv, void, (GLenum a, GLboolean *b), (a, b))                                                          \
    X(glGetFloatv, void, (GLenum a, GLfloat *b), (a, b))

#define DECLARE_REAL(name, params, args, first) decltype(glad_##name) gReal_##name = nullptr;
        COUNTED_CALLS(DECLARE_REAL)
#undef DECLARE_REAL
#define DECLARE_REAL_Q(name, ret, params, args) decltype(glad_##name) gReal_##name = nullptr;
        COUNTED_QUERIES(DECLARE_REAL_Q)
#undef DECLARE_REAL_Q

#define DEFINE_THUNK(name, params, args, first)                                                                       \
    void APIENTRY thunk_##name params                                                                                 \
    {                                                                                                                 \
        ++gCounts[#name];                                                                                             \
        gReal_##name args;                                                                                            \
    }
        COUNTED_CALLS(DEFINE_THUNK)
#undef DEFINE_THUNK
#define DEFINE_THUNK_Q(name, ret, params, args)                                                                       \
    ret APIENTRY thunk_##name params                                                                                  \
    {                                                                                                                 \
        ++gCounts[#name];                                                                                             \
        return gReal_##name args;                                                                                     \
    }
        COUNTED_QUERIES(DEFINE_THUNK_Q)
#undef DEFINE_THUNK_Q

        void Install()
        {
#define INSTALL(name, params, args, first)                                                                            \
    gReal_##name = glad_##name;                                                                                       \
    glad_##name = &thunk_##name;
            COUNTED_CALLS(INSTALL)
#undef INSTALL
#define INSTALL_Q(name, ret, params, args)                                                                            \
    gReal_##name = glad_##name;                                                                                       \
    glad_##name = &thunk_##name;
            COUNTED_QUERIES(INSTALL_Q)
#undef INSTALL_Q
        }

        void Uninstall()
        {
#define UNINSTALL(name, params, args, first) glad_##name = gReal_##name;
            COUNTED_CALLS(UNINSTALL)
#undef UNINSTALL
#define UNINSTALL_Q(name, ret, params, args) glad_##name = gReal_##name;
            COUNTED_QUERIES(UNINSTALL_Q)
#undef UNINSTALL_Q
        }

        Config MakeConfig(bool allLayers, bool hue)
        {
            Config c;
            c.neon.enable = true;
            c.neon.resolutionScale = 0.5f;
            c.neon.rects[0].hueRotationRate = hue ? 0.5f : 0.0f;
            if (allLayers)
            {
                c.droplets.enable = true;
                c.lensFlare.enable = true;
                c.lensFlare.resolutionScale = 0.5f;
                c.spotlight.enable = true;
                SpotLight lamp;
                lamp.position = glm::vec2(640.0f, 60.0f);
                c.spotlight.lamps = {lamp};
                c.spotlight.resolutionScale = 0.5f;
            }
            return c;
        }

        // Ceilings on the fixed-function state calls of one settled frame, as measured
        // on 2026-12-20 (Apple M2 Pro). A frame draws through GLState, which issues
        // only the calls for fields that differ, so these are the unavoidable state
        // TRANSITIONS: blend off for the offscreen passes and on for the composites
        // (the effect's host-state restore included), and on a hue frame the
        // scissor pair around the offscreen redraw. They are not 0: the "2 -> 0 for
        // the neon alone" this mode used to print was measured with the neon layer
        // switched off (NeonConfig::enable defaults to false), so it drew nothing.
        // Raising a ceiling needs a reason written beside it: a draw that sets its
        // state with a raw call instead of a PipelineState is what this catches.
        // The queries are the host-state capture's, 16 a frame.
        constexpr long NEON_STILL_CEILING = 4;
        constexpr long NEON_HUE_CEILING = 8;
        constexpr long ALL_LAYERS_STILL_CEILING = 10;
        constexpr long ALL_LAYERS_HUE_CEILING = 14;
        constexpr long QUERIES_CEILING = 16;

        // Returns false when the frame broke its limit.
        bool Report(const char *scene, bool hue, bool allLayers)
        {
            std::unique_ptr<EdgeLightingEffect> effect = std::make_unique<EdgeLightingEffect>();
            effect->Initialize();
            for (const RendererId id : EdgeLightingEffect::GetDefaultLayerOrder())
            {
                if (!allLayers && id != ToId(RendererLayer::NEON))
                {
                    continue;
                }
                if (id == ToId(RendererLayer::DEBUG))
                {
                    continue;
                }
                effect->AddRenderer(id);
            }
            effect->SetConfig(MakeConfig(allLayers, hue));
            HostTarget target;
            // Warm up: first-frame builds, bakes and settles.
            for (int i = 0; i < 6; ++i)
            {
                effect->Update(STEP);
                effect->Render(target.GetId(), glm::ivec2(0), glm::ivec2(FRAME_WIDTH, FRAME_HEIGHT));
            }
            gCounts.clear();
            Install();
            effect->Update(STEP);
            effect->Render(target.GetId(), glm::ivec2(0), glm::ivec2(FRAME_WIDTH, FRAME_HEIGHT));
            Uninstall();
            long state = 0;
            long queries = 0;
            std::string line;
            for (const auto &entry : gCounts)
            {
                const bool isQuery = entry.first == "glIsEnabled" || entry.first.rfind("glGet", 0) == 0;
                (isQuery ? queries : state) += entry.second;
                line += " " + entry.first + "=" + std::to_string(entry.second);
            }
            std::printf("  %-12s %-6s state-calls %3ld  queries %3ld  |%s\n", scene, hue ? "hue" : "still", state,
                        queries, line.c_str());
            const long stateLimit = allLayers ? (hue ? ALL_LAYERS_HUE_CEILING : ALL_LAYERS_STILL_CEILING)
                                              : (hue ? NEON_HUE_CEILING : NEON_STILL_CEILING);
            bool ok = true;
            if (state > stateLimit)
            {
                std::printf("  FAIL %s %s: %ld state calls, limit %ld\n", scene, hue ? "hue" : "still", state,
                            stateLimit);
                ok = false;
            }
            if (queries > QUERIES_CEILING)
            {
                std::printf("  FAIL %s %s: %ld state queries, limit %ld\n", scene, hue ? "hue" : "still", queries,
                            QUERIES_CEILING);
                ok = false;
            }
            return ok;
        }
    }

    /// `neon-scale-check state-calls`: how many fixed-function state calls
    /// (and state queries) one still frame and one hue frame make, per scene.
    /// Informational; always returns 0.
    int StateCallsCheck(int, char **)
    {
        GLSession gl;
        std::printf("GL fixed-function state calls in one frame (scale 0.5, after 6 warm-up frames)\n");
        bool ok = true;
        ok = Report("neon", false, false) && ok;
        ok = Report("neon", true, false) && ok;
        ok = Report("all-layers", false, true) && ok;
        ok = Report("all-layers", true, true) && ok;
        std::printf("%s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }

    // ===== render-passes ======================================================
    // How many times a frame changes its bound target, and whether the emission
    // stage stays on ONE target (C2a): glBindFramebuffer and glDrawArrays are
    // wrapped the way the state calls above are, and the draws of the emission
    // program are checked for a bind between them.

    namespace
    {
        struct PassLog
        {
            long binds = 0;           ///< glBindFramebuffer calls.
            long switches = 0;        ///< Binds that name a different target than the one bound before.
            long draws = 0;
            long emissionDraws = 0;
            long bindsInEmission = 0; ///< Binds between the first and the last emission draw.
            long firstEmissionBinds = -1;
            long lastEmissionBinds = -1;
            GLuint bound = 0;
        };
        PassLog gPass;
        decltype(glad_glBindFramebuffer) gRealBind = nullptr;
        decltype(glad_glDrawArrays) gRealDraw = nullptr;

        void APIENTRY ThunkBind(GLenum target, GLuint fbo)
        {
            ++gPass.binds;
            if (fbo != gPass.bound)
            {
                ++gPass.switches;
                gPass.bound = fbo;
            }
            gRealBind(target, fbo);
        }

        void APIENTRY ThunkDraw(GLenum mode, GLint first, GLsizei count)
        {
            ++gPass.draws;
            GLint program = 0;
            glGetIntegerv(GL_CURRENT_PROGRAM, &program);
            // The emission program: declares uArcLUT and uNumSamples and none of the
            // gather's or shading's inputs (so it is found in a tree without the
            // atlas too, where it has no uSliceRow).
            auto has = [program](const char *name) { return glGetUniformLocation(GLuint(program), name) >= 0; };
            if (has("uArcLUT") && has("uNumSamples") && !has("uEmission") && !has("uGather") && !has("uHaloWidth"))
            {
                ++gPass.emissionDraws;
                if (gPass.firstEmissionBinds < 0)
                {
                    gPass.firstEmissionBinds = gPass.binds;
                }
                gPass.lastEmissionBinds = gPass.binds;
            }
            gRealDraw(mode, first, count);
        }

        Config RectsConfig(int rects, bool hue)
        {
            Config c;
            c.neon.enable = true;
            c.neon.resolutionScale = 0.5f;
            c.neon.rects.assign(size_t(rects), NeonRectConfig());
            c.shapes.assign(size_t(rects), Shape());
            for (int i = 0; i < rects; ++i)
            {
                NeonRectConfig &r = c.neon.rects[size_t(i)];
                r.hueRotationRate = hue ? 0.5f : 0.0f;
                c.shapes[size_t(i)].geometry.position = glm::vec2(60.0f + 40.0f * float(i), 60.0f + 30.0f * float(i));
                c.shapes[size_t(i)].geometry.width = 700.0f;
                c.shapes[size_t(i)].geometry.height = 400.0f;
            }
            return c;
        }
    }

    /// `neon-scale-check render-passes`: the target binds, target switches
    /// and draws of one frame at 1, 2 and 4 rects, still and hue, and a
    /// failure if any framebuffer bind falls between two draws of the emission
    /// program (the emission stage is one render pass for every rect, C2a).
    int RenderPassesReport(int, char **)
    {
        GLSession gl;
        std::printf("render passes in one frame (scale 0.5, after 6 warm-up frames)\n");
        std::printf("  rects motion  binds switches draws | emission draws, binds between them\n");
        bool ok = true;
        for (const int rects : {1, 2, 4, 16})
        {
            // A build from before the cap of 16 draws no more than its own.
            if (rects > MAX_NEON_RECTS)
            {
                continue;
            }
            for (const bool hue : {false, true})
            {
                std::unique_ptr<EdgeLightingEffect> effect = std::make_unique<EdgeLightingEffect>();
                effect->Initialize();
                effect->AddRenderer(ToId(RendererLayer::NEON));
                effect->SetConfig(RectsConfig(rects, hue));
                HostTarget target;
                for (int i = 0; i < 6; ++i)
                {
                    effect->Update(STEP);
                    effect->Render(target.GetId(), glm::ivec2(0), glm::ivec2(FRAME_WIDTH, FRAME_HEIGHT));
                }
                gPass = PassLog();
                gRealBind = glad_glBindFramebuffer;
                gRealDraw = glad_glDrawArrays;
                glad_glBindFramebuffer = &ThunkBind;
                glad_glDrawArrays = &ThunkDraw;
                effect->Update(STEP);
                effect->Render(target.GetId(), glm::ivec2(0), glm::ivec2(FRAME_WIDTH, FRAME_HEIGHT));
                glad_glBindFramebuffer = gRealBind;
                glad_glDrawArrays = gRealDraw;
                const long between =
                    gPass.emissionDraws > 1 ? gPass.lastEmissionBinds - gPass.firstEmissionBinds : 0;
                std::printf("  %5d %-6s %5ld %8ld %5ld | %ld, %ld\n", rects, hue ? "hue" : "still", gPass.binds,
                            gPass.switches, gPass.draws, gPass.emissionDraws, between);
                // Informational on the counts; a bind between two emission
                // draws is a render pass per rect, which C2a removed.
                if (between != 0)
                {
                    std::printf("  FAIL: the emission draws are not one render pass\n");
                    ok = false;
                }
            }
        }
        std::printf("%s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
}
