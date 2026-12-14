#include "uniforms-check.h"

#include "harness.h"
#include "scenes.h"

#include "gl/shader-program.h"
#include "renderer/renderer-id.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        /// One name a program resolved.
        typedef struct Resolved
        {
            std::string program;
            std::string uniform;
            bool found;
        } Resolved;

        std::vector<Resolved> gResolved;

        void Observe(const char *program, const char *uniform, bool found, void *)
        {
            gResolved.push_back({program, uniform, found});
        }

        /// Uniforms a program declares in source but the DESKTOP driver removes
        /// as dead code, each with why. Kept to the one entry the driver
        /// proves: every other handle a renderer links is declared and read on
        /// the Apple driver this runs on, and a name added here is a name
        /// whose typo can no longer be seen. Format: "program:uniform".
        const char *const REMOVED_ON_DESKTOP[] = {
            // neon-field.frag culls by the side (uGlowSide) but never applies
            // the cut's softness, so the compiler drops it. NeonUniforms::
            // EdgeMask is one struct for every program that takes the mask,
            // so the composite's handle for it is null here and everywhere.
            "NeonRenderer.FieldComposite:uGlowSideSoftness",
            nullptr,
        };

        /// Programs the drive below must have built (names as the renderers
        /// give them).
        const char *const EXPECTED_PROGRAMS[] = {
            "SpotlightRenderer",
            "SpotlightRenderer.Blit",
            "NeonRenderer.Combine",
            "DebugRenderer.LUTDebug",
            "DebugRenderer.StopMarker",
            "DebugRenderer.Wireframe",
            "DebugRenderer.SharedBuffer",
            "DropletsRenderer",
            "LensFlareRenderer.Flare",
            "LensFlareRenderer.Blit",
            "NeonRenderer.Emission",
            "NeonRenderer.GlowCover",
            "NeonRenderer.GlowCoverFill",
            "NeonRenderer.Gather",
            "NeonRenderer.Shade",
            "NeonRenderer.Ring",
            "NeonRenderer.Field",
            "NeonRenderer.FieldComposite",
            "NeonRenderer.RingFieldComposite",
            "NeonRenderer.Fill",
            "NeonRenderer.Blit",
            nullptr,
        };

        bool IsListedRemoved(const std::string &program, const std::string &uniform)
        {
            const std::string key = program + ":" + uniform;
            for (const char *const *entry = REMOVED_ON_DESKTOP; *entry != nullptr; ++entry)
            {
                if (key == *entry)
                {
                    return true;
                }
            }
            return false;
        }

        int gFailures = 0;

        void Expect(bool condition, const char *what)
        {
            if (!condition)
            {
                std::fprintf(stderr, "FAIL: %s\n", what);
                ++gFailures;
            }
        }

        const char *const TEST_VERT = R"(#version 330 core
layout(location = 0) in vec2 aPos;
void main() { gl_Position = vec4(aPos, 0.0, 1.0); })";

        // Every uniform feeds the output, or the compiler removes it.
        const char *const TEST_FRAG = R"(#version 330 core
