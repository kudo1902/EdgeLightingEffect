#include "renderer/lens-flare/lens-flare-renderer.h"
#include "gl/gl-state-scope.h"
#include "renderer/lens-flare/lens-flare-key.h"
#include "renderer/lens-flare/lens-flare-tuning.h"
#include "animation/clock.h"
#include "shaders.h"
#include "util/geometry-utils.h"
#include "util/log-util.h"
#include "gl/gl-utils.h"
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

        /// std140 binding point for GhostBlock. Binding points are context state
        /// rather than per-program, so it is one no other renderer uses.
        constexpr GLuint GHOST_BLOCK_BINDING = 3;

        /// @c mScaled is half float with an RGBA8 fallback (the shared list,
        /// ScaledTarget::DefaultFormats). The haze lights the whole frame in
        /// gradients that cross one 8-bit level every 20 to 600 px: RGBA8 rounds
        /// them to plateaus no later noise can recover. Half float keeps them, and
        /// lens-flare-blit.frag dithers once per destination pixel. On the fallback
        /// the pass dithers into the buffer too (@c uDither).
        ///
        /// Notes: docs/design/source-notes.md, "The flare's buffer format".

        /// CPU mirror of the shader's GhostBlock. std140 gives a vec4 array a
        /// 16-byte stride, glm::vec4's own size, so no padding is needed.
        typedef struct GhostBlockData
        {
            glm::vec4 ghosts[FLARE_GHOST_COUNT];
        } GhostBlockData;

        static_assert(sizeof(GhostBlockData) == FLARE_GHOST_COUNT * 16,
                      "GhostBlockData must match the shader's std140 layout");

        /// @c LensFlareConfig::resolutionScale clamped to (0, 1]. Above 1.0 is
        /// refused: the knob exists to shade FEWER fragments, and 2.0 would
        /// allocate a buffer four times the viewport.
        inline float GetClampedFlareScale(const LensFlareConfig &flare)
        {
            return std::clamp(flare.resolutionScale, MIN_FLARE_RESOLUTION_SCALE, 1.0f);
        }

        /// Whether this config gives @c mScaled anything to do.
        ///
        /// ONE predicate for the questions that have to agree: whether
        /// LensFlareRenderer::RenderOffscreen has a pass to draw, which path
        /// LensFlareRenderer::Render composites, and whether
        /// @ref LensFlareRenderer::OnConfigChanged may free the buffer.
        inline bool UsesScaledBuffer(const LensFlareConfig &flare)
        {
            return flare.enable && GetClampedFlareScale(flare) < 1.0f;
        }

        /// Radius outside which a ghost's bloom term is exactly zero, for
        /// @c uBloomRadiusSq. Derivation and shared constants: lens-flare-tuning.h.
        ///
        /// A non-positive @p ghostSize has no bound (the shader's pow stops
        /// decreasing), so the largest finite float keeps the gate open there.
        inline float GetGhostBloomRadius(float ghostSize)
        {
            if (ghostSize <= 0.0f)
            {
                return std::numeric_limits<float>::max();
            }

            return std::pow(static_cast<float>(FLARE_BLOOM_CUT),
                            1.0f / (ghostSize * static_cast<float>(FLARE_BLOOM_EXP)));
        }

        /// Lower bound on what @c sin(l * 30) must clear before a ghost's ring term
        /// can be non-zero, for @c uRingFloor. Derivation: lens-flare-tuning.h.
        ///
        /// The max() keeps the base of the pow non-negative. For a small ghostSize
        /// the floor then collapses to -FLARE_RING_BIAS, which only keeps the gate
        /// open.
        inline float GetGhostRingFloor(float ghostSize)
        {
            const float lMin = std::max(ghostSize * static_cast<float>(FLARE_RING_L_BIAS) -
                                            static_cast<float>(FLARE_RING_SHIFT),
                                        0.0f);

            return std::pow(lMin, static_cast<float>(FLARE_RING_EXP)) -
                   static_cast<float>(FLARE_RING_BIAS);
        }

        /// Radius outside which a ghost's ring term is exactly zero, for
        /// @c uRingRadiusSq. Derivation: lens-flare-tuning.h. Zero past ghostSize
        /// ~2.68, where no ring is drawn; for a small or negative one the bound
        /// only grows.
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

        /// Bakes the table the shader reads as @c uGhosts: xyz is a ghost's final
        /// colour, w its distance along the sun axis. Both are pure functions of
        /// the ghost index and the config, so they are CPU work rather than every
        /// fragment's; ghostOffset, ghostColor and ghostTint reach the shader only
        /// through it.
        ///
        /// The distances come from a `fract(sin(w) * 1000.0)` hash. In double it
        /// gives every GPU the same ten values, which GLSL's @c sin does not.
        ///
        /// Notes: docs/design/source-notes.md, "The ghost table and its hash".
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
        // mCurrentFlare is whatever the last OnConfigChanged left, usually the
        // host's real config: the effect calls it on registration.
        bakeGhostBlock(mCurrentFlare);
        mInitialized = true;
        return true;
    }

    void LensFlareRenderer::OnContextLost()
    {
        // The buffer and the ghost block are gone, so the reuse key and the "baked"
        // flag that describe them go too. Initialize (the restore) builds them
        // again.
        mScaled.Invalidate();
        mScaled->ForgetFormatTier();
        mScaled->MarkNotReady();
        mFrame = ScaledFrame{};
        mGhostsBaked = false;
        mInitialized = false;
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
        mFrame = ScaledFrame{};
        mFrame.Begin(glm::ivec2(viewportWidth, viewportHeight));

        // Only the scaled path draws offscreen: at 1.0 the flare draws straight
        // onto the caller's framebuffer, in Render.
        if (!UsesScaledBuffer(mCurrentFlare))
        {
            return;
        }
        const float scale = GetClampedFlareScale(mCurrentFlare);
        const glm::ivec2 target = ScaledTarget::SizeFor(glm::ivec2(viewportWidth, viewportHeight), scale);

        // Nothing the pass reads has moved since the buffer was drawn
        // (makeFlareKey), so Render blits it as it stands. The common case is a
        // still sun with the rays not spinning.
        const glm::vec2 sunPos = getSunPosition(scale, viewportWidth, viewportHeight);
        const float rotationTurns = getRotationTurns(time);
        if (mScaled.Reusable(makeFlareKey(target, sunPos, rotationTurns, !mScaled.HoldsSubLevels()), mBypass))
        {
            mFrame.scaledReady = true;
            return;
        }
        // Both the framebuffer and the viewport go back to the context's
        // (RestoreTarget): the caller's target is not always the window's.

        // A host scissor box is in the CALLER's coordinates and means nothing on
        // the reduced buffer. Begin applies PipelineState::Opaque, scissor off, and
        // the draw below keeps it off; Render's blit takes the clip.
        GLStateScope glScope = EnterGLState(ctx);
        GLState &gl = glScope.Get();

        // Begin sizes, binds and clears to transparent black, and forgets the key
        // until the draw below lands. On a failure the buffer has no attachment,
        // and binding it would bind the CALLER's framebuffer, so bail: Render
        // composites nothing.
        if (!mScaled.Begin(gl, target))
        {
            return;
        }
        // The format the buffer now has, which a fallback above may have just
        // changed: the draw and the key it is recorded under read the same.
        const bool dither = !mScaled.HoldsSubLevels();

        // Premultiplied "over", as the blit composites it back - see Render.
        // Undithered into half float: the blit dithers once per destination
        // pixel (lens-flare-blit.frag).
        gl.Apply(PipelineState::PremultipliedOver());
        // A reduced buffer is its own target: its fragments start at 0.
        drawFlare(target, scale, viewportWidth, viewportHeight, time, dither, glm::ivec2(0));

        // Back to the caller's target and viewport, both at once.
        RestoreTarget(ctx);
        mFrame.scaledReady = true;
        mScaled.Commit(makeFlareKey(target, sunPos, rotationTurns, dither));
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

        // ONE schedule for both resolution paths: `scaled` changes only where the
        // flare lands and whether the blit runs.
        const float scale = GetClampedFlareScale(mCurrentFlare);
        // Asked through the shared predicate, so it cannot disagree with the
        // release gate in OnConfigChanged.
        const bool scaled = UsesScaledBuffer(mCurrentFlare);

        // The offscreen phase for this frame, if nothing ran it: a host that drives
        // the renderer without EdgeLightingEffect.
        if (scaled && mFrame.NeedsPrepare(glm::ivec2(viewportWidth, viewportHeight)))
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

        // Premultiplied "over", alpha = brightest channel: the flare occludes under
        // its cores and blends additively in the dim ghost wings. Under the host's
        // clip: the blit and the direct path's draw are the draws in the caller's
        // coordinates.
        GLStateScope glScope = EnterGLState(ctx);
        GLState &gl = glScope.Get();
        gl.Apply(gl.OnCaller(PipelineState::PremultipliedOver()));

        if (scaled)
        {
            // Composite: a bilinear read, its colour dithered once per destination
            // pixel (lens-flare-blit.frag).
            mBlitShader.Use();
            mBlit.mvp.Set(glm::mat4(1.0f));
            mScaled->BindTexture(0);
            mBlit.source.Set(0);
            mBlit.viewportSize.Set(glm::vec2(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight)));
            mVertexArray.DrawArrays(GL_TRIANGLES, 6);
            mBlitShader.Unuse();
        }
        else
        {
            // The direct path: onto the caller's framebuffer, dithered, since this
            // is the write to the 8-bit target.
            drawFlare(ScaledTarget::SizeFor(glm::ivec2(viewportWidth, viewportHeight), scale), scale, viewportWidth,
                      viewportHeight, time, true, ctx.viewportOrigin);
        }
    }

    void LensFlareRenderer::OnConfigChanged(const Config &config)
    {
        // Only the ghost table is derived here. The support bounds are cheap enough
        // for drawFlare, where a uniform handle skips an unchanged value; the table
        // goes through a UBO, so a bake per frame would be work.
        const bool ghostsDirty = !mGhostsBaked ||
                                 config.lensFlare.ghostOffset != mCurrentFlare.ghostOffset ||
                                 config.lensFlare.ghostColor != mCurrentFlare.ghostColor ||
                                 config.lensFlare.ghostTint != mCurrentFlare.ghostTint;

        mCurrentFlare = config.lensFlare;
        // The sun rides the perimeter of the shape it follows, and a shape that is
        // off hides the layer.
        bool dangling = false;
        const Shape &shape = config.ResolveShape(config.lensFlare.followShape, &dangling);
        mShapeGeometry = shape.geometry;
        mCurrentFlare.enable = config.lensFlare.enable && shape.enable;
        if (dangling != mLoggedDangling)
        {
            if (dangling)
            {
                LOG_W("LensFlareRenderer: followShape %u names no shape - following the first shape.",
                      config.lensFlare.followShape);
            }
            mLoggedDangling = dangling;
        }

        // Gated on the three fields BakeGhostTable reads: the others move
        // constantly under an animation. Not before Initialize, since the host may
        // not have loaded glad and the block is a GL buffer.
        if (ghostsDirty && mInitialized)
        {
            bakeGhostBlock(mCurrentFlare);
        }

        // Give the scaled buffer back as soon as the config stops asking for it: it
        // is by far the largest thing this renderer owns (4.1 MB at 1080p and 0.5).
        // Here, because a pass must not delete a framebuffer; RenderOffscreen
        // resizes before it binds, so a release too many costs one allocation.
        if (!UsesScaledBuffer(mCurrentFlare))
        {
            // A released buffer holds nothing to reuse - nor does the one a
            // later Begin allocates in its place (Release forgets the key).
            mScaled.Release();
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
        // Static fullscreen NDC quad; the shader shapes everything from
        // gl_FragCoord and uniforms.
        // clang-format off
        float ndc[] = {
            -1.0f,  1.0f,  -1.0f, -1.0f,   1.0f, -1.0f,
            -1.0f,  1.0f,   1.0f, -1.0f,   1.0f,  1.0f,
        };
        // clang-format on
        mVertexArray.SetVertexData(ndc, sizeof(ndc));
        mVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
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

        // The two uniforms that depend on the scale. The shader normalises
        // everything by uResolution, so the buffer's size reproduces the same flare
        // at a lower resolution, and the sun's position scales with it.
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

        // The bake is OnConfigChanged's. The bind is per frame, because the binding
        // point is global context state.
        mGhostBlock.BindBase(GHOST_BLOCK_BINDING);

        // Support bounds for the three compactly supported ghost terms, so the
        // shader can skip each where it is exactly zero. Squared, so each gate is a
        // dot product. A degenerate ghostSize's FLT_MAX squares to +inf, which
        // keeps that gate open as meant.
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

        // The rays' spin, wrapped to one turn in double before it becomes a float
        // angle: the shader is periodic in a turn, so the wrap is seamless. The
        // rate is integrated (mRotation), never multiplied by the time.
        constexpr float TWO_PI = 6.28318530717958647692f;
        mFlare.rotation.Set(getRotationTurns(time) * TWO_PI);
        // Quantise the [0, 1] density into an integer slot count, so `abs(sin(a *
        // N/2))` closes cleanly at 2 PI. MAX_RAY_SLOTS caps it before the rays get
        // too thin to see.
        constexpr int MAX_RAY_SLOTS = 80;
        float clampedDensity = std::clamp(flare.rayDensity, 0.0f, 1.0f);
        int slots = std::max(1, static_cast<int>(std::round(clampedDensity * MAX_RAY_SLOTS)));
        mFlare.rayDensity.Set(static_cast<float>(slots));

        mVertexArray.DrawArrays(GL_TRIANGLES, 6);

        mFlareShader.Unuse();
    }

    glm::vec2 LensFlareRenderer::getSunPosition(float scale, int viewportWidth, int viewportHeight) const
    {
        return GeometryUtils::GetSunFragPosition(mCurrentFlare, mShapeGeometry, viewportWidth, viewportHeight) *
               scale;
    }

    float LensFlareRenderer::getRotationTurns(double time)
    {
        return mRotation.AdvanceCyclePhase(time, mCurrentFlare.rotationRate);
    }

    PassKey LensFlareRenderer::makeFlareKey(const glm::ivec2 &target, const glm::vec2 &sunPos, float rotationTurns,
                                            bool dither) const
    {
        PassKey key;
        // The whole LensFlareConfig (AppendLensFlareConfig, held to the field
        // table by tests/lens-flare-key-test.cpp): every uniform but the ones
        // below is a function of it alone.
        const LensFlareConfig &flare = mCurrentFlare;
        AppendLensFlareConfig(key, flare);
        // What is not a function of the config: uResolution, uSunPos, uRotation,
        // the ghost block's contents, and uDither, which the buffer's format
        // decides.
        key.Add(target);
        key.Add(sunPos);
        key.Add(rotationTurns);
        key.Add(mGhostBlock.GetStamp());
        key.Add(static_cast<uint32_t>(dither ? 1u : 0u));
        return key;
    }

} // namespace EdgeLighting
