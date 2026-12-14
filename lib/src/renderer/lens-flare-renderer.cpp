#include "renderer/lens-flare-renderer.h"
#include "renderer/lens-flare-tuning.h"
#include "animation/clock.h"
#include "shaders.h"
#include "util/geometry-utils.h"
#include "util/log-util.h"
#include "util/gl-utils.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace EdgeLighting
{
    namespace
    {
        /// Smallest scale that still yields a sane buffer. Mirrors the neon
        /// renderer's own floor.
        constexpr float MIN_FLARE_RESOLUTION_SCALE = 1.0e-3f;

        /// std140 binding point for GhostBlock. The neon renderer holds 0, 1
        /// and 2; binding points are context state rather than per-program, so
        /// this takes its own rather than sharing one with a renderer that may
        /// be enabled alongside it.
        constexpr GLuint GHOST_BLOCK_BINDING = 3;

        /// One candidate format for @c mScaledBuffer.
        typedef struct ScaledFormat
        {
            GLint internalFormat; ///< The sized internal format, e.g. GL_RGBA16F.
            GLenum format;        ///< The pixel format of a transfer, e.g. GL_RGBA.
            GLenum type;          ///< Its component type, e.g. GL_HALF_FLOAT.
            /// Whether this format holds the haze unrounded, so the flare draws
            /// into it undithered and the blit alone dithers. False for RGBA8,
            /// where lens-flare.frag has to dither into the buffer too.
            bool holdsSubLevels;
            const char *name; ///< For the fallback log line.
        } ScaledFormat;

        /// @c mScaledBuffer's formats in PREFERENCE ORDER, best first - the
        /// pair the neon and the spotlight use, for the same reason (V32 in
        /// review-findings.md).
        ///
        /// The haze has almost no distance falloff, so the flare lights the
        /// whole frame in gradients that cross one 8-bit level every 20 to
        /// 600 px. In RGBA8 the buffer rounds them to one-level plateaus before
        /// the blit reads them, and no noise downstream recovers what was
        /// rounded away: a blit dither over this buffer, simulated, left 35.7%
        /// of lit pixels in plateaus 32 px or wider against 37.2% without. In
        /// half float the buffer keeps the haze to a fraction of a level, and
        /// lens-flare-blit.frag dithers once per destination pixel.
        ///
        /// Measured against the undithered 1.0 render (AMD Radeon Pro 5300M,
        /// 1920 x 1080, five scenes at 0.5): lit pixels in plateaus of 32 px
        /// or more 35.6-63.4% -> 0.1-2.6%, and pixels whose 9 x 9 box mean
        /// (which removes the dither and keeps the contours) is more than a
        /// quarter level off it 30-48% -> 0.02-0.43%. The RGBA8 row below,
        /// dithered in the pass AND in the blit, reaches 1.8-7.4% and
        /// 0.16-1.65%: no bands, but diagonal streaks one texel wide where
        /// the filter joins the per-texel noise. Alpha, which is not
        /// dithered, moves by at most 1 level from the RGBA8 buffer's, and
        /// colour by under 1 level, the dither included, so the saturated core
        /// is no wider (lens-flare.frag clamps for that). 1.06-1.07x the scaled
        /// frame, still or with the rays turning, wall clock.
        ///
        /// Half float is renderable and blendable on GL 3.3 core, and on GLES
        /// 3.x with EXT_color_buffer_half_float or EXT_color_buffer_float.
        /// Twice the memory: 960 x 540 texels at 1080p and 0.5 is 4.1 MB
        /// instead of 2.1.
        constexpr ScaledFormat SCALED_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, true, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, false, "RGBA8"},
        };
        constexpr size_t SCALED_FORMAT_COUNT = sizeof(SCALED_FORMATS) / sizeof(SCALED_FORMATS[0]);

        /// CPU mirror of the shader's GhostBlock. std140 gives a vec4 array a
        /// 16-byte stride, which is glm::vec4's own size, so the array maps
        /// one-to-one with no padding member needed.
        typedef struct GhostBlockData
        {
            glm::vec4 ghosts[FLARE_GHOST_COUNT];
        } GhostBlockData;

        static_assert(sizeof(GhostBlockData) == FLARE_GHOST_COUNT * 16,
                      "GhostBlockData must match the shader's std140 layout");

        /// @c LensFlareConfig::resolutionScale clamped to (0, 1].
        ///
        /// Above 1.0 is refused rather than supersampled: the whole point of
        /// the knob is to shade FEWER fragments, and honouring 2.0 would
        /// quietly allocate a buffer four times the viewport. The retired
        /// half-res renderer read the field raw and did exactly that.
        inline float GetClampedFlareScale(const LensFlareConfig &flare)
        {
            return std::clamp(flare.resolutionScale, MIN_FLARE_RESOLUTION_SCALE, 1.0f);
        }

        /// Whether this config gives @c mScaledBuffer anything to do.
        ///
        /// ONE predicate for the questions that have to agree:
        /// @ref LensFlareRenderer::RenderOffscreen asks it whether there is a
        /// scaled pass to draw, @ref LensFlareRenderer::Render which path to
        /// composite, and @ref LensFlareRenderer::OnConfigChanged whether the
        /// buffer may be freed. Answer them separately and they drift - the
        /// failure being a release of the buffer the very pass that needs it is
        /// about to bind, which Resize would then quietly rebuild once per
        /// frame. Same shape, same reasoning, as NeonRenderer's.
        ///
        /// Only @c enable is a genuine gate on the PASS - Render returns on it
        /// before the scale is even clamped - so inside Render, past that
        /// return, this is exactly @c scale < 1.0.
        inline bool UsesScaledBuffer(const LensFlareConfig &flare)
        {
            return flare.enable && GetClampedFlareScale(flare) < 1.0f;
        }

        /// The size of the target the flare is drawn into at @p scale of the
        /// viewport, px: the scaled buffer's below 1.0, truncated and at least
        /// one, and the viewport itself at 1.0 - what @c uResolution says, so
        /// both paths take it from here.
        inline glm::ivec2 GetFlareTargetSize(int viewportWidth, int viewportHeight, float scale)
        {
            return glm::ivec2(std::max(static_cast<int>(static_cast<float>(viewportWidth) * scale), 1),
                              std::max(static_cast<int>(static_cast<float>(viewportHeight) * scale), 1));
        }

        /// Radius outside which a ghost's bloom term is exactly zero, for
        /// @c uBloomRadiusSq (squared on upload). Derivation and shared
        /// constants live in lens-flare-tuning.h.
        ///
        /// A non-positive @p ghostSize leaves the shader's own pow exponent
        /// non-positive, where the term stops being decreasing in the radius
        /// and no bound exists. Returning the largest finite float keeps the
        /// gate permanently open there, so that degenerate case shades exactly
        /// as it did before the gate existed.
        inline float GetGhostBloomRadius(float ghostSize)
        {
            if (ghostSize <= 0.0f)
            {
                return std::numeric_limits<float>::max();
            }

            return std::pow(static_cast<float>(FLARE_BLOOM_CUT),
                            1.0f / (ghostSize * static_cast<float>(FLARE_BLOOM_EXP)));
        }

        /// Lower bound on what @c sin(l * 30) must clear before a ghost's ring
        /// term can be non-zero, for @c uRingFloor. Derivation in
        /// lens-flare-tuning.h.
        ///
        /// The max() matters twice. It keeps the base of this pow non-negative,
        /// and it covers the ghostSize below 2 * FLARE_RING_SHIFT where the
        /// SHADER's `l - FLARE_RING_SHIFT` can itself go negative - pow of a
        /// negative base is undefined in GLSL, and the demos' sliders start at
        /// 1.0 but the C ABI does not clamp the field. Clamped, the floor
        /// collapses to -FLARE_RING_BIAS, which every sin above that clears, so
        /// the gate simply stays open and nothing new is skipped.
        inline float GetGhostRingFloor(float ghostSize)
        {
            const float lMin = std::max(ghostSize * static_cast<float>(FLARE_RING_L_BIAS) -
                                            static_cast<float>(FLARE_RING_SHIFT),
                                        0.0f);

            return std::pow(lMin, static_cast<float>(FLARE_RING_EXP)) -
                   static_cast<float>(FLARE_RING_BIAS);
        }

        /// Radius outside which a ghost's ring term is exactly zero, for
        /// @c uRingRadiusSq. Derivation in lens-flare-tuning.h: sin is at most
        /// 1, so the term needs l below this, and l = radius + ghostSize *
        /// FLARE_RING_L_BIAS. Zero past ghostSize ~2.68, where no ring is
        /// drawn at all. No case analysis for a small or negative ghostSize:
        /// the bound only grows there, and stays a necessary condition.
        inline float GetGhostRingRadius(float ghostSize)
        {
            const double lMax = FLARE_RING_SHIFT + std::pow(FLARE_RING_BIAS + 1.0, 1.0 / FLARE_RING_EXP);
            return std::max(static_cast<float>(lMax) - ghostSize * static_cast<float>(FLARE_RING_L_BIAS), 0.0f);
        }

        /// How far the hex sprite's argument steps per pixel of a target
        /// @p height tall, for @c uHexPx: the closed form of its fwidth.
        /// Derivation in lens-flare-tuning.h.
        inline float GetHexPixelStep(float height)
        {
            return static_cast<float>(FLARE_HEX_SCALE) / height;
        }

        /// Radius, in the hex sprite's own units, outside which its coverage is
        /// exactly zero, for @c uHexRadiusSq: the hexagon's circumradius,
        /// widened by the widest edge the shader can use at @p hexPx.
        inline float GetHexRadius(float hexPx)
        {
            const float cos30 = std::sqrt(3.0f) * 0.5f;
            const float wMax = std::max(hexPx * static_cast<float>(FLARE_HEX_SPAN_MAX),
                                        static_cast<float>(FLARE_HEX_EDGE_FLOOR));
            return (static_cast<float>(FLARE_HEX_APOTHEM) + wMax) / cos30;
        }

        /// Bakes the table the shader reads as @c uGhosts: xyz is a ghost's
        /// final colour, w its distance along the sun axis.
        ///
        /// Both are pure functions of the ghost index and the config, so the
        /// shader was deriving the same ten values in every one of the
        /// viewport's fragments. Hoisting them is the same split the neon
        /// emission pre-pass is built on, one tier cheaper: one 160-byte
        /// std140 block, no texture and no pass. It also consumes ghostOffset,
        /// ghostColor and ghostTint entirely, which is why the shader no longer
        /// declares uniforms for them.
        ///
        /// WHY THIS SHIFTS THE LOOK SLIGHTLY, AND WHY THAT IS AN IMPROVEMENT
        ///   The distances come from the reference's `fract(sin(w) * 1000.0)`
        ///   hash, which is precision-chaotic. GLSL guarantees @c sin to only
        ///   about 2^-11, and multiplying by 1000 before taking the fractional
        ///   part turns that slack into a different value - so the hash never
        ///   had one answer, it had a per-driver answer. Computed here in
        ///   double the ten distances are the same on every GPU, which they
        ///   were not before; the price is that they no longer match what any
        ///   one GPU used to produce.
        ///
        ///   Measured against this machine's GPU they agree to about three
        ///   decimals, a sub-percent shift in ghost placement. Across the
        ///   demos' ghostSize range that lands as a max delta of 7 to 10 / 255
        ///   with under 0.02% of the frame past 8, on smooth gradients where it
        ///   is not visible. It is larger where a ghost's hex edge is sharpest:
        ///   at ghostSize 0 (degenerate, below what the sliders reach) the max
        ///   is 24 and 1.5% of the frame is past 8, because there the shift
        ///   moves a hard edge by a pixel rather than sliding a gradient.
        inline void BakeGhostTable(const LensFlareConfig &lensFlare, glm::vec4 *out)
        {
            /// Phase constants of the reference's procedural per-ghost palette,
            /// distance-modulated so no two ghosts read the same colour.
            constexpr float PALETTE_PHASE[3] = {0.44f, 0.24f, 0.2f};

            for (int i = 0; i < FLARE_GHOST_COUNT; i++)
            {
                const double scaled = std::sin(static_cast<double>(i) * 20.0) * 1000.0;
                const float hash = static_cast<float>(scaled - std::floor(scaled));
                const float dist = hash * 3.0f + 0.2f - 0.5f + lensFlare.ghostOffset;

                glm::vec3 color(0.0f);
                for (int k = 0; k < 3; k++)
                {
                    // GLSL mix(x, y, a) = x * (1 - a) + y * a, spelled out so
                    // the tint blend stays the shader's rather than glm's.
                    const float base = std::cos(PALETTE_PHASE[k] * 8.0f + dist * 4.0f) * 0.5f + 0.5f;
                    color[k] = base * (1.0f - lensFlare.ghostTint) +
                               lensFlare.ghostColor[k] * lensFlare.ghostTint;
                }

                out[i] = glm::vec4(color, dist);
            }
        }
    }

    bool LensFlareRenderer::Initialize()
    {
        if (!setupShaders())
        {
            LOG_E("Failed to compile/link LensFlareRenderer shaders.");
            return false;
        }
        setupGeometry();
        // mCurrentFlare is whatever the last OnConfigChanged left - the effect
        // calls it on registration, so by here it is usually the host's real
        // config rather than the defaults. Either way the block is filled from
        // this point on, and OnConfigChanged re-bakes it on every change to
        // the three fields it reads.
        bakeGhostBlock(mCurrentFlare);
        return true;
    }

    void LensFlareRenderer::Update(const FrameContext &ctx)
    {
        const double time = ctx.clockTime;
        // The rays' rotation, every frame, so a rate that moves while the
        // layer is off is integrated as it moved; drawFlare reads it again.
        mRotation.AdvanceCyclePhase(time, mCurrentFlare.rotationRate);
    }

    void LensFlareRenderer::RenderOffscreen(const FrameContext &ctx)
    {
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        const double time = ctx.clockTime;
        // A new frame. What Render reads of it is set below, and stays
        // "nothing to composite" on every early return.
        mFrame = FrameState{};
        mFrame.prepared = true;
        mFrame.viewport = glm::ivec2(viewportWidth, viewportHeight);

        // Only the scaled path draws offscreen: at 1.0 the flare draws straight
        // onto the caller's framebuffer, in Render. UsesScaledBuffer also says
        // no for a disabled layer.
        if (!UsesScaledBuffer(mCurrentFlare))
        {
            return;
        }
        const float scale = GetClampedFlareScale(mCurrentFlare);
        const glm::ivec2 target = GetFlareTargetSize(viewportWidth, viewportHeight, scale);

        // Nothing the pass reads has moved since the buffer was drawn: it
        // already holds this frame's flare, so Render blits it as it stands.
        // Byte-identical - the buffer is a pure function of FlareInputs, and
        // nothing else writes it. The common case is a still sun with the
        // rays not spinning (rotationRate 0, the default). No capture, no
        // bind, no draw: the caller's target is never left.
        FlareInputs inputs = getFlareInputs(target, scale, viewportWidth, viewportHeight, time);
        if (!mBypass && mScaledCache.drawn && mScaledCache.inputs == inputs && mScaledBuffer.IsValid())
        {
            mFrame.scaledReady = true;
            // The blend state a drawn frame leaves, so a reused one leaves the
            // same for the layers after it.
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            return;
        }
        // From here the buffer is being rewritten: until the draw below lands,
        // it describes nothing, whichever return is taken.
        mScaledCache.drawn = false;

        // The render target this renderer was handed - framebuffer AND
        // viewport, saved as a pair because this phase has to put both back.
        // The framebuffer is not always the window's: an offscreen frame
        // capture (@ref OffscreenCapture) binds a real FBO, so returning to 0
        // would redirect every later layer to the window. The pass puts back
        // the target the context names (RestoreTarget) rather than asking GL.

        // mScaledBuffer is a reduced-size copy of the viewport, so a host
        // scissor box - in the CALLER's window coordinates - lands on the
        // wrong texels of it. The clear and the flare draw would skip
        // everything outside the box, and the blit would then read the region
        // the box maps DOWN to, which is a different region again and one
        // nothing wrote this frame. See GLUtils::NoScissorScope. The host's
        // clip is back when this returns, before Render's blit - the one draw
        // in the caller's coordinates, so the one draw the box describes.
        GLUtils::NoScissorScope noScissor(true);

        // Resize destroys the attachment on its failure path, so a failure
        // leaves mScaledBuffer holding id 0 - and Bind would then bind the
        // CALLER'S framebuffer, with only Framebuffer::ClearBuffer's own
        // no-attachment guard standing between that and erasing everything
        // already drawn this frame (a clear is not clipped by the viewport).
        // Under an OffscreenCapture that target is the capture. Do not lean on
        // that guard - bail here. Nothing has been drawn and nothing bound, and
        // the only state touched so far is the scissor enable, which noScissor
        // puts back as this return unwinds - so returning leaves the frame
        // exactly as it was found, and Render composites nothing.
        if (!resizeScaledBuffer(target.x, target.y))
        {
            return;
        }
        // The format the buffer now has, which a fallback above may have just
        // changed: the draw and the key it is recorded under read the same.
        inputs.dither = scaledPassDithers();
        // Bind, then clear to transparent black. Keep the two adjacent:
        // ClearBuffer acts on whatever is BOUND, so the bind is its
        // precondition rather than a nicety - see Framebuffer::ClearBuffer,
        // which also carries the reason the clear touches no context state
        // (it used to save, overwrite and restore GL_COLOR_CLEAR_VALUE every
        // frame on this path). The scissor guard above is the other half of
        // making this clear land where it is meant to.
        mScaledBuffer.Bind();
        mScaledBuffer.ClearBuffer();

        // Premultiplied "over", as the blit composites it back - see Render.
        // Undithered into half float: the blit dithers once per destination
        // pixel (lens-flare-blit.frag).
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        // A reduced buffer is its own target: its fragments start at 0.
        drawFlare(target, scale, viewportWidth, viewportHeight, time, inputs.dither, glm::ivec2(0));

        // Back to the caller's target and viewport, both at once.
        RestoreTarget(ctx);
        mFrame.scaledReady = true;
        mScaledCache.drawn = true;
        mScaledCache.inputs = inputs;

        // The blend state this layer's Render leaves, for the layers that
        // composite before it.
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    void LensFlareRenderer::Render(const FrameContext &ctx)
    {
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        const double time = ctx.clockTime;
        if (!mCurrentFlare.enable)
        {
            mFrame.prepared = false;
            return;
        }

        // ONE schedule serves both resolution paths. `scaled` changes only
        // where the flare lands and whether the blit runs - not the blend
        // timeline, and not the uniforms, bar the two that say which
        // resolution is being drawn into.
        const float scale = GetClampedFlareScale(mCurrentFlare);
        // Past the enable return above, this is `scale < 1.0` - asked through
        // the shared predicate so it cannot disagree with the release gate in
        // OnConfigChanged about which configs want the buffer.
        const bool scaled = UsesScaledBuffer(mCurrentFlare);

        // The offscreen phase for this frame, if nothing ran it - a host that
        // drives the renderer without EdgeLightingEffect, which runs every
        // layer's RenderOffscreen before any layer's Render.
        if (scaled && (!mFrame.prepared || mFrame.viewport != glm::ivec2(viewportWidth, viewportHeight)))
        {
            RenderOffscreen(ctx);
        }
        const bool scaledReady = mFrame.scaledReady;
        mFrame.prepared = false;
        // The scaled buffer could not be allocated: nothing to composite, and
        // nothing touched.
        if (scaled && !scaledReady)
        {
            return;
        }

        // Premultiplied "over": alpha = brightest channel, so the flare
        // occludes cleanly under its cores and blends additively in the
        // low-brightness ghost wings. The same blend serves the draw into the
        // scaled buffer (RenderOffscreen) and the blit that composites it
        // back.
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        if (scaled)
        {
            // Composite. Bilinear upscaling of premultiplied alpha is
            // fringe-free; the blit reads the buffer and dithers its colour
            // once per destination pixel (lens-flare-blit.frag), over
            // whatever is on the target already. The host's scissor applies:
            // this is the one draw in the caller's coordinates.
            mBlitShader.Use();
            mBlit.mvp.Set(glm::mat4(1.0f));
            mScaledBuffer.BindTexture(0);
            mBlit.source.Set(0);
            mBlit.viewportSize.Set(glm::vec2(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight)));
            mVertexArray.DrawArrays(GL_TRIANGLES, 6);
            mBlitShader.Unuse();
        }
        else
        {
            // The direct path: straight onto the caller's framebuffer, at the
            // viewport's own size, under the host's clip - dithered, since
            // this is the write to the 8-bit target.
            drawFlare(GetFlareTargetSize(viewportWidth, viewportHeight, scale), scale, viewportWidth,
                      viewportHeight, time, true, ctx.viewportOrigin);
        }

        // Restore the default alpha blend state for any following renderers -
        // the same hand-back every other renderer does. The premultiplied mode
        // set above used to leak out of the effect entirely, when this layer
        // was registered last, and land on whatever the host drew next.
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    void LensFlareRenderer::OnConfigChanged(const Config &config)
    {
        // Almost nothing to derive here. Every value this renderer draws from
        // is read out of mCurrentFlare and mPrimaryGeometry, set below - the
        // per-frame calls are handed no Config, and the effect notifies this
        // call on every change before the frame that reads it. The support bounds (uBloomRadiusSq, uRingRadiusSq, uRingFloor,
        // uHexRadiusSq, uHexPx) are genuinely cheap enough to rebuild in
        // drawFlare - they are uniform setters, whose own last-value caching
        // skips the upload when they have not moved.
        //
        // The ghost table is the exception, and the difference is the
        // mechanism rather than the size: it reaches the shader through a UBO,
        // not a uniform, so no setter cache stood between a per-frame bake and
        // the buffer. (UniformBuffer::SetData compares bytes and does skip the
        // GL call, but only after the table has been rebuilt to compare.)
        // Baking it here instead reduces the per-frame cost to a bind.
        const bool ghostsDirty = !mGhostsBaked ||
                                 config.lensFlare.ghostOffset != mCurrentFlare.ghostOffset ||
                                 config.lensFlare.ghostColor != mCurrentFlare.ghostColor ||
                                 config.lensFlare.ghostTint != mCurrentFlare.ghostTint;

        mCurrentFlare = config.lensFlare;
        // The sun rides the perimeter of the primary rect: the only other thing
        // the draw reads from the Config.
        mPrimaryGeometry = config.GetPrimaryGeometry();

        // Gated on the three fields BakeGhostTable reads, not on the whole
        // sub-config: rotationRate, spread and the rest move constantly under
        // an animation and change nothing in this table.
        if (ghostsDirty)
        {
            bakeGhostBlock(mCurrentFlare);
        }

        // Give the scaled buffer back the moment this config stops wanting it -
        // the layer switched off, or the scale returned to 1.0. It is by far
        // the largest thing this renderer owns: at 1920x1080 and scale 0.5 it
        // is 4.1 MB of half-float colour attachment (2.1 MB in the RGBA8
        // fallback), against a 160-byte ghost block and
        // one fullscreen quad for everything else. Nothing freed it before, so
        // a host that ran the flare at a reduced scale and then turned it off
        // held that for the life of the effect.
        //
        // Cheap to get wrong in only one direction, and this is the safe one:
        // @ref RenderOffscreen re-Resizes before it binds, so a release of a buffer that
        // turns out to be wanted again costs one allocation on the next drawn
        // frame and nothing else. Resize's own early-out then keeps it
        // allocated for as long as the size and format hold.
        //
        // Here rather than in either phase because a pass must not be the thing
        // that deletes a framebuffer - see Framebuffer::Release on why the deletion
        // wants to be outside a pass. Pre-Initialize (AddRenderer calls this)
        // Release no-ops on the buffer it finds unallocated.
        if (!UsesScaledBuffer(mCurrentFlare))
        {
            mScaledBuffer.Release();
            // A released buffer holds nothing to reuse - nor does the one a
            // later Resize allocates in its place.
            mScaledCache = ScaledCache{};
        }
    }

    bool LensFlareRenderer::setupShaders()
    {
        // Its own blit, not the neon's, which has a rect's cuts to apply: this
        // one composites and dithers. See lens-flare-blit.frag.
        mBlitShader = ShaderProgram(ShaderSource::NEON_VERT_SRC,
                                    ShaderSource::LENS_FLARE_BLIT_FRAG_SRC,
                                    "LensFlareRenderer.Blit");
        mFlareShader = ShaderProgram(ShaderSource::LENS_FLARE_VERT_SRC,
                                     ShaderSource::LENS_FLARE_FRAG_SRC,
                                     "LensFlareRenderer.Flare");
        // Handles resolve once per link, on the program they belong to; a
        // program that failed to build gives null handles.
        mBlit = BlitUniforms{mBlitShader.Resolve<glm::mat4>("uMVP"),
                             mBlitShader.Resolve<int>("uSource"),
                             mBlitShader.Resolve<glm::vec2>("uViewportSize")};
        mFlare = FlareUniforms{mFlareShader.Resolve<glm::vec2>("uResolution"),
                               mFlareShader.Resolve<glm::vec2>("uSunPos"),
                               mFlareShader.Resolve<float>("uDither"),
                               mFlareShader.Resolve<glm::vec2>("uViewportOrigin"),
                               mFlareShader.Resolve<glm::vec4>("uSunColor"),
                               mFlareShader.Resolve<float>("uIntensity"),
                               mFlareShader.Resolve<float>("uSpread"),
                               mFlareShader.Resolve<float>("uGhostSpacing"),
                               mFlareShader.Resolve<float>("uGhostSize"),
                               mFlareShader.Resolve<float>("uBloomRadiusSq"),
                               mFlareShader.Resolve<float>("uRingRadiusSq"),
                               mFlareShader.Resolve<float>("uRingFloor"),
                               mFlareShader.Resolve<float>("uHexRadiusSq"),
                               mFlareShader.Resolve<float>("uHexPx"),
                               mFlareShader.Resolve<glm::vec2>("uFlareCenter"),
                               mFlareShader.Resolve<float>("uSize"),
                               mFlareShader.Resolve<float>("uRotation"),
                               mFlareShader.Resolve<float>("uRayDensity")};
        if (!mFlareShader.IsValid() || !mBlitShader.IsValid())
        {
            return false;
        }

        mFlareShader.SetUniformBlockBinding("GhostBlock", GHOST_BLOCK_BINDING);
        return true;
    }

    void LensFlareRenderer::setupGeometry()
    {
        // Static fullscreen NDC quad; shader shapes everything from
        // gl_FragCoord + uniforms, so the geometry never needs a rebuild.
        // clang-format off
        float ndc[] = {
            -1.0f,  1.0f,  -1.0f, -1.0f,   1.0f, -1.0f,
            -1.0f,  1.0f,   1.0f, -1.0f,   1.0f,  1.0f,
        };
        // clang-format on
        mVertexArray.SetVertexData(ndc, sizeof(ndc));
        mVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
    }

    bool LensFlareRenderer::resizeScaledBuffer(int width, int height)
    {
        // Walk SCALED_FORMATS from the last tier that allocated. A refused
        // format is never asked for again: Resize treats a format change as a
        // reallocation, and its failure path destroys what was there, so
        // re-asking every frame would churn the attachment - and the buffer is
        // released between uses, so it cannot remember the refusal itself.
        for (; mScaledFormat < SCALED_FORMAT_COUNT; ++mScaledFormat)
        {
            const ScaledFormat &f = SCALED_FORMATS[mScaledFormat];
            if (mScaledBuffer.Resize(width, height, f.internalFormat, f.format, f.type))
            {
                return true;
            }
            if (mScaledFormat + 1 < SCALED_FORMAT_COUNT)
            {
                LOG_E("LensFlareRenderer: %s reduced-scale target unavailable, falling back to %s. "
                      "The haze is rounded to 8 bits before the blit reads it.",
                      f.name, SCALED_FORMATS[mScaledFormat + 1].name);
            }
        }
        // Every candidate refused: stay on the last, the one most likely to
        // allocate on a later frame, rather than off the end of the list.
        mScaledFormat = SCALED_FORMAT_COUNT - 1;
        return false;
    }

    bool LensFlareRenderer::scaledPassDithers() const
    {
        return !SCALED_FORMATS[mScaledFormat].holdsSubLevels;
    }

    void LensFlareRenderer::bakeGhostBlock(const LensFlareConfig &flare)
    {
        GhostBlockData ghostBlock = {};
        BakeGhostTable(flare, ghostBlock.ghosts);
        mGhostBlock.SetData(&ghostBlock, sizeof(ghostBlock));
        mGhostsBaked = true;
    }

    void LensFlareRenderer::drawFlare(const glm::ivec2 &target, float scale, int viewportWidth, int viewportHeight,
                                      double time, bool dither, const glm::ivec2 &viewportOrigin)
    {
        const LensFlareConfig &flare = mCurrentFlare;
        mFlareShader.Use();

        // The only two scale-dependent uniforms in the whole program. The
        // shader normalises everything by uResolution, so handing it the
        // buffer size reproduces the identical flare at lower resolution; the
        // sun rides the perimeter in full-res gl_FragCoord space, so it scales
        // into the buffer by the same factor. Both are identities at 1.0,
        // which is what keeps the direct path bit-identical to the
        // single-pass renderer this replaced.
        const glm::vec2 resolution(static_cast<float>(target.x), static_cast<float>(target.y));

        mFlare.resolution.Set(resolution);
        mFlare.sunPos.Set(getSunPosition(scale, viewportWidth, viewportHeight));
        // The third uniform the paths differ in, and not one that shapes the
        // light: whether this pass writes an 8-bit target and dithers it.
        mFlare.dither.Set(dither ? 1.0f : 0.0f);
        mFlare.viewportOrigin.Set(glm::vec2(viewportOrigin));
        mFlare.sunColor.Set(flare.color);
        mFlare.intensity.Set(flare.intensity);
        mFlare.spread.Set(flare.spread);
        mFlare.ghostSpacing.Set(flare.ghostSpacing);
        mFlare.ghostSize.Set(flare.ghostSize);

        // ghostOffset / ghostColor / ghostTint reach the shader only through
        // this block, so there are no uniforms of their own to set. The bake
        // itself has moved to OnConfigChanged - it is a pure function of those
        // three fields, so running it here meant re-deriving the same table
        // every frame of every flare. Only the bind is per-frame, because the
        // binding point is global context state rather than something this
        // renderer can assume it still owns.
        mGhostBlock.BindBase(GHOST_BLOCK_BINDING);

        // Support bounds for the three compactly-supported ghost terms, so the
        // shader can skip each where it is provably zero. All are pure
        // functions of ghostSize and the height of the target drawn into
        // (the scaled buffer below 1.0), which makes them exactly the kind of
        // work that belongs here rather than in every one of the viewport's
        // fragments - the same split the neon emission pre-pass is built on.
        // The radii go up squared, so the shader's gates are a dot product
        // each. A degenerate ghostSize's FLT_MAX bloom radius squares to +inf,
        // which keeps that gate open as meant.
        const float bloomRadius = GetGhostBloomRadius(flare.ghostSize);
        const float ringRadius = GetGhostRingRadius(flare.ghostSize);
        const float hexPx = GetHexPixelStep(resolution.y);
        const float hexRadius = GetHexRadius(hexPx);
        mFlare.bloomRadiusSq.Set(bloomRadius * bloomRadius);
        mFlare.ringRadiusSq.Set(ringRadius * ringRadius);
        mFlare.ringFloor.Set(GetGhostRingFloor(flare.ghostSize));
        mFlare.hexRadiusSq.Set(hexRadius * hexRadius);
        mFlare.hexPx.Set(hexPx);
        mFlare.flareCenter.Set(flare.flareCenter);
        mFlare.size.Set(flare.size);

        // The rays' spin, in turns reduced to one turn in double before it
        // becomes a float angle: the shader reads it only through
        // mod(a, 2 PI) and sin(a * N / 2) with N whole, both periodic in a
        // turn, so the wrap is seamless - and an absolute time * rate in a
        // float stops turning after a few days of uptime. The rate
        // integrated rather than multiplied by the time (mRotation): animated,
        // time * rate spun the rays faster the longer the clock had run.
        constexpr float TWO_PI = 6.28318530717958647692f;
        mFlare.rotation.Set(getRotationTurns(time) * TWO_PI);
        // Quantise the [0, 1] density into an integer slot count for the
        // shader; the shader needs an integer so `abs(sin(a * N/2))` closes
        // cleanly at 2 PI. MAX_RAY_SLOTS caps the top of the range so
        // extreme densities stay artist-friendly (rays too thin to see).
        constexpr int MAX_RAY_SLOTS = 80;
        float clampedDensity = std::clamp(flare.rayDensity, 0.0f, 1.0f);
        int slots = std::max(1, static_cast<int>(std::round(clampedDensity * MAX_RAY_SLOTS)));
        mFlare.rayDensity.Set(static_cast<float>(slots));

        mVertexArray.DrawArrays(GL_TRIANGLES, 6);

        mFlareShader.Unuse();
    }

    glm::vec2 LensFlareRenderer::getSunPosition(float scale, int viewportWidth, int viewportHeight) const
    {
        return GeometryUtils::GetSunFragPosition(mCurrentFlare, mPrimaryGeometry, viewportWidth, viewportHeight) *
               scale;
    }

    float LensFlareRenderer::getRotationTurns(double time)
    {
        return mRotation.AdvanceCyclePhase(time, mCurrentFlare.rotationRate);
    }

    LensFlareRenderer::FlareInputs LensFlareRenderer::getFlareInputs(const glm::ivec2 &target, float scale,
                                                                     int viewportWidth, int viewportHeight,
                                                                     double time)
    {
        FlareInputs inputs;
        inputs.flare = mCurrentFlare;
        inputs.target = target;
        inputs.sunPos = getSunPosition(scale, viewportWidth, viewportHeight);
        inputs.rotationTurns = getRotationTurns(time);
        inputs.ghostVersion = mGhostBlock.GetVersion();
        inputs.dither = scaledPassDithers();
        return inputs;
    }

} // namespace EdgeLighting
