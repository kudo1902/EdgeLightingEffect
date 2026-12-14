#ifndef _EDGE_LIGHTING_NEON_UNIFORMS_H_
#define _EDGE_LIGHTING_NEON_UNIFORMS_H_

#include "gl/shader-program.h"

namespace EdgeLighting
{
    /// The uniform handles of the neon's programs, one struct per kind of
    /// program, each with a @c Link that resolves every name ONCE on the
    /// program it is handed (see @ref ShaderProgram::Resolve). @ref NeonPrograms
    /// owns one instance per program and re-links it whenever it builds that
    /// program, which also starts the handles' value caches over.
    ///
    /// A struct lists exactly the uniforms its program's SOURCE declares, so
    /// `neon-scale-check uniforms` can hold every name to the driver: a name
    /// that resolves null on a desktop driver is a typo. A name a restricted
    /// target's compiler removes (a uniform read only below the tone map in a
    /// program that stops there) resolves null there and is silently ignored.
    namespace NeonUniforms
    {
        /// neon-emission.frag (pass 0).
        typedef struct Emission
        {
            Uniform<glm::mat4> mvp;
            Uniform<float> huePhase;
            Uniform<int> numSamples;
            Uniform<int> gradientLUT;
            Uniform<int> segmentLUT;
            Uniform<int> arcLUT;

            static Emission Link(ShaderProgram &p)
            {
                return Emission{p.Resolve<glm::mat4>("uMVP"),
                                p.Resolve<float>("uHuePhase"),
                                p.Resolve<int>("uNumSamples"),
                                p.Resolve<int>("uGradientLUT"),
                                p.Resolve<int>("uSegmentLUT"),
                                p.Resolve<int>("uArcLUT")};
            }
        } Emission;

        /// neon-glow-cover.frag (passes 0b and 0s).
        typedef struct GlowCover
        {
            Uniform<glm::mat4> mvp;
            Uniform<float> headFeather;
            Uniform<float> tailFeather;
            Uniform<float> haloWidth;
            Uniform<float> bloomWidth;
            Uniform<glm::vec2> straightSize;
            Uniform<float> radius;
            Uniform<int> winding;
            Uniform<glm::vec2> glowCoverSplit;
            Uniform<glm::vec4> glowCoverLayout;
            Uniform<int> bakeArcs;
            Uniform<int> bakeSegments;
            Uniform<int> bakeTarget;

            static GlowCover Link(ShaderProgram &p)
            {
                return GlowCover{p.Resolve<glm::mat4>("uMVP"),
                                 p.Resolve<float>("uHeadFeather"),
                                 p.Resolve<float>("uTailFeather"),
                                 p.Resolve<float>("uHaloWidth"),
                                 p.Resolve<float>("uBloomWidth"),
                                 p.Resolve<glm::vec2>("uStraightSize"),
                                 p.Resolve<float>("uRadius"),
                                 p.Resolve<int>("uWinding"),
                                 p.Resolve<glm::vec2>("uGlowCoverSplit"),
                                 p.Resolve<glm::vec4>("uGlowCoverLayout"),
                                 p.Resolve<int>("uBakeArcs"),
                                 p.Resolve<int>("uBakeSegments"),
                                 p.Resolve<int>("uBakeTarget")};
            }
        } GlowCover;

        /// neon-glow-cover-fill.frag (pass 0f).
        typedef struct GlowCoverFill
        {
            Uniform<glm::mat4> mvp;
            Uniform<int> segCover;
            Uniform<glm::vec4> glowCoverLayout;
            Uniform<glm::vec2> glowCoverSplit;
            Uniform<glm::vec4> segCoverLayout;
            Uniform<glm::vec2> segCoverSplit;
            Uniform<float> haloWidth;
            Uniform<glm::vec2> straightSize;
            Uniform<float> radius;

            static GlowCoverFill Link(ShaderProgram &p)
            {
                return GlowCoverFill{p.Resolve<glm::mat4>("uMVP"),
                                     p.Resolve<int>("uSegCover"),
                                     p.Resolve<glm::vec4>("uGlowCoverLayout"),
                                     p.Resolve<glm::vec2>("uGlowCoverSplit"),
                                     p.Resolve<glm::vec4>("uSegCoverLayout"),
                                     p.Resolve<glm::vec2>("uSegCoverSplit"),
                                     p.Resolve<float>("uHaloWidth"),
                                     p.Resolve<glm::vec2>("uStraightSize"),
                                     p.Resolve<float>("uRadius")};
            }
        } GlowCoverFill;
    }
}

#endif // _EDGE_LIGHTING_NEON_UNIFORMS_H_
