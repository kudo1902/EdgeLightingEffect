#ifndef _EDGE_LIGHTING_SPOTLIGHT_RENDERER_H_
#define _EDGE_LIGHTING_SPOTLIGHT_RENDERER_H_

#include "renderer/base-renderer.h"
#include "gl/shader-program.h"
#include "gl/vertex-array.h"
#include "buffer/scaled-target.h"
#include "gl/framebuffer.h"

#include <vector>

namespace EdgeLighting
{
    /// Freely placed and aimed cones of light, drawn as one screened pass.
    ///
    /// The one built-in layer that does not follow the perimeter: a lamp sits at
    /// @c SpotLight::position in app coordinates and points at
    /// @c SpotLight::angle. It draws light only - no backdrop, no fixture, no
    /// framebuffer capture - and nothing occludes a cone.
    ///
    /// **The blend is a screen**, `dst + src * (1 - dst)`, in alpha as in colour:
    /// overlapping lamps approach full scale instead of clipping, and the alpha
    /// records where light was written, or a surface composited by alpha (a panel
    /// over video) would lose the layer. See PipelineState::Screen.
    ///
    /// **Two resolution paths**, by @c SpotlightConfig::resolutionScale. At 1.0
    /// the strips draw straight onto the caller's framebuffer (@ref Render).
    /// Below it they draw into @c mScaled in @ref RenderOffscreen and Render
    /// blits it back. Nothing that shapes the light differs: the fragment stage
    /// reads full-res lamp-local coordinates, so the viewport transform carries
    /// the scale. Only the dither moves: into an 8-bit target the strips dither
    /// themselves; into a half-float buffer they do not, and the blit does.
    ///
    /// The default is 1.0 because the strips already cover only what the lamps
    /// light, while the blit costs the whole viewport: a lower scale wins only
    /// for a large rig (docs/guides/spotlight-renderer.md).
    ///
    /// **An enabled clipped lamp pins the scale to 1.0**: the clip is resolved
    /// per fragment, and a reduced buffer would move its edge and leak light
    /// past it. See GetClampedSpotScale in the .cpp.
    ///
    /// **The geometry bounds the light.** Each lamp gets a strip of
    /// @c SPOT_STRIP_SEGMENTS quads round the region where it writes at least
    /// half an 8-bit step, solved by inverting spotlight.frag's falloff
    /// (SolveConeAcross in the .cpp). All strips share one VBO and one draw. A
    /// @c ClipMode::KEEP_INSIDE clip also narrows a clipped lamp's strip;
    /// @c KEEP_OUTSIDE cannot, its region being unbounded.
    ///
    /// Per-lamp scalars are vertex attributes, constant across a strip, so no
    /// shader stage holds a per-index array. The VBO holds app coordinates and
    /// the projection flips y, so a resize rebuilds nothing.
    ///
    /// Reads @c Config::spotlight and, only with
    /// @c SpotlightConfig::clipFollowsShape on, the shape @c clipShape names.
    class SpotlightRenderer : public BaseRenderer
    {
    public:
        SpotlightRenderer() = default;
        virtual ~SpotlightRenderer() = default;

        virtual bool Initialize() override;
        virtual void Update(const FrameContext &ctx) override;

        /// Below scale 1.0, draws the lamps into @c mScaled. At 1.0 (a clipped lamp
        /// pins it there) or with the layer off, does nothing. Leaves the caller's
        /// framebuffer and viewport bound.
        virtual void RenderOffscreen(const FrameContext &ctx) override;

        /// Screens onto the caller's framebuffer: the scaled buffer below 1.0, the
        /// lamps themselves at 1.0. Runs @ref RenderOffscreen first when it has not
        /// run for this frame.
        virtual void Render(const FrameContext &ctx) override;
        virtual void OnConfigChanged(const Config &config) override;
        virtual void OnContextLost() override;
        virtual RendererId GetRendererId() const override { return ToId(RendererLayer::SPOTLIGHT); }

