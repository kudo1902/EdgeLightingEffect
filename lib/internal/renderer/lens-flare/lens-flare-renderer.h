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
    /// Draws a sun + hex-aperture lens flare (rays, chromatic ghosts) as a
    /// fullscreen premultiplied-alpha pass. The sun rides the rect perimeter
    /// (see @c LensFlareConfig::perimeterPosition), so it moves with the
    /// geometry and animates from the same parameter space as neon segments /
    /// arcs.
    ///
    /// **One renderer, two resolution paths**, selected by
    /// @c LensFlareConfig::resolutionScale: at 1.0 the flare draws straight
    /// onto the framebuffer it was handed (no offscreen buffer, no blit);
    /// below 1.0 it draws into a buffer of that fraction of the viewport and
    /// is bilinear-blitted back. That draw is @ref RenderOffscreen's - the
    /// effect runs it for every layer before any layer composites, so the
    /// caller's target is drawn in one run - and the blit is @ref Render's.
    ///
    /// Only TWO uniforms that shape the light differ between the paths -
    /// @c uResolution and @c uSunPos - because the fragment shader normalises
    /// every term by @c uResolution and is therefore scale invariant. That is
    /// what makes the merge lossless where the neon's needed a scale factor
    /// threaded into the shader: handing this one the buffer size reproduces
    /// the same picture at lower resolution rather than a differently-shaped
    /// one. The third, @c uDither, says where the output is DITHERED (V32): at
    /// 1.0 the flare dithers its own write to the caller's 8-bit target; below
    /// it, it draws undithered into a half-float buffer and the blit
    /// (lens-flare-blit.frag) dithers once per destination pixel. See
    /// ScaledTarget::DefaultFormats (buffer/scaled-target.h).
    ///
    /// @see LensFlareConfig for configuration options.
    class LensFlareRenderer : public BaseRenderer
    {
    public:
        LensFlareRenderer() = default;
        virtual ~LensFlareRenderer() = default;

        virtual bool Initialize() override;
        virtual void Update(const FrameContext &ctx) override;

        /// Phase 1: below scale 1.0, the flare into @c mScaled - sized,
        /// bound and cleared here, under no host scissor - and nothing on the
        /// caller's framebuffer. At 1.0, or with the layer off, nothing.
        /// Restores the framebuffer and viewport it was handed. Applies its own
        /// whole GL state (@ref PipelineState), so it needs none from the host.
        virtual void RenderOffscreen(const FrameContext &ctx) override;

        /// Phase 2, onto the caller's framebuffer, premultiplied over: the
        /// scaled buffer blitted back below 1.0, the flare itself at 1.0. A
        /// host that calls it without RenderOffscreen for the same frame
        /// (EdgeLightingEffect never does) gets that phase run first, here.
        virtual void Render(const FrameContext &ctx) override;
        virtual void OnContextLost() override;
        virtual void OnConfigChanged(const Config &config) override;
        virtual RendererId GetRendererId() const override { return ToId(RendererLayer::LENS_FLARE); }

        /// With @p bypass, @ref RenderOffscreen redraws the scaled buffer on
        /// every frame instead of reusing one whose @ref makeFlareKey held - a
        /// verification hook, as NeonRenderer::SetBypass is: a frame drawn with
        /// it is the reference a reused frame must match byte for byte. From
        /// the next frame on.
        void SetBypass(bool bypass) { mBypass = bypass; }
        /// @return What @ref SetBypass last set; false by default.
        bool GetBypass() const { return mBypass; }

    private:
        /// Everything the scaled pass reads, as @ref drawFlare would upload and
        /// bind it, flattened to the key @ref RenderOffscreen compares to
        /// decide whether @c mScaled already holds this frame's flare.
        ///
        /// What the pass BINDS, not a list of fields it happens to read today:
        /// the whole @c LensFlareConfig (field by field - every uniform but
        /// two is a function of it alone), and for the rest the values
        /// themselves - the sun's position in the buffer (the geometry and the
        /// viewport reach the shader only through it), the rays' phase (the
        /// time and @c mRotation only through it), the target's size, the ghost
        /// block's stamp and whether the pass dithers. A new input to
        /// @ref drawFlare that is not a function of @c Config::lensFlare
        /// belongs here, or a frame that moved only it reuses a stale buffer.
        PassKey makeFlareKey(const glm::ivec2 &target, const glm::vec2 &sunPos, float rotationTurns,
                             bool dither) const;

        bool setupShaders();
        void setupGeometry();
        /// Bake the per-ghost distance + colour table into @c mGhostBlock.
        ///
        /// Split out from @ref Render, where it used to run every frame, so
        /// the bake happens where its inputs change. It reads exactly three
        /// fields - @c ghostOffset, @c ghostColor, @c ghostTint - and produces
        /// FLARE_GHOST_COUNT vec4s from ten sin/cos pairs plus a hash per
        /// ghost.
        void bakeGhostBlock(const LensFlareConfig &flare);

        /// The flare's own draw, into whatever is bound: @p target px - the
        /// scaled buffer's size, or the viewport's at 1.0 - at @p scale of the
        /// @p viewportWidth x @p viewportHeight viewport, whose px the sun's
        /// position is in. Sets the program, its uniforms and the ghost block's
        /// binding; the caller sets the target and the blend. @p dither adds
        /// the output noise - for a write to an 8-bit target only.
        /// @p viewportOrigin is the window position of the effect's (0, 0) in
        /// the bound target: the caller's sub-viewport origin on the direct
        /// path, 0 into a reduced buffer of its own.
        void drawFlare(const glm::ivec2 &target, float scale, int viewportWidth, int viewportHeight, double time,
                       bool dither, const glm::ivec2 &viewportOrigin);

        /// uSunPos: the sun on the rect's perimeter, in the
        /// @p viewportWidth x @p viewportHeight viewport's gl_FragCoord px,
        /// times @p scale. @ref drawFlare uploads it and @ref makeFlareKey
        /// keys on it, so the two cannot disagree.
        glm::vec2 getSunPosition(float scale, int viewportWidth, int viewportHeight) const;

        /// The rays' phase at @p time, turns in [0, 1): @c mRotation advanced
        /// to @p time. Advancing it twice at one time and rate returns one
        /// phase, so the key and the draw read the same value.
        float getRotationTurns(double time);

    private:
        /// The flare program's uniforms, resolved once after link in setupShaders.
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
        /// Scaled path only: composites the scaled buffer back at full res and
        /// dithers it (lens-flare-blit.frag). Built unconditionally rather
        /// than lazily - a shader compile in the middle of a frame, the first
        /// time someone drags the scale slider off 1.0, is a stall exactly
        /// where it will be blamed on the scale.
        ShaderProgram mBlitShader;
        /// Allocated only when the scaled path first runs; at scale 1.0 this
        /// stays empty and costs nothing. Drawn by @ref RenderOffscreen, read
        /// by @ref Render. RGBA16F, with an RGBA8 fallback the format list
        /// walks and remembers (a refused format is not retried on every frame
        /// although the buffer is released between uses); the pass dithers
        /// into it only on the fallback (ScaledTarget::HoldsSubLevels). Below
        /// scale 1.0 a frame whose @ref makeFlareKey matches the key it was
        /// drawn under skips the draw and blits it as it stands:
        /// byte-identical, since the buffer is a pure function of that key. At
        /// 1.0 the flare draws onto the caller's framebuffer, so there is
        /// nothing to reuse.
        ScaledTarget mScaled{"LensFlare.Scaled", ScaledTarget::DefaultFormats(),
                             "The haze is rounded to 8 bits before the blit reads it."};
        /// Per-ghost distance + colour table (std140 GhostBlock). Filled by
        /// @ref bakeGhostBlock when its three inputs move, and bound every
        /// frame by @ref drawFlare.
        UniformBuffer mGhostBlock{"LensFlare.GhostBlock"};
        VertexArray mVertexArray{"LensFlare"};

        /// The flare config behind the current @c mGhostBlock contents.
        ///
        /// A whole @c LensFlareConfig rather than the three fields the bake
        /// reads: it holds no vectors, so copying and comparing it is a few
        /// dozen bytes, and a struct that already carries its own
        /// @c operator== cannot fall out of step with itself the way three
        /// hand-picked members would. Deliberately NOT a whole @c Config -
        /// nothing outside @c Config::lensFlare reaches the ghost table.
        LensFlareConfig mCurrentFlare;
        /// The geometry of the shape the sun rides (@ref getSunPosition, from
        /// @c LensFlareConfig::followShape): the one thing outside
        /// @c Config::lensFlare the draw reads, kept here so the per-frame calls
        /// need no Config.
        RectGeometry mShapeGeometry;
        /// followShape named no shape at the last change: logged once per change.
        bool mLoggedDangling = false;
        /// Whether @c mGhostBlock has been filled for @c mCurrentFlare. Starts
        /// false so the first bake is unconditional however the renderer is
        /// brought up - @ref Initialize and @ref OnConfigChanged both honour it.
        bool mGhostsBaked = false;
        /// Initialize has run (and no context loss since): the GL objects exist, so a
        /// config change may touch them. Before it, OnConfigChanged only records (I115).
        bool mInitialized = false;
        /// What this frame's @ref RenderOffscreen left for @ref Render - see
        /// @ref ScaledFrame.
        ScaledFrame mFrame;
        /// The rays' rotation in turns: LensFlareConfig::rotationRate - an
        /// animatable float - integrated over the clock's time
        /// (PhaseAccumulator). Advanced in @ref Update, read by @ref drawFlare.
        PhaseAccumulator mRotation;
        /// @ref SetBypass "SetBypass": never reuse @c mScaled.
        bool mBypass = false;
    };
}

#endif
