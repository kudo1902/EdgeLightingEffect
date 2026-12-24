#ifndef _EDGE_LIGHTING_NEON_UNIFORMS_H_
#define _EDGE_LIGHTING_NEON_UNIFORMS_H_

#include "gl/shader-program.h"
#include "renderer/neon/neon-tuning.h"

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
            Uniform<glm::mat4> mvp; ///< The shape is in the rect block (neon-common.glsl).
            Uniform<int> numSamples;
            Uniform<int> emission;
            Uniform<int> emissionRow; ///< First row of the rect's slice of the emission atlas.

            static Gather Link(ShaderProgram &p)
            {
                return Gather{p.Resolve<glm::mat4>("uMVP"), p.Resolve<int>("uNumSamples"),
                              p.Resolve<int>("uEmission"), p.Resolve<int>("uEmissionRow")};
            }
        } Gather;

        /// neon.frag (the reduced pass 1b and the edge ring, two program
        /// objects) and neon-field-bake.frag: what neonShade reads as a plain
        /// uniform. Its per-RECT values (line width, the cut and cutoffs, the
        /// two CPU predicates, the coverage table's layout, ...) are in the
        /// rect block, neon-rect-block.h; what stays here differs per pass.
        typedef struct Shade
        {
            Uniform<glm::mat4> mvp;
            Uniform<float> resolutionScale;
            Uniform<int> blitOwnsCut;
            Uniform<int> gradientLUT;
            Uniform<int> segmentLUT;
            Uniform<int> arcLUT;
            Uniform<int> glowCover;
            GatherRead gather;
            /// Only the edge ring draws the caller's target through neon.frag
            /// (pass 1b is undithered), so only its link resolves this; null
            /// on the others, which never read the window position.
            Uniform<glm::vec2> viewportOrigin;
            /// neon.frag's linear output (several rects summed); null on the
            /// programs built from other sources.
            Uniform<int> linearOut;

            static Shade Link(ShaderProgram &p, bool readsViewportOrigin, bool declaresLinearOut)
            {
                return Shade{p.Resolve<glm::mat4>("uMVP"),
                             p.Resolve<float>("uResolutionScale"),
                             p.Resolve<int>("uBlitOwnsCut"),
                             p.Resolve<int>("uGradientLUT"),
                             p.Resolve<int>("uSegmentLUT"),
                             p.Resolve<int>("uArcLUT"),
                             p.Resolve<int>("uGlowCover"),
                             GatherRead::Link(p),
                             readsViewportOrigin ? p.Resolve<glm::vec2>("uViewportOrigin") : Uniform<glm::vec2>(),
                             declaresLinearOut ? p.Resolve<int>("uLinearOut") : Uniform<int>()};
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
            Uniform<int> linearOut;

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
                                      GatherRead::Link(p),
                                      p.Resolve<int>("uLinearOut")};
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

        /// The rects' linear windows, one sampler each (neon-batch.glsl).
        typedef struct Windows
        {
            Uniform<int> window[NEON_BATCH_RECTS];

            static Windows Link(ShaderProgram &p)
            {
                static_assert(NEON_BATCH_RECTS == 4, "neon-batch.glsl declares uWindow0..3");
                return Windows{{p.Resolve<int>("uWindow0"), p.Resolve<int>("uWindow1"), p.Resolve<int>("uWindow2"),
                                p.Resolve<int>("uWindow3")}};
            }
        } Windows;

        /// neon-resolve.frag: the linear sum into the shared buffer.
        typedef struct Resolve
        {
            Uniform<glm::mat4> mvp;
            Uniform<int> sum;

            static Resolve Link(ShaderProgram &p)
            {
                return Resolve{p.Resolve<glm::mat4>("uMVP"), p.Resolve<int>("uSum")};
            }
        } Resolve;

        /// neon-batch-blit.frag.
        typedef struct BatchBlit
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec2> viewportOrigin;
            Windows windows;

            static BatchBlit Link(ShaderProgram &p)
            {
                return BatchBlit{p.Resolve<glm::mat4>("uMVP"), p.Resolve<glm::vec2>("uViewportOrigin"),
                                 Windows::Link(p)};
            }
        } BatchBlit;

        /// neon-batch-ring.frag: the ring's shading plus the batch.
        typedef struct BatchRing
        {
            Shade shade;
            Uniform<int> self;
            Windows windows;
            Uniform<int> tileAtlas;

            static BatchRing Link(ShaderProgram &p)
            {
                return BatchRing{Shade::Link(p, true, false), p.Resolve<int>("uSelf"), Windows::Link(p),
                                 p.Resolve<int>("uTileAtlas")};
            }
        } BatchRing;

        /// neon-batch-ring-field.frag.
        typedef struct BatchRingField
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec2> viewportOrigin;
            Uniform<int> field;
            Uniform<glm::vec2> ringLo;
            Uniform<glm::vec4> ringHole;
            Uniform<glm::vec2> ringRows;
            Uniform<float> fieldGain;
            Uniform<int> fieldSegments;
            GatherRead gather;
            Uniform<int> self;
            Windows windows;
            Uniform<int> tileAtlas;

            static BatchRingField Link(ShaderProgram &p)
            {
                return BatchRingField{p.Resolve<glm::mat4>("uMVP"), p.Resolve<glm::vec2>("uViewportOrigin"),
                                      p.Resolve<int>("uField"), p.Resolve<glm::vec2>("uRingLo"),
                                      p.Resolve<glm::vec4>("uRingHole"), p.Resolve<glm::vec2>("uRingRows"),
                                      p.Resolve<float>("uFieldGain"), p.Resolve<int>("uFieldSegments"),
                                      GatherRead::Link(p), p.Resolve<int>("uSelf"), Windows::Link(p),
                                      p.Resolve<int>("uTileAtlas")};
            }
        } BatchRingField;

        /// neon-batch-tile.frag: the ring's shading, linear.
        typedef struct BatchTile
        {
            Shade shade;
            Uniform<float> ceiling;

            static BatchTile Link(ShaderProgram &p)
            {
                return BatchTile{Shade::Link(p, false, false), p.Resolve<float>("uTileCeiling")};
            }
        } BatchTile;

        /// neon-batch-tile-field.frag.
        typedef struct BatchTileField
        {
            Uniform<glm::mat4> mvp;
            Uniform<int> field;
            Uniform<glm::vec2> ringLo;
            Uniform<glm::vec4> ringHole;
            Uniform<glm::vec2> ringRows;
            Uniform<float> fieldGain;
            Uniform<int> fieldSegments;
            GatherRead gather;
            Uniform<float> ceiling;

            static BatchTileField Link(ShaderProgram &p)
            {
                return BatchTileField{p.Resolve<glm::mat4>("uMVP"), p.Resolve<int>("uField"),
                                      p.Resolve<glm::vec2>("uRingLo"), p.Resolve<glm::vec4>("uRingHole"),
                                      p.Resolve<glm::vec2>("uRingRows"), p.Resolve<float>("uFieldGain"),
                                      p.Resolve<int>("uFieldSegments"), GatherRead::Link(p),
                                      p.Resolve<float>("uTileCeiling")};
            }
        } BatchTileField;

        /// neon-emission.frag (pass 0).
        typedef struct Emission
        {
            Uniform<glm::mat4> mvp;
            Uniform<float> huePhase;
            Uniform<int> numSamples;
            Uniform<int> sliceRow; ///< First row of the rect's slice of the emission atlas.
            Uniform<int> gradientLUT;
            Uniform<int> segmentLUT;
            Uniform<int> arcLUT;

            static Emission Link(ShaderProgram &p)
            {
                return Emission{p.Resolve<glm::mat4>("uMVP"),
                                p.Resolve<float>("uHuePhase"),
                                p.Resolve<int>("uNumSamples"),
                                p.Resolve<int>("uSliceRow"),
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