    private:
        /// One vertex of a lamp's strip. Everything but @c pos and @c local is
        /// constant across the strip.
        typedef struct StripVertex
        {
            float pos[2];   ///< App px, top-left origin, +y down.
            float local[2]; ///< (along, across) px in the lamp's frame.
            float p0[4];    ///< tanHalfBeam, throwLength, softK, intensity.
            float p1[4];    ///< apertureWidth, bloom, bloomRadius, bloomWindow.
            float color[3]; ///< Linear RGB.
            /// How much of @c SpotlightConfig::clipArea this lamp honours: 1 for a
            /// clipped lamp, 0 for one that crosses the area freely. The shader
            /// blends by it (`mix(1.0, mask, w)`).
            float clipWeight;
            /// Exponent on the cone's spread term: @c SpotLight::spreadFalloff,
            /// clamped by DeriveLamp.
            float spreadFalloff;
        } StripVertex;

        static_assert(sizeof(StripVertex) == 17 * sizeof(float),
                      "StripVertex must be tightly packed - ensureBuffer's "
                      "attribute pointers use sizeof(StripVertex) as the stride.");

        bool setupShaders();
        void setupBlitGeometry();

        /// Allocate the VBO at its ceiling size and record the attribute layout,
        /// once. Never sized to the live lamp count, which would reallocate under an
        /// animation.
        void ensureBuffer();

        /// Solve every enabled lamp's support and upload the strips.
        ///
        /// Runs from @ref OnConfigChanged (and @ref Initialize): its inputs are
        /// @c Config::spotlight and the resolved clip alone. Under an animation of a
        /// lamp that is every frame.
        void buildStrips(const SpotlightConfig &spotlight);

        /// Draw the strips into whatever is bound, through the y-flipped ortho over
        /// the @p viewportWidth x @p viewportHeight app viewport, whatever the
        /// target's size. @p scaled says the target is @c mScaled, which picks
        /// @c uDither. The caller sets the target and the state
        /// (PipelineState::Screen).
        void drawLamps(int viewportWidth, int viewportHeight, bool scaled);

    private:
        /// The strips' program's uniforms, resolved once after link.
        typedef struct StripUniforms
        {
            Uniform<glm::mat4> mvp;
            Uniform<float> dither;
            Uniform<glm::vec4> clipRect;
            Uniform<glm::vec3> clipParams;
        } StripUniforms;

        /// The scaled path's blit program's uniforms.
        typedef struct BlitUniforms
        {
            Uniform<glm::mat4> mvp;
            Uniform<int> source;
            Uniform<glm::vec2> viewportSize;
        } BlitUniforms;

        ShaderProgram mShaderProgram;
        StripUniforms mStrip;
        BlitUniforms mBlit;
        /// Scaled path only (spotlight-blit.frag): composites the buffer at full
        /// resolution and dithers it. Built in Initialize, so the first change off
        /// 1.0 does not stall on a compile.
        ShaderProgram mBlitShader;
        /// Scaled path only: allocated when it first runs, released when the config
        /// stops asking for it. Half float, or RGBA8 where the driver cannot render
        /// to it.
        ScaledTarget mScaled{"Spotlight.Scaled", ScaledTarget::DefaultFormats(),
                             "The dark tail is rounded to 8 bits before the blit reads it."};
        VertexArray mVertexArray{"SpotlightRenderer"};
        /// Fullscreen NDC quad for the blit.
        VertexArray mBlitQuad{"Spotlight.Blit"};

        /// The config the VBO was built from, its clip area already resolved to the
        /// followed shape's outline, so the rebuild gate compares what the strips
        /// are built from.
        SpotlightConfig mCurrentSpotlight;
        /// @c clipShape named no shape at the last change: logged once per change.
        bool mLoggedDangling = false;

        /// Staging for @ref buildStrips. A member, never shrunk, so an animation
        /// does not allocate it every frame.
        std::vector<StripVertex> mStripVerts;

        int mVertexCount = 0;      ///< Vertices @ref buildStrips last wrote.
        bool mBufferReady = false; ///< Whether @ref ensureBuffer has run.
        /// Whether the VBO holds the strips of @c mCurrentSpotlight.
        bool mBuilt = false;
        /// Initialize has run (and no context loss since). Before it,
        /// OnConfigChanged only records the config and touches no GL.
        bool mInitialized = false;
        /// What this frame's @ref RenderOffscreen left for @ref Render.
        ScaledFrame mFrame;
    };
}

#endif // _EDGE_LIGHTING_SPOTLIGHT_RENDERER_H_
