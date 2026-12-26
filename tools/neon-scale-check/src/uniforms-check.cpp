#include "modes.h"
#include "config-shapes.h"

#include "harness.h"
#include "scenes.h"

#include "gl/shader-program.h"
#include "renderer/renderer-id.h"
#include "renderer/neon/neon-batch-block.h"
#include "renderer/neon/neon-rect-block.h"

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
            GLuint programId;
            GLenum handleType;
            bool found;
        } Resolved;

        std::vector<Resolved> gResolved;

        void Observe(const char *program, GLuint programId, const char *uniform, GLenum handleType, bool found, void *)
        {
            gResolved.push_back({program, uniform, programId, handleType, found});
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

        /// Active uniforms a program declares and deliberately never sets, each
        /// with why. Format: "program:uniform".
        const char *const UNSET_BY_DESIGN[] = {
            // neon.frag's dither subtracts the viewport origin, but this
            // program draws the offscreen reduced buffer (undithered, origin
            // 0), so the default 0 is right. Only the ring program, which
            // draws the caller's target, resolves and sets it.
            "NeonRenderer.Shade:uViewportOrigin",
            nullptr,
        };

        bool IsListedUnset(const std::string &program, const std::string &uniform)
        {
            const std::string key = program + ":" + uniform;
            for (const char *const *entry = UNSET_BY_DESIGN; *entry != nullptr; ++entry)
            {
                if (key == *entry)
                {
                    return true;
                }
            }
            return false;
        }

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
            "NeonRenderer.Resolve",
            "NeonRenderer.BatchBlit",
            "NeonRenderer.BatchRing",
            "NeonRenderer.BatchRingField",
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
out vec4 oColor;
void main()
{
    vec4 v = uM4 * vec4(uF + float(uI) + uV2.x + uV3.x, uV4.x, 0.0, 0.0);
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
            Uniform<float> typo = program.Resolve<float>("uFTypo");

            Expect(!f.IsNull() && !i.IsNull() && !v2.IsNull() && !v3.IsNull() && !v4.IsNull() && !m4.IsNull(),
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

            program.Unuse();
            if (verbose)
            {
                std::printf("handles: %d failure(s) so far\n", gFailures);
            }
        }

        /// True when a handle declared as @p handleType may be bound to an
        /// active uniform of GL type @p active: exact, except that an int
        /// handle also serves samplers and bools (the shader's integer-valued
        /// inputs all upload through glUniform1i).
        bool TypesAgree(GLenum handleType, GLenum active)
        {
            if (handleType == active)
            {
                return true;
            }
            if (handleType != GL_INT)
            {
                return false;
            }
            return active == GL_BOOL || active == GL_SAMPLER_2D || active == GL_SAMPLER_2D_ARRAY ||
                   active == GL_SAMPLER_CUBE || active == GL_SAMPLER_3D;
        }

        /// The batch block's layout as the DRIVER has it against
        /// NeonBatchBlockData, as CheckRectBlockLayout does for the rect's.
        /// Returns how many programs declared the block.
        size_t CheckBatchBlockLayout(const std::set<GLuint> &ids, bool verbose)
        {
            static const char *const MEMBERS[] = {"centerHalf", "shape",    "cut",       "fillCut", "uvMap",
                                                  "bandOuter",  "bandHole", "ringOuter", "ringHole"};
            size_t programs = 0;
            for (const GLuint id : ids)
            {
                if (glIsProgram(id) == GL_FALSE)
                {
                    continue;
                }
                const GLuint block = glGetUniformBlockIndex(id, "BatchBlock");
                if (block == GL_INVALID_INDEX)
                {
                    continue;
                }
                ++programs;
                GLint size = 0;
                glGetActiveUniformBlockiv(id, block, GL_UNIFORM_BLOCK_DATA_SIZE, &size);
                if (size != static_cast<GLint>(sizeof(EdgeLighting::NeonBatchBlockData)))
                {
                    std::fprintf(stderr, "FAIL: program %u: BatchBlock is %d bytes in the driver, %zu in NeonBatchBlockData\n",
                                 id, static_cast<int>(size), sizeof(EdgeLighting::NeonBatchBlockData));
                    ++gFailures;
                }
                size_t checked = 0;
                for (int rect = 0; rect < 2; ++rect)
                {
                    for (size_t m = 0; m < sizeof(MEMBERS) / sizeof(MEMBERS[0]); ++m)
                    {
                        const std::string full = "uBatch[" + std::to_string(rect) + "]." + MEMBERS[m];
                        const char *names[1] = {full.c_str()};
                        GLuint index = GL_INVALID_INDEX;
                        glGetUniformIndices(id, 1, names, &index);
                        if (index == GL_INVALID_INDEX)
                        {
                            continue;
                        }
                        GLint offset = -1;
                        glGetActiveUniformsiv(id, 1, &index, GL_UNIFORM_OFFSET, &offset);
                        ++checked;
                        const size_t expected = offsetof(EdgeLighting::NeonBatchBlockData, rects) +
                                                size_t(rect) * sizeof(EdgeLighting::NeonBatchRect) +
                                                m * sizeof(glm::vec4);
                        if (offset != static_cast<GLint>(expected))
                        {
                            std::fprintf(stderr, "FAIL: program %u: %s is at byte %d in the driver, %zu in C++\n", id,
                                         full.c_str(), static_cast<int>(offset), expected);
                            ++gFailures;
                        }
                    }
                }
                if (checked == 0)
                {
                    std::fprintf(stderr, "FAIL: program %u declares BatchBlock but no member is active\n", id);
                    ++gFailures;
                }
                if (verbose)
                {
                    std::printf("BatchBlock: program %u, %d bytes, %zu active member(s) checked\n", id,
                                static_cast<int>(size), checked);
                }
            }
            return programs;
        }

        /// The rect block's layout as the DRIVER has it against the C++ struct
        /// that fills it: a std140 struct that disagrees with its GLSL twin is
        /// silent garbage. For every live program that declares RectBlock, the
        /// block's data size and the offset of every member the compiler kept
        /// (a member nothing reads is not active and reports no offset) must
        /// equal NeonRectData's. Returns how many programs declared the block.
        size_t CheckRectBlockLayout(const std::set<GLuint> &ids, bool verbose)
        {
            size_t programs = 0;
            for (const GLuint id : ids)
            {
                if (glIsProgram(id) == GL_FALSE)
                {
                    continue;
                }
                const GLuint block = glGetUniformBlockIndex(id, "RectBlock");
                if (block == GL_INVALID_INDEX)
                {
                    continue;
                }
                ++programs;
                GLint size = 0;
                glGetActiveUniformBlockiv(id, block, GL_UNIFORM_BLOCK_DATA_SIZE, &size);
                if (size != static_cast<GLint>(sizeof(NeonRectBlockData)))
                {
                    std::fprintf(stderr, "FAIL: program %u: RectBlock is %d bytes in the driver, %zu in NeonRectBlockData\n",
                                 id, static_cast<int>(size), sizeof(NeonRectBlockData));
                    ++gFailures;
                }
                size_t checked = 0;
#define EL_CHECK_RECT_MEMBER(member, expected)                                                                 \
    {                                                                                                          \
        const std::string full = std::string("uRects[0].") + #member;                                          \
        const char *names[1] = {full.c_str()};                                                                 \
        GLuint index = GL_INVALID_INDEX;                                                                       \
        glGetUniformIndices(id, 1, names, &index);                                                             \
        if (index != GL_INVALID_INDEX)                                                                         \
        {                                                                                                      \
            GLint offset = -1;                                                                                 \
            glGetActiveUniformsiv(id, 1, &index, GL_UNIFORM_OFFSET, &offset);                                  \
            ++checked;                                                                                         \
            if (offset != static_cast<GLint>(offsetof(NeonRectData, member)))                                  \
            {                                                                                                  \
                std::fprintf(stderr, "FAIL: program %u: RectBlock member %s is at byte %d in the driver, %zu in NeonRectData\n", \
                             id, #member, static_cast<int>(offset), offsetof(NeonRectData, member));           \
                ++gFailures;                                                                                   \
            }                                                                                                  \
        }                                                                                                      \
    }
                NEON_RECT_BLOCK_MEMBERS(EL_CHECK_RECT_MEMBER)
#undef EL_CHECK_RECT_MEMBER
                // The shading programs read most members; a layout check that
                // found almost none would pass vacuously.
                if (checked == 0)
                {
                    std::fprintf(stderr, "FAIL: program %u declares RectBlock but no member is active\n", id);
                    ++gFailures;
                }
                if (verbose)
                {
                    std::printf("RectBlock: program %u, %d bytes, %zu active member(s) checked\n", id,
                                static_cast<int>(size), checked);
                }
            }
            return programs;
        }

        /// The other half of the check, which names alone cannot make: walk
        /// each live program's ACTIVE uniforms and compare them to the handles
        /// resolved on it. Fails on a handle whose C++ type is not the
        /// uniform's GL type (a wrong-typed upload is a GL error nothing else
        /// reports) and on an active uniform no handle resolved (a shader
        /// input nothing sets). Must run while the programs are alive.
        void WalkActiveUniforms(bool verbose)
        {
            std::set<GLuint> ids;
            for (const Resolved &r : gResolved)
            {
                if (r.programId != 0)
                {
                    ids.insert(r.programId);
                }
            }
            size_t walked = 0;
            for (const GLuint id : ids)
            {
                if (glIsProgram(id) == GL_FALSE)
                {
                    continue;
                }
                std::string name;
                std::map<std::string, std::set<GLenum>> declared;
                for (const Resolved &r : gResolved)
                {
                    if (r.programId == id)
                    {
                        name = r.program;
                        declared[r.uniform].insert(r.handleType);
                    }
                }
                GLint count = 0;
                glGetProgramiv(id, GL_ACTIVE_UNIFORMS, &count);
                for (GLint index = 0; index < count; ++index)
                {
                    char buffer[256] = {};
                    GLsizei length = 0;
                    GLint size = 0;
                    GLenum type = 0;
                    glGetActiveUniform(id, static_cast<GLuint>(index), sizeof(buffer), &length, &size, &type, buffer);
                    GLint blockIndex = -1;
                    const GLuint queried = static_cast<GLuint>(index);
                    glGetActiveUniformsiv(id, 1, &queried, GL_UNIFORM_BLOCK_INDEX, &blockIndex);
                    if (blockIndex >= 0)
                    {
                        // A std140 block member: bound through its block's
                        // binding point, never by a location.
                        continue;
                    }
                    std::string active(buffer, static_cast<size_t>(length));
                    if (active.compare(0, 3, "gl_") == 0)
                    {
                        continue;
                    }
                    if (size > 1)
                    {
                        // A bare uniform array compiles on desktop GL and is not
                        // available on the restricted targets (I127).
                        std::fprintf(stderr, "FAIL: %s has active uniform '%s' of array size %d outside a uniform block\n",
                                     name.c_str(), active.c_str(), static_cast<int>(size));
                        ++gFailures;
                    }
                    // An array reports as "name[0]"; handles take the base name.
                    const size_t bracket = active.find('[');
                    if (bracket != std::string::npos)
                    {
                        active.resize(bracket);
                    }
                    ++walked;
                    const auto it = declared.find(active);
                    if (it == declared.end() && IsListedUnset(name, active))
                    {
                        continue;
                    }
                    if (it == declared.end())
                    {
                        std::fprintf(stderr, "FAIL: %s has active uniform '%s' that no handle resolved\n",
                                     name.c_str(), active.c_str());
                        ++gFailures;
                        continue;
                    }
                    for (const GLenum handleType : it->second)
                    {
                        if (!TypesAgree(handleType, type))
                        {
                            std::fprintf(stderr, "FAIL: %s handle '%s' has GL type 0x%04X but the shader declares 0x%04X\n",
                                         name.c_str(), active.c_str(), handleType, type);
                            ++gFailures;
                        }
                    }
                }
            }
            if (verbose)
            {
                std::printf("walked %zu active uniforms in %zu programs\n", walked, ids.size());
            }
            // Gather, pass 1b, the ring and the field bake: four programs.
            const size_t blocks = CheckRectBlockLayout(ids, verbose);
            if (blocks < 4)
            {
                std::fprintf(stderr, "FAIL: %zu program(s) declare RectBlock, expected at least 4\n", blocks);
                ++gFailures;
            }
            // The batched blit and the two batched rings.
            const size_t batchBlocks = CheckBatchBlockLayout(ids, verbose);
            if (batchBlocks < 3)
            {
                std::fprintf(stderr, "FAIL: %zu program(s) declare BatchBlock, expected at least 3\n", batchBlocks);
                ++gFailures;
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
            Shape secondShape = c.shapes[0];
            secondShape.geometry.position = glm::vec2(500.0f, 260.0f);
            ToolShapes::AddRectOnShape(c, second, secondShape);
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
                WalkActiveUniforms(verbose);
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

    /// `neon-scale-check uniforms [--verbose]`: the uniform handles
    /// (gl/uniform.h) against a real driver. Two halves.
    ///
    /// A handle's behaviour on a tiny program of the tool's own: a resolved
    /// handle uploads (read back with glGetUniform*), an unchanged value does
    /// NOT upload again (the value is changed behind the handle's back and must
    /// stay changed), a changed one does, an array handle uploads and skips the
    /// same way, and a name the program lacks gives a null handle that writes
    /// nothing and is reported to the observer as not found.
    ///
    /// Then every program of every renderer: an effect with all five layers is
    /// driven through configs that build each lazily built program (the field,
    /// the ring field, the glow coverage bake and its fill, the fill, the
    /// combine, the scaled flare and spotlight blits, every debug overlay), and
    /// every uniform name a program resolved is checked against the driver. A
    /// null handle on this DESKTOP driver is a typo, since a typo and a removed
    /// uniform both resolve null and neither logs - so a name that is not found
    /// fails unless it is on the explicit list of uniforms legitimately absent
    /// here, each with its reason (REMOVED_ON_DESKTOP in the source). It also
    /// fails if a program the list of expected ones names was never built, so
    /// a config change that stops exercising a program cannot hide its names.
    /// Returns the process exit code: non-zero on any failure.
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
