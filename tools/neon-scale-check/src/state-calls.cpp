#include "state-calls.h"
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

        void Report(const char *scene, bool hue, bool allLayers)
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
        }
    }

    int StateCallsCheck(int, char **)
    {
        GLSession gl;
        std::printf("GL fixed-function state calls in one frame (scale 0.5, after 6 warm-up frames)\n");
        Report("neon", false, false);
        Report("neon", true, false);
        Report("all-layers", false, true);
        Report("all-layers", true, true);
        return 0;
    }
}
