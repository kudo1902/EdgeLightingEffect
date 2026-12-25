#ifndef _EDGE_LIGHTING_LENS_FLARE_RENDERER_H_
#define _EDGE_LIGHTING_LENS_FLARE_RENDERER_H_

#include "renderer/base-renderer.h"
#include "animation/clock.h"
#include "gl/shader-program.h"
#include "gl/vertex-array.h"
#include "buffer/scaled-target.h"
#include "gl/framebuffer.h"
#include "gl/uniform-buffer.h"

namespace EdgeLighting
{
    /// A sun with rays and chromatic hex-aperture ghosts, as a fullscreen
    /// premultiplied-alpha pass. The sun rides the perimeter of the shape
    /// @c LensFlareConfig::followShape names, in the same [0, 1) positions as the
    /// neon's segments and arcs.
    ///
    /// **Two resolution paths**, by @c LensFlareConfig::resolutionScale. At 1.0
    /// the flare draws straight onto the caller's framebuffer (@ref Render).
    /// Below it, it draws into @c mScaled in @ref RenderOffscreen and Render
    /// blits it back.
    ///
    /// The shader normalises every term by @c uResolution, so only that and
    /// @c uSunPos differ between the paths, plus the dither: into an 8-bit target
    /// the flare dithers itself; into a half-float buffer it does not, and the
    /// blit (lens-flare-blit.frag) does.
    class LensFlareRenderer : public BaseRenderer
    {
    public:
        LensFlareRenderer() = default;
        virtual ~LensFlareRenderer() = default;

        virtual bool Initialize() override;
        virtual void Update(const FrameContext &ctx) override;

        /// Below scale 1.0, draws the flare into @c mScaled unless it already holds
        /// this frame's. At 1.0 or with the layer off, does nothing. Leaves the
        /// caller's framebuffer and viewport bound.
        virtual void RenderOffscreen(const FrameContext &ctx) override;

        /// Composites onto the caller's framebuffer, premultiplied over: the scaled
        /// buffer below 1.0, the flare itself at 1.0. Runs @ref RenderOffscreen first
        /// when it has not run for this frame.
        virtual void Render(const FrameContext &ctx) override;
        virtual void OnContextLost() override;
        virtual void OnConfigChanged(const Config &config) override;
        virtual RendererId GetRendererId() const override { return ToId(RendererLayer::LENS_FLARE); }

        /// A verification hook: with @p bypass, @ref RenderOffscreen redraws the
        /// scaled buffer every frame instead of reusing it. A reused frame must match
        /// one drawn with it byte for byte.
        void SetBypass(bool bypass) { mBypass = bypass; }
        /// @return What @ref SetBypass last set; false by default.
        bool GetBypass() const { return mBypass; }

    private:
        /// Everything @ref drawFlare reads for the scaled pass, as the key that says
        /// whether @c mScaled already holds this frame's flare: the target's size,
        /// the sun's position, the rays' phase, @p dither, the ghost block's stamp and
        /// the whole @c LensFlareConfig (AppendLensFlareConfig). A new input to
        /// drawFlare from outside @c Config::lensFlare belongs here, or a frame that
        /// moved only it reuses a stale buffer.
        PassKey makeFlareKey(const glm::ivec2 &target, const glm::vec2 &sunPos, float rotationTurns,
                             bool dither) const;

        bool setupShaders();
        void setupGeometry();
        /// Bake each ghost's distance and colour into @c mGhostBlock: a function of
        /// @c ghostOffset, @c ghostColor and @c ghostTint alone.
        void bakeGhostBlock(const LensFlareConfig &flare);

        /// Draw the flare into whatever is bound: @p target px, the scaled buffer's
        /// size or the viewport's, at @p scale of the @p viewportWidth x
        /// @p viewportHeight viewport. The caller sets the target and the blend.
        /// @p dither adds the output noise, for a write to an 8-bit target only.
        /// @p viewportOrigin is the effect's (0, 0) in the bound target: 0 into a
        /// buffer of its own.
        void drawFlare(const glm::ivec2 &target, float scale, int viewportWidth, int viewportHeight, double time,
                       bool dither, const glm::ivec2 &viewportOrigin);

        /// @c uSunPos: the sun on the shape's perimeter in the viewport's
        /// gl_FragCoord px, times @p scale. Both @ref drawFlare and
        /// @ref makeFlareKey take it from here.
        glm::vec2 getSunPosition(float scale, int viewportWidth, int viewportHeight) const;

        /// The rays' phase at @p time, turns in [0, 1). Asking twice for one time
        /// returns one value, so the key and the draw agree.
        float getRotationTurns(double time);

    private:
        /// The flare program's uniforms, resolved once after link.
        typedef struct FlareUniforms
        {
            Uniform<glm::vec2> resolution;
            Uniform<glm::vec2> sunPos;
            Uniform<float> dither;
            Uniform<glm::vec2> viewportOrigin;
            Uniform<glm::vec4> sunColor;
            Uniform<float> intensity;
            Uniform<float> spread;
            Uniform<float> ghostSpacing;
            Uniform<float> ghostSize;
            Uniform<float> bloomRadiusSq;
            Uniform<float> ringRadiusSq;
            Uniform<float> ringFloor;
            Uniform<float> hexRadiusSq;
            Uniform<float> hexPx;
            Uniform<glm::vec2> flareCenter;
            Uniform<float> size;
            Uniform<float> rotation;
            Uniform<float> rayDensity;
        } FlareUniforms;

        /// The scaled path's blit program's uniforms.
        typedef struct BlitUniforms
        {
            Uniform<glm::mat4> mvp;
            Uniform<int> source;
            Uniform<glm::vec2> viewportSize;
        } BlitUniforms;

        ShaderProgram mFlareShader; ///< The flare itself (lens-flare.frag).
        FlareUniforms mFlare;
        BlitUniforms mBlit;
        /// Scaled path only (lens-flare-blit.frag). Built in Initialize, so the first
        /// change off 1.0 does not stall on a compile.
        ShaderProgram mBlitShader;
        /// Scaled path only, allocated when it first runs. RGBA16F, or RGBA8 where the
        /// driver cannot render to it. A frame whose @ref makeFlareKey matches the one
        /// it was drawn under blits it as it stands.
        ScaledTarget mScaled{"LensFlare.Scaled", ScaledTarget::DefaultFormats(),
                             "The haze is rounded to 8 bits before the blit reads it."};
        /// Per-ghost distance and colour (std140 GhostBlock), from
        /// @ref bakeGhostBlock.
        UniformBuffer mGhostBlock{"LensFlare.GhostBlock"};
        VertexArray mVertexArray{"LensFlare"};

        /// The config @c mGhostBlock was baked from and every draw reads.
        LensFlareConfig mCurrentFlare;
        /// The outline of the shape the sun rides: the one input from outside
        /// @c Config::lensFlare.
        RectGeometry mShapeGeometry;
        /// @c followShape named no shape at the last change: logged once per change.
        bool mLoggedDangling = false;
        /// Whether @c mGhostBlock holds the table of @c mCurrentFlare.
        bool mGhostsBaked = false;
        /// Initialize has run (and no context loss since). Before it,
        /// OnConfigChanged only records the config and touches no GL.
        bool mInitialized = false;
        /// What this frame's @ref RenderOffscreen left for @ref Render.
        ScaledFrame mFrame;
        /// The rays' rotation in turns: @c rotationRate integrated over the clock's
        /// time.
        PhaseAccumulator mRotation;
        /// See @ref SetBypass "SetBypass".
        bool mBypass = false;
    };
}

#endif
