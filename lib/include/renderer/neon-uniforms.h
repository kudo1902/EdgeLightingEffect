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
        /// The rect's transform and shape: uMVP (neon.vert) and the rect
        /// block neon-common.glsl / neon-field-common.glsl declare. In every
        /// program that draws the rect's own geometry through the neon vertex
        /// shader and shapes by it.
        typedef struct Shape
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec2> rectSize;
            Uniform<float> cornerRadius;

            static Shape Link(ShaderProgram &p)
            {
                return Shape{p.Resolve<glm::mat4>("uMVP"),
                             p.Resolve<glm::vec2>("uRectSize"),
                             p.Resolve<float>("uCornerRadius")};
            }
        } Shape;

        /// The one-sided cut and the cutoffs, in every program that applies or
        /// culls by them. All six are always set: a program whose compiler
        /// removed one (the field bake stops ahead of the cut) has a null
        /// handle for it, and the write is ignored.
        typedef struct EdgeMask
        {
            Uniform<int> glowSide;
            Uniform<float> glowSideSoftness;
            Uniform<float> insideCutoff;
            Uniform<float> insideCutoffSoftness;
            Uniform<float> outsideCutoff;
            Uniform<float> outsideCutoffSoftness;

            static EdgeMask Link(ShaderProgram &p)
            {
                return EdgeMask{p.Resolve<int>("uGlowSide"),
                                p.Resolve<float>("uGlowSideSoftness"),
                                p.Resolve<float>("uInsideCutoff"),
                                p.Resolve<float>("uInsideCutoffSoftness"),
                                p.Resolve<float>("uOutsideCutoff"),
                                p.Resolve<float>("uOutsideCutoffSoftness")};
            }
        } EdgeMask;

        /// The gather buffer a shading or composite program reads back.
        typedef struct GatherRead
        {
            Uniform<int> gather;
            Uniform<int> gatherSeg;
            Uniform<glm::vec2> uvScale;
            Uniform<glm::vec2> uvOffset;

            static GatherRead Link(ShaderProgram &p)
            {
                return GatherRead{p.Resolve<int>("uGather"),
                                  p.Resolve<int>("uGatherSeg"),
                                  p.Resolve<glm::vec2>("uGatherUVScale"),
                                  p.Resolve<glm::vec2>("uGatherUVOffset")};
            }
        } GatherRead;

        /// neon-gather.frag (pass 1a).
        typedef struct Gather
        {
            Shape shape;
            Uniform<int> numSamples;
            Uniform<int> emission;

            static Gather Link(ShaderProgram &p)
            {
                return Gather{Shape::Link(p), p.Resolve<int>("uNumSamples"), p.Resolve<int>("uEmission")};
            }
        } Gather;

        /// neon.frag (the reduced pass 1b and the edge ring, two program
        /// objects) and neon-field-bake.frag: everything neonShade reads.
        typedef struct Shade
        {
            Shape shape;
            Uniform<float> resolutionScale;
            Uniform<int> blitOwnsCut;
            Uniform<float> lineWidth;
            Uniform<float> filamentFalloff;
            Uniform<float> intensity;
            Uniform<float> huePhase;
            Uniform<float> glowRadius;
            Uniform<float> bloomStrength;
            EdgeMask edge;
            Uniform<int> winding;
            Uniform<int> perimeterUnread;
            Uniform<int> uniformCover;
            Uniform<int> gradientLUT;
            Uniform<int> segmentLUT;
            Uniform<int> arcLUT;
            Uniform<int> glowCover;
            Uniform<glm::vec4> glowCoverLayout;
            Uniform<glm::vec2> glowCoverSplit;
            Uniform<float> quadMargin;
            Uniform<float> cornerSkip;
            GatherRead gather;
            /// Only the edge ring draws the caller's target through neon.frag
            /// (pass 1b is undithered), so only its link resolves this; null
            /// on the others, which never read the window position.
            Uniform<glm::vec2> viewportOrigin;

            static Shade Link(ShaderProgram &p, bool readsViewportOrigin)
            {
                return Shade{Shape::Link(p),
                             p.Resolve<float>("uResolutionScale"),
                             p.Resolve<int>("uBlitOwnsCut"),
                             p.Resolve<float>("uLineWidth"),
                             p.Resolve<float>("uFilamentFalloff"),
                             p.Resolve<float>("uIntensity"),
                             p.Resolve<float>("uHuePhase"),
                             p.Resolve<float>("uGlowRadius"),
                             p.Resolve<float>("uBloomStrength"),
                             EdgeMask::Link(p),
                             p.Resolve<int>("uWinding"),
                             p.Resolve<int>("uPerimeterUnread"),
                             p.Resolve<int>("uUniformCover"),
                             p.Resolve<int>("uGradientLUT"),
                             p.Resolve<int>("uSegmentLUT"),
                             p.Resolve<int>("uArcLUT"),
                             p.Resolve<int>("uGlowCover"),
                             p.Resolve<glm::vec4>("uGlowCoverLayout"),
                             p.Resolve<glm::vec2>("uGlowCoverSplit"),
                             p.Resolve<float>("uQuadMargin"),
                             p.Resolve<float>("uCornerSkip"),
                             GatherRead::Link(p),
                             readsViewportOrigin ? p.Resolve<glm::vec2>("uViewportOrigin") : Uniform<glm::vec2>()};
            }
        } Shade;

        /// black-rect.frag (the opaque fill, pass 2a).
        typedef struct Fill
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec2> rectSize;
            Uniform<float> cornerRadius;
            Uniform<glm::vec2> rectCenter;
            Uniform<glm::vec2> viewportOrigin;
            Uniform<int> opaqueMode;
            Uniform<float> insideCutoff;
            Uniform<float> insideCutoffSoftness;
            Uniform<float> outsideCutoff;
            Uniform<float> outsideCutoffSoftness;
            Uniform<glm::vec4> opaqueColor;

            static Fill Link(ShaderProgram &p)
            {
                return Fill{p.Resolve<glm::mat4>("uMVP"),
                            p.Resolve<glm::vec2>("uRectSize"),
                            p.Resolve<float>("uCornerRadius"),
                            p.Resolve<glm::vec2>("uRectCenter"),
                            p.Resolve<glm::vec2>("uViewportOrigin"),
                            p.Resolve<int>("uOpaqueMode"),
                            p.Resolve<float>("uInsideCutoff"),
                            p.Resolve<float>("uInsideCutoffSoftness"),
                            p.Resolve<float>("uOutsideCutoff"),
                            p.Resolve<float>("uOutsideCutoffSoftness"),
                            p.Resolve<glm::vec4>("uOpaqueColor")};
            }
        } Fill;

        /// neon-blit.frag (pass 2b).
        typedef struct Blit
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec2> uvScale;
            Uniform<glm::vec2> uvOffset;
            Uniform<glm::vec2> rectSize;
            Uniform<float> cornerRadius;
            Uniform<glm::vec2> rectCenter;
            Uniform<glm::vec2> viewportOrigin;
            EdgeMask edge;
            Uniform<int> source;

            static Blit Link(ShaderProgram &p)
            {
                return Blit{p.Resolve<glm::mat4>("uMVP"),
                            p.Resolve<glm::vec2>("uUVScale"),
                            p.Resolve<glm::vec2>("uUVOffset"),
                            p.Resolve<glm::vec2>("uRectSize"),
                            p.Resolve<float>("uCornerRadius"),
                            p.Resolve<glm::vec2>("uRectCenter"),
                            p.Resolve<glm::vec2>("uViewportOrigin"),
                            EdgeMask::Link(p),
                            p.Resolve<int>("uSource")};
            }
        } Blit;

        /// neon-field.frag (pass 1c).
        typedef struct FieldComposite
        {
            Shape shape;
            Uniform<int> field;
            Uniform<glm::vec2> fieldOrigin;
            Uniform<float> fieldGain;
            Uniform<glm::vec2> fieldTexelScale;
            Uniform<int> fieldSegments;
            Uniform<float> resolutionScale;
            EdgeMask edge;
            GatherRead gather;

            static FieldComposite Link(ShaderProgram &p)
            {
                return FieldComposite{Shape::Link(p),
                                      p.Resolve<int>("uField"),
                                      p.Resolve<glm::vec2>("uFieldOrigin"),
                                      p.Resolve<float>("uFieldGain"),
                                      p.Resolve<glm::vec2>("uFieldTexelScale"),
                                      p.Resolve<int>("uFieldSegments"),
                                      p.Resolve<float>("uResolutionScale"),
                                      EdgeMask::Link(p),
                                      GatherRead::Link(p)};
            }
        } FieldComposite;

        /// neon-ring-field.frag (pass 2r).
        typedef struct RingFieldComposite
        {
            Shape shape;
            EdgeMask edge;
            Uniform<glm::vec2> viewportOrigin;
            Uniform<int> field;
            Uniform<glm::vec2> ringLo;
            Uniform<glm::vec4> ringHole;
            Uniform<glm::vec2> ringRows;
            Uniform<float> fieldGain;
            Uniform<int> fieldSegments;
            GatherRead gather;

            static RingFieldComposite Link(ShaderProgram &p)
            {
                return RingFieldComposite{Shape::Link(p),
                                          EdgeMask::Link(p),
                                          p.Resolve<glm::vec2>("uViewportOrigin"),
                                          p.Resolve<int>("uField"),
                                          p.Resolve<glm::vec2>("uRingLo"),
                                          p.Resolve<glm::vec4>("uRingHole"),
                                          p.Resolve<glm::vec2>("uRingRows"),
                                          p.Resolve<float>("uFieldGain"),
                                          p.Resolve<int>("uFieldSegments"),
                                          GatherRead::Link(p)};
            }
        } RingFieldComposite;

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