uniform float uF;
uniform int uI;
uniform vec2 uV2;
uniform vec3 uV3;
uniform vec4 uV4;
uniform mat4 uM4;
uniform vec4 uArr[2];
out vec4 oColor;
void main()
{
    vec4 v = uM4 * vec4(uF + float(uI) + uV2.x + uV3.x, uV4.x, uArr[0].x, uArr[1].x);
    oColor = v + uV4;
})";

        float ReadFloat(GLuint program, GLint location)
        {
            float value = 0.0f;
            glGetUniformfv(program, location, &value);
            return value;
        }

        /// The handle half: runs against a program of the tool's own.
        void CheckHandles(bool verbose)
        {
            gResolved.clear();
            ShaderProgram program(TEST_VERT, TEST_FRAG, "UniformsCheck.Probe");
            Expect(program.IsValid(), "the probe program links");
            if (!program.IsValid())
            {
                return;
            }
            program.Use();

            Uniform<float> f = program.Resolve<float>("uF");
            Uniform<int> i = program.Resolve<int>("uI");
            Uniform<glm::vec2> v2 = program.Resolve<glm::vec2>("uV2");
            Uniform<glm::vec3> v3 = program.Resolve<glm::vec3>("uV3");
            Uniform<glm::vec4> v4 = program.Resolve<glm::vec4>("uV4");
            Uniform<glm::mat4> m4 = program.Resolve<glm::mat4>("uM4");
            UniformArray<glm::vec4> arr = program.ResolveArray<glm::vec4>("uArr", 2);
            Uniform<float> typo = program.Resolve<float>("uFTypo");

            Expect(!f.IsNull() && !i.IsNull() && !v2.IsNull() && !v3.IsNull() && !v4.IsNull() && !m4.IsNull() && !arr.IsNull(),
                   "every declared uniform resolves");
            Expect(typo.IsNull(), "a misspelt name resolves null");

            bool typoReported = false;
            bool declaredReported = false;
            for (const Resolved &r : gResolved)
            {
                typoReported = typoReported || (r.uniform == "uFTypo" && !r.found);
                declaredReported = declaredReported || (r.uniform == "uF" && r.found);
            }
            // The observer is installed by UniformsCheck before this runs.
            Expect(typoReported, "the observer is told a misspelt name was not found");
            Expect(declaredReported, "the observer is told a declared name was found");

            // Upload, then the cache: a value changed behind the handle's back
            // stays changed while the handle is given the same value, and is
            // replaced when it is given a new one.
            f.Set(2.5f);
            Expect(ReadFloat(program.GetId(), f.GetLocation()) == 2.5f, "a float handle uploads");
            glUniform1f(f.GetLocation(), 9.0f);
            f.Set(2.5f);
            Expect(ReadFloat(program.GetId(), f.GetLocation()) == 9.0f, "an unchanged value is not uploaded again");
            f.Set(3.0f);
            Expect(ReadFloat(program.GetId(), f.GetLocation()) == 3.0f, "a changed value is uploaded");

            i.Set(7);
            GLint readInt = 0;
            glGetUniformiv(program.GetId(), i.GetLocation(), &readInt);
            Expect(readInt == 7, "an int handle uploads");

            v2.Set(glm::vec2(1.0f, 2.0f));
            float two[2] = {0, 0};
            glGetUniformfv(program.GetId(), v2.GetLocation(), two);
            Expect(two[0] == 1.0f && two[1] == 2.0f, "a vec2 handle uploads");

            v3.Set(glm::vec3(1.0f, 2.0f, 3.0f));
            float three[3] = {0, 0, 0};
            glGetUniformfv(program.GetId(), v3.GetLocation(), three);
            Expect(three[0] == 1.0f && three[2] == 3.0f, "a vec3 handle uploads");

            v4.Set(glm::vec4(1.0f, 2.0f, 3.0f, 4.0f));
            float four[4] = {0, 0, 0, 0};
            glGetUniformfv(program.GetId(), v4.GetLocation(), four);
            Expect(four[1] == 2.0f && four[3] == 4.0f, "a vec4 handle uploads");

            glm::mat4 m(1.0f);
            m[3][0] = 5.0f;
            m4.Set(m);
            float sixteen[16] = {};
            glGetUniformfv(program.GetId(), m4.GetLocation(), sixteen);
            Expect(sixteen[12] == 5.0f && sixteen[0] == 1.0f, "a mat4 handle uploads");

            // The null handle writes nothing: no GL error and no effect on the
            // location a real handle shares nothing with.
            while (glGetError() != GL_NO_ERROR)
            {
            }
            typo.Set(1.0f);
            Expect(glGetError() == GL_NO_ERROR, "a null handle raises no GL error");
            Expect(ReadFloat(program.GetId(), f.GetLocation()) == 3.0f, "a null handle changes no uniform");

            // Arrays: one call fills both elements, the cache skips a repeat,
            // and a change uploads.
            const glm::vec4 elements[2] = {glm::vec4(1, 2, 3, 4), glm::vec4(5, 6, 7, 8)};
            arr.Set(elements, 2);
            const GLint elementOne = glGetUniformLocation(program.GetId(), "uArr[1]");
            float read[4] = {};
            glGetUniformfv(program.GetId(), elementOne, read);
            Expect(read[0] == 5.0f && read[3] == 8.0f, "an array handle uploads every element");
            glUniform4f(elementOne, 0, 0, 0, 0);
            arr.Set(elements, 2);
            glGetUniformfv(program.GetId(), elementOne, read);
            Expect(read[0] == 0.0f, "an unchanged array is not uploaded again");
            const glm::vec4 changed[2] = {glm::vec4(1, 2, 3, 4), glm::vec4(9, 6, 7, 8)};
            arr.Set(changed, 2);
            glGetUniformfv(program.GetId(), elementOne, read);
            Expect(read[0] == 9.0f, "a changed array is uploaded");

            program.Unuse();
            if (verbose)
            {
                std::printf("handles: %d failure(s) so far\n", gFailures);
            }
        }

        Config AllLayersConfig(float neonScale)
        {
            Config c = BaseConfig();
            c.neon.resolutionScale = neonScale;
            NeonRectConfig &rect = c.neon.rects[0];
            rect.colorStops = {Stop(0.0f, 0.2f, 0.9f, 1.0f), Stop(0.5f, 1.0f, 0.3f, 0.9f)};
            rect.hueRotationRate = 0.5f;
            rect.opaqueMode = OpaqueMode::INSIDE;
            Arc arc;
            arc.length = 0.5f;
            arc.id = 1;
            rect.arcs = {arc};
            SegmentBoost segment;
            segment.position = 0.2f;
            segment.length = 0.05f;
            segment.boost = 2.0f;
            segment.id = 1;
            rect.segmentBoosts = {segment};
            NeonRectConfig second = rect;
            second.geometry.position = glm::vec2(500.0f, 260.0f);
            c.neon.rects.push_back(second);
            c.droplets.enable = true;
            c.lensFlare.enable = true;
            c.lensFlare.resolutionScale = 0.5f;
            c.spotlight.enable = true;
            c.spotlight.resolutionScale = 0.5f;
            SpotLight lamp;
            lamp.position = glm::vec2(640.0f, 40.0f);
            c.spotlight.lamps = {lamp};
            c.debug.showGradientLUT = true;
            c.debug.showColorStops = true;
            c.debug.showWireframe = true;
            c.debug.showSharedBuffer = true;
            return c;
        }

        void DriveFrames(EdgeLightingEffect &effect, const Config &config, int frames)
        {
            effect.SetConfig(config);
            for (int frame = 0; frame < frames; ++frame)
            {
                effect.Update(1.0f / 60.0f);
                RenderOnce(effect, FRAME_WIDTH, FRAME_HEIGHT);
            }
        }

        void CheckPrograms(bool verbose)
        {
            gResolved.clear();
            {
                EdgeLightingEffect effect;
                effect.Initialize();
                for (const RendererId id : EdgeLightingEffect::GetDefaultLayerOrder())
                {
                    if (!effect.AddRenderer(id))
                    {
                        std::fprintf(stderr, "neon-scale-check: a renderer failed to initialise\n");
                        ++gFailures;
                    }
                }
                DriveFrames(effect, AllLayersConfig(0.5f), 6);
                // Scale 1.0 and a fill over the whole viewport: the paths the
                // reduced configuration does not take.
                Config full = AllLayersConfig(1.0f);
                full.neon.rects[0].opaqueMode = OpaqueMode::ALL;
                DriveFrames(effect, full, 6);
                full.neon.rects[0].opaqueMode = OpaqueMode::BOTH;
                full.lensFlare.resolutionScale = 1.0f;
                full.spotlight.resolutionScale = 1.0f;
                DriveFrames(effect, full, 4);
            }

            std::map<std::string, std::set<std::string>> missing;
            std::set<std::string> programs;
            std::set<std::string> total;
            for (const Resolved &r : gResolved)
            {
                programs.insert(r.program);
                total.insert(r.program + ":" + r.uniform);
                if (!r.found && !IsListedRemoved(r.program, r.uniform))
                {
                    missing[r.program].insert(r.uniform);
                }
            }
            for (const auto &entry : missing)
            {
                for (const std::string &name : entry.second)
                {
                    std::fprintf(stderr, "FAIL: %s declares handle '%s' which this driver does not have\n",
                                 entry.first.c_str(), name.c_str());
                    ++gFailures;
                }
            }
            for (const char *const *expected = EXPECTED_PROGRAMS; *expected != nullptr; ++expected)
            {
                if (programs.count(*expected) == 0)
                {
                    std::fprintf(stderr, "FAIL: program '%s' resolved no handles (never built, or not migrated)\n", *expected);
                    ++gFailures;
                }
            }
            if (verbose)
            {
                for (const std::string &name : programs)
                {
                    std::printf("program %s\n", name.c_str());
                }
            }
            std::printf("uniforms: %zu programs, %zu distinct handles resolved\n", programs.size(), total.size());
        }
    }

    int UniformsCheck(int argc, char **argv)
    {
        bool verbose = false;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--verbose") == 0)
            {
                verbose = true;
            }
        }

        GLSession session;
        ShaderProgram::SetResolveObserver(&Observe, nullptr);
        CheckHandles(verbose);
        CheckPrograms(verbose);
        ShaderProgram::SetResolveObserver(nullptr, nullptr);

        if (gFailures != 0)
        {
            std::printf("uniforms: FAIL (%d)\n", gFailures);
            return 1;
        }
        std::printf("uniforms: ok\n");
        return 0;
    }
}
