#include "renderer/spotlight/spotlight-renderer.h"
#include "gl/gl-state-scope.h"
#include "renderer/spotlight/spotlight-tuning.h"
#include "util/log-util.h"
#include "gl/gl-utils.h"
#include "shaders.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace EdgeLighting
{
    namespace
    {
        // StripVertex and its packing static_assert are in the header, beside
        // mStripVerts.

        constexpr int VERTS_PER_LAMP = SPOT_STRIP_SEGMENTS * 6;
        constexpr int MAX_VERTS = SPOT_MAX_LAMPS * VERTS_PER_LAMP;
        constexpr float DEG_TO_RAD = 3.14159265358979323846f / 180.0f;

        /// Floor under SpotlightConfig::resolutionScale: below it the blit reads so
        /// few texels that the light turns to blocks.
        constexpr float MIN_RESOLUTION_SCALE = 0.125f;

        /// @c mScaled is half float with an RGBA8 fallback (the shared list,
        /// ScaledTarget::DefaultFormats). The spotlight's tail crosses one 8-bit
        /// level every 13 to 50 px, so an RGBA8 buffer rounds it to plateaus the
        /// blit then shows as blocky contours. Half float keeps the tail, and
        /// spotlight-blit.frag dithers once per destination pixel. On the fallback
        /// spotlight.frag dithers into the buffer too (@c uDither).
        ///
        /// The lamps are SCREENED into this buffer, so its format has to be
        /// blendable as well as renderable.
        ///
        /// Notes: docs/design/source-notes.md, "The scaled buffer's format".

        /// Whether any lamp this pass will actually DRAW honours the clip area;
        /// gates the resolution scale (@ref GetClampedSpotScale).
        ///
        /// The same `enable && intensity > 0` test
        /// @ref SpotlightRenderer::buildStrips counts with. A lamp only its black tint
        /// switches off counts here too, which costs the scale and nothing else.
        /// Entries past @c SPOT_MAX_LAMPS never reach the VBO, so they do not
        /// count.
        bool HasClippedLamp(const SpotlightConfig &spotlight)
        {
            const int lampCount = std::min(static_cast<int>(spotlight.lamps.size()),
                                           static_cast<int>(SPOT_MAX_LAMPS));
            for (int i = 0; i < lampCount; i++)
            {
                const SpotLight &lamp = spotlight.lamps[static_cast<size_t>(i)];
                if (lamp.clipped && lamp.enable && lamp.intensity > 0.0f)
                {
                    return true;
                }
            }
            return false;
        }

        /// @c SpotlightConfig::resolutionScale clamped to (0, 1], and PINNED to 1.0
        /// while any drawn lamp is clipped.
        ///
        /// The clip is a mask per fragment, so a reduced buffer resolves its edge
        /// at that buffer's texel pitch and the blit smears it: the boundary moves
        /// by up to a pixel and light leaks past it. The neon applies its cut in
        /// the full-res blit instead, which does not work here:
        /// @c SpotLight::clipped is per lamp and the buffer holds every lamp's light
        /// summed.
        ///
        /// @ref SpotlightRenderer::OnConfigChanged logs the transition, so the
        /// host's setting is never overridden in silence.
        ///
        /// Notes: docs/design/source-notes.md, "Why a clipped lamp pins the scale
        /// to 1.0".
        float GetClampedSpotScale(const SpotlightConfig &spotlight)
        {
            if (HasClippedLamp(spotlight))
            {
                return 1.0f;
            }

            return std::min(std::max(spotlight.resolutionScale, MIN_RESOLUTION_SCALE), 1.0f);
        }

        /// Whether this config gives @c mScaled anything to do.
        ///
        /// ONE predicate for two questions that have to agree: which path Render
        /// takes, and whether OnConfigChanged may release the buffer. It goes
        /// through @ref GetClampedSpotScale, so opting a lamp into the clip hands
        /// the buffer back too.
        bool UsesScaledBuffer(const SpotlightConfig &spotlight)
        {
            return spotlight.enable && GetClampedSpotScale(spotlight) < 1.0f;
        }

        // The spotlight's blend, PipelineState::Screen(): colour and alpha alike
        // are `dst + src * (1 - dst)`. One preset, because three draws take it: the
        // lamps onto the caller's framebuffer at 1.0, the lamps into the scaled
        // buffer, and that buffer onto the framebuffer.
        //
        // A screen and not an add: spotlight.frag's highlight shoulder keeps ONE
        // lamp under 1.0 and cannot see the others, so an add clipped two crossing
        // beams to a flat white disc. It is symmetric and associative, so neither
        // the lamp order nor the scaled path's intermediate buffer changes the
        // composite.
        //
        // The coverage alpha has to be written: a compositor or a video plane that
        // blends the surface by alpha would otherwise drop the whole layer.
        //
        // (1 - dst) is a weight only while the destination is in [0, 1]: on a
        // host's FLOAT framebuffer holding values above 1 the layer would subtract
        // light.
        //
        // Notes: docs/design/source-notes.md, "The spotlight's blend".

        /// Sub-samples per half-interval when widening a strip sample to the
        /// support's maximum over the span its chords cover. It buys a tighter
        /// guarantee, not a different image, and it is most of buildStrips'
        /// arithmetic (208 SupportAt calls per lamp at 8): the first thing to lower
        /// if the solve ever shows up in a profile.
        constexpr int WIDEN_SUBSAMPLES = 8;

        /// Blackbody colour anchors, linearly interpolated between. Free to change:
        /// the strip solve reads the brightest channel of whatever colour comes out
        /// (@c LampSolve::solveIntensity).
        typedef struct KelvinAnchor
        {
            float k, r, g, b;
        } KelvinAnchor;

        constexpr KelvinAnchor KELVIN_TABLE[] = {
            {1800.0f, 1.00f, 0.55f, 0.22f},
            {2400.0f, 1.00f, 0.65f, 0.34f},
            {2700.0f, 1.00f, 0.71f, 0.43f},
            {3200.0f, 1.00f, 0.79f, 0.58f},
            {4000.0f, 1.00f, 0.87f, 0.75f},
            {5000.0f, 1.00f, 0.94f, 0.90f},
            {6500.0f, 1.00f, 1.00f, 1.00f},
            {8000.0f, 0.91f, 0.95f, 1.00f},
        };

        constexpr int KELVIN_COUNT = static_cast<int>(sizeof(KELVIN_TABLE) / sizeof(KELVIN_TABLE[0]));

        glm::vec3 KelvinToRgb(float kelvin)
        {
            if (kelvin <= KELVIN_TABLE[0].k)
            {
                return glm::vec3(KELVIN_TABLE[0].r, KELVIN_TABLE[0].g, KELVIN_TABLE[0].b);
            }

            for (int i = 1; i < KELVIN_COUNT; i++)
            {
                if (kelvin > KELVIN_TABLE[i].k)
                {
                    continue;
                }

                const KelvinAnchor &a = KELVIN_TABLE[i - 1];
                const KelvinAnchor &b = KELVIN_TABLE[i];
                const float t = (kelvin - a.k) / (b.k - a.k);
                return glm::vec3(a.r + (b.r - a.r) * t,
                                 a.g + (b.g - a.g) * t,
                                 a.b + (b.b - a.b) * t);
            }

            const KelvinAnchor &last = KELVIN_TABLE[KELVIN_COUNT - 1];
            return glm::vec3(last.r, last.g, last.b);
        }

        /// Everything the solve and the upload need, derived once per lamp.
        typedef struct LampSolve
        {
            float tanHalf;       ///< tan(beamAngle / 2)
            float throwLength;   ///< SpotLight::throwLength, floored
            float spreadFalloff; ///< SpotLight::spreadFalloff, clamped to [0, 2]
            float softK;         ///< gaussian exponent across the beam
            float apertureWidth; ///< SpotLight::apertureWidth, floored
            float intensity;
            float bloom;
            float bloomRadius;
            float bloomWindow;     ///< Where spotlight.frag's window closes.
            float bloomReach;      ///< Where the bloom actually stops mattering:
                                   ///< min(@ref bloomWindow, the inverse-square
                                   ///< core's own visibility limit).
            float visibilityFloor; ///< This lamp's share of the half-step budget.
            /// @c intensity scaled by the BRIGHTEST channel of @c color: what the
            /// geometry bounds read, while only the shader reads @c intensity. See
            /// the note in @ref DeriveLamp.
            float solveIntensity;
            glm::vec3 color;
        } LampSolve;

        /// Half-width of the CONE's support at @p a, in the lamp's frame, or 0
        /// where the cone cannot reach the visibility floor.
        ///
        /// Inverts spotlight.frag's falloff: solves
        ///
        ///   solveIntensity * exp(-a / throwLength)
        ///       * (apertureWidth / halfW)^spreadFalloff
        ///       * exp(-lat^2 * softK)
        ///       >= SPOT_VISIBILITY_FLOOR
        ///
        /// for lat, by taking logs. The shader's near-end `smoothstep` is not
        /// inverted: it only ever REDUCES the term.
        float SolveConeAcross(const LampSolve &s, float a)
        {
            const float alongPos = std::max(a, 0.0f);
            const float halfW = s.apertureWidth + alongPos * s.tanHalf;
            const float headroom = std::log(s.solveIntensity) - std::log(s.visibilityFloor) -
                                   alongPos / s.throwLength -
                                   s.spreadFalloff * std::log(halfW / s.apertureWidth);
            if (headroom <= 0.0f)
            {
                return 0.0f;
            }

            return std::sqrt(headroom / s.softK) * halfW;
        }

        /// Furthest the cone reaches along its axis.
        ///
        /// @ref SolveConeAcross's headroom strictly decreases with @c a for a >= 0,
        /// so the crossing is a bisection, bracketed by doubling from the throw
        /// length. That holds for any @c SpotLight::spreadFalloff >= 0, which the
        /// clamp in @ref DeriveLamp ensures. The hard cap is the backstop for a low
        /// exponent at a long throw, whose reach can be tens of thousands of px.
        float SolveConeReach(const LampSolve &s)
        {
            if (SolveConeAcross(s, 0.0f) <= 0.0f)
            {
                return 0.0f;
            }

            float hi = s.throwLength;
            while (hi < 1.0e5f && SolveConeAcross(s, hi) > 0.0f)
            {
                hi *= 2.0f;
            }

            float lo = 0.0f;
            while (hi - lo > 1.0f)
            {
                const float mid = (lo + hi) * 0.5f;
                if (SolveConeAcross(s, mid) > 0.0f)
                {
                    lo = mid;
                }
                else
                {
                    hi = mid;
                }
            }

            return hi;
        }

        /// Half-width of the WHOLE support at @p a: the cone, UNIONED with the
        /// aperture bloom's disc, plus a 1 px rasterisation margin.
        ///
        /// A union, although spotlight.frag ADDS the two terms: where the cone's
        /// edge crosses the bloom's disc, two terms just under the floor can add to
        /// just above it. The margin and the bloom's window reaching exactly zero
        /// cover that, so the tighter floor/2 bound is not worth its geometry.
        ///
        /// Notes: docs/design/source-notes.md, "The strip bound: a union, not a
        /// sum".
        float SupportAt(const LampSolve &s, float a)
        {
            float c = SolveConeAcross(s, a);
            if (s.bloomReach > 0.0f && std::fabs(a) < s.bloomReach)
            {
                c = std::max(c, std::sqrt(s.bloomReach * s.bloomReach - a * a));
            }
            return c + 1.0f;
        }

        /// Build the per-lamp derived values, or report the lamp draws nothing.
        ///
        /// @p visibilityFloor is this lamp's share of the half-8-bit-step budget
        /// (SPOT_VISIBILITY_FLOOR), so the whole rig's clipped remainder stays
        /// under one half step.
        bool DeriveLamp(const SpotLight &lamp, float visibilityFloor, LampSolve &out)
        {
            if (!lamp.enable || lamp.intensity <= 0.0f)
            {
                return false;
            }

            // Clamped to 170 so the half-angle stays at or under 85, where tan is
            // still a useful number: a "cone" at 180 degrees is a half-plane.
            const float beam = std::min(std::max(lamp.beamAngle, 0.0f), 170.0f);
            out.tanHalf = std::max(std::tan(beam * 0.5f * DEG_TO_RAD), 0.0f);
            out.throwLength = std::max(lamp.throwLength, static_cast<float>(SPOT_MIN_THROW));
            // [0, 2]. The LOWER bound is the load-bearing one: a negative exponent
            // makes the cone brighten along its own axis, and SolveConeReach would
            // find no crossing to stop the strip at.
            out.spreadFalloff = std::min(std::max(lamp.spreadFalloff, 0.0f), 2.0f);
            out.apertureWidth = std::max(lamp.apertureWidth, static_cast<float>(SPOT_MIN_APERTURE));
            out.intensity = lamp.intensity;
            out.bloom = std::max(lamp.bloom, 0.0f);
            out.bloomRadius = std::max(lamp.bloomRadius, 1.0f);
            out.color = KelvinToRgb(lamp.colorTemp) * lamp.tint;
            out.visibilityFloor = visibilityFloor;

            // The shader writes `color * intensity * (cone + bloom)` and the solve
            // bounds a scalar, so the scalar carries the brightest channel: exact
            // for the channel that reaches furthest, conservative for the others,
            // whatever the colour. Without it a tint above 1 would CLIP that
            // channel at the strip's edge.
            const float maxChannel = std::max(std::max(out.color.r, out.color.g), out.color.b);
            out.solveIntensity = out.intensity * maxChannel;

            // A black tint is as much an off switch as intensity 0, and has to be
            // caught before the solve takes its log.
            if (out.solveIntensity <= 0.0f)
            {
                return false;
            }

            const float softness = std::min(std::max(lamp.softness, 0.0f), 1.0f);
            out.softK = static_cast<float>(SPOT_SOFT_MIN) +
                        (1.0f - softness) *
                            static_cast<float>(SPOT_SOFT_MAX - SPOT_SOFT_MIN);

            out.bloomWindow = out.bloomRadius * static_cast<float>(SPOT_BLOOM_WINDOW_OUTER);

            // The TIGHTER of two bounds: where spotlight.frag's window closes, and
            // where the inverse-square core drops under the visibility floor,
            //   intensity * bloom * r^2 / (d^2 + r^2) = floor
            // solved for d. For this term only; SupportAt has the note on where it
            // meets the cone's.
            out.bloomReach = 0.0f;
            const float peak = out.solveIntensity * out.bloom;
            if (peak > out.visibilityFloor)
            {
                const float ratio = peak / out.visibilityFloor - 1.0f;
                const float visible = out.bloomRadius * std::sqrt(std::max(ratio, 0.0f));
                out.bloomReach = std::min(out.bloomWindow, visible);
            }

            return true;
        }

        /// @c ClipArea resolved into the form the shader uniforms and the strip
        /// solve want: a CENTRED box with a clamped radius. Shared across the rig;
        /// the only per-lamp part of the clip is @c SpotLight::clipped.
        typedef struct ClipSolve
        {
            bool keepInside;  ///< Which side of the area survives.
            glm::vec2 center; ///< App px.
            glm::vec2 half;   ///< Half extent, app px, never negative.
            float radius;     ///< Corner radius, clamped to the shorter half extent.
            float softness;   ///< Feather width in px, never negative.
        } ClipSolve;

        /// Derive the clip area. ONE function for two callers that must not
        /// disagree: @ref SpotlightRenderer::Render uploads it and
        /// @ref SpotlightRenderer::buildStrips bounds geometry against it.
        ///
        /// A zero or negative size is derived like any other rather than read as
        /// "no clip": under KEEP_INSIDE a lamp clipped to nothing writes nothing.
        /// Whether the clip APPLIES is @c SpotLight::clipped's alone, per lamp.
        ClipSolve DeriveClip(const ClipArea &area)
        {
            ClipSolve out{};
            out.keepInside = (area.mode == ClipMode::KEEP_INSIDE);
            out.half = glm::vec2(std::max(area.width, 0.0f) * 0.5f,
                                 std::max(area.height, 0.0f) * 0.5f);
            out.center = area.position + out.half;
            // Clamped here so sdRoundBox can take the radius on trust: past the
            // shorter half extent `abs(p) - b + r` turns inside out.
            out.radius = std::min(std::max(area.cornerRadius, 0.0f),
                                  std::min(out.half.x, out.half.y));
            out.softness = std::max(area.edgeSoftness, 0.0f);
            return out;
        }

        /// Warn when a host hands over more lamps than one pass can draw:
        /// @ref SpotlightRenderer::buildStrips drops everything past @c SPOT_MAX_LAMPS.
        /// The clamp is by INDEX, so disabled entries count.
        ///
        /// Fires on the TRANSITION into overflow (@p prev at or under the cap,
        /// @p now above it), which keeps it to one line per overflow with nothing to
        /// store.
        inline void WarnOnLampOverflow(size_t prev, size_t now)
        {
            if (static_cast<int>(now) > SPOT_MAX_LAMPS &&
                static_cast<int>(prev) <= SPOT_MAX_LAMPS)
            {
                LOG_E("SpotlightRenderer: %zu lamps configured but only %d fit - "
                      "the rest are ignored.",
                      now, static_cast<int>(SPOT_MAX_LAMPS));
            }
        }

        /// Say so when a clipped lamp takes @c resolutionScale out of effect, and
        /// when it comes back (see @ref GetClampedSpotScale). On the TRANSITION, so
        /// dragging a lamp under a clip does not print a line per frame.
        inline void LogOnClipPinTransition(const SpotlightConfig &prev,
                                           const SpotlightConfig &now)
        {
            // A scale of 1.0 is what the pin produces anyway, so a config that
            // never asked for less has no transition to report either way.
            if (now.resolutionScale >= 1.0f && prev.resolutionScale >= 1.0f)
            {
                return;
            }

            const bool wasPinned = HasClippedLamp(prev);
            const bool isPinned = HasClippedLamp(now);
            if (isPinned == wasPinned)
            {
                return;
            }

            if (isPinned)
            {
                LOG_I("SpotlightRenderer: resolutionScale %.3f held at 1.0 while a "
                      "clipped lamp is enabled - the clip edge has to be resolved at "
                      "full resolution.",
                      static_cast<double>(now.resolutionScale));
            }
            else
            {
                LOG_I("SpotlightRenderer: no clipped lamp left - resolutionScale %.3f "
                      "back in effect.",
                      static_cast<double>(now.resolutionScale));
            }
        }
    }

    bool SpotlightRenderer::Initialize()
    {
        if (!setupShaders())
        {
            LOG_E("Failed to compile/link SpotlightRenderer shaders.");
            return false;
        }

        setupBlitGeometry();

        // mCurrentSpotlight is whatever the last OnConfigChanged left, usually the
        // host's real config: the effect calls it on registration.
        buildStrips(mCurrentSpotlight);
        mInitialized = true;
        return true;
    }

    void SpotlightRenderer::OnContextLost()
    {
        // The strip VBO and the scaled buffer are gone, so the flags and the reuse
        // key that describe them go too. Initialize (the restore) builds them
        // again.
        mBufferReady = false;
        mBuilt = false;
        mInitialized = false;
        mScaled.Invalidate();
        mScaled->ForgetFormatTier();
        mScaled->MarkNotReady();
        mFrame = ScaledFrame{};
    }

    void SpotlightRenderer::Update(const FrameContext &)
    {
    }

    void SpotlightRenderer::RenderOffscreen(const FrameContext &ctx)
    {
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        // A new frame. What Render reads of it is set below, and stays
        // "nothing to composite" on every early return.
        mFrame = ScaledFrame{};
        mFrame.Begin(glm::ivec2(viewportWidth, viewportHeight));

        // Only the scaled path draws offscreen: at 1.0, or pinned there by a
        // clipped lamp, the strips draw straight onto the caller's framebuffer in
        // Render.
        if (!UsesScaledBuffer(mCurrentSpotlight) || mVertexCount <= 0 || viewportWidth <= 0 || viewportHeight <= 0)
        {
            return;
        }
        const float scale = GetClampedSpotScale(mCurrentSpotlight);
        const glm::ivec2 bufSize = ScaledTarget::SizeFor(glm::ivec2(viewportWidth, viewportHeight), scale);

        // Both the framebuffer and the viewport go back to the context's
        // (RestoreTarget): the caller's target is not always the window's.

        // A host scissor box is in the CALLER's coordinates and means nothing on
        // the reduced buffer. Begin applies PipelineState::Opaque, scissor off, and
        // the draw below keeps it off; Render's blit takes the clip.
        GLStateScope glScope = EnterGLState(ctx);
        GLState &gl = glScope.Get();

        // Begin sizes, binds and clears to transparent black. On a failure the
        // buffer has no attachment, so bail: nothing has been drawn or bound, and
        // Render composites nothing.
        if (!mScaled.Begin(gl, bufSize))
        {
            return;
        }

        // The lamps screened into the cleared buffer, as the blit screens the
        // buffer onto the target - see PipelineState::Screen.
        gl.Apply(PipelineState::Screen());
        drawLamps(viewportWidth, viewportHeight, true);

        // Back to the caller's target and viewport, both at once.
        RestoreTarget(ctx);
        mFrame.scaledReady = true;
    }

    void SpotlightRenderer::Render(const FrameContext &ctx)
    {
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        if (!mCurrentSpotlight.enable || mVertexCount <= 0 ||
            viewportWidth <= 0 || viewportHeight <= 0)
        {
            mFrame.prepared = false;
            return;
        }
        const bool scaled = UsesScaledBuffer(mCurrentSpotlight);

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

        // Under the host's clip: the blit and the direct path's strips are the
        // draws in the caller's coordinates.
        GLStateScope glScope = EnterGLState(ctx);
        GLState &gl = glScope.Get();
        gl.Apply(gl.OnCaller(PipelineState::Screen()));
        if (scaled)
        {
            // A bilinear read, dithered (spotlight-blit.frag) and SCREENED onto the
            // target, colour and alpha alike. The screen is associative, so this is
            // the composite each lamp would have made on the target itself, up to
            // the buffer's rounding.
            mBlitShader.Use();
            mBlit.mvp.Set(glm::mat4(1.0f));
            mScaled->BindTexture(0);
            mBlit.source.Set(0);
            mBlit.viewportSize.Set(glm::vec2(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight)));
            mBlitQuad.DrawArrays(GL_TRIANGLES, 6);
            mBlitShader.Unuse();
        }
        else
        {
            // The direct path: the strips straight onto the caller's
            // framebuffer, under the host's clip.
            drawLamps(viewportWidth, viewportHeight, false);
        }
    }

    void SpotlightRenderer::OnConfigChanged(const Config &config)
    {
        // The clip area RESOLVED: the followed shape's place and size while
        // clipFollowsShape is on. Compared and stored in this form, so a followed
        // shape that moves is a change here although config.spotlight did not move,
        // and the strips are rebuilt.
        SpotlightConfig resolved = config.spotlight;
        if (resolved.clipFollowsShape)
        {
            bool dangling = false;
            const Shape &shape = config.ResolveShape(resolved.clipShape, &dangling);
            resolved.clipArea.position = shape.geometry.position;
            resolved.clipArea.width = shape.geometry.width;
            resolved.clipArea.height = shape.geometry.height;
            resolved.clipArea.cornerRadius = shape.geometry.cornerRadius;
            if (dangling != mLoggedDangling)
            {
                if (dangling)
                {
                    LOG_W("SpotlightRenderer: clipShape %u names no shape - the clip follows the first shape.",
                          resolved.clipShape);
                }
                mLoggedDangling = dangling;
            }
        }
        // No else: toggling clipFollowsShape must not re-arm the log. The latch
        // moves only when the dangling state itself changes.

        // Give the buffer back as soon as the config stops asking for it. Here,
        // because Render must not delete a framebuffer.
        if (!UsesScaledBuffer(resolved))
        {
            mScaled.Release();
        }

        // Before mCurrentSpotlight is overwritten: both halves of the transition
        // are read from it.
        WarnOnLampOverflow(mCurrentSpotlight.lamps.size(), config.spotlight.lamps.size());
        // Same placement, same reason: both halves of the transition are read
        // from mCurrentSpotlight, and it is about to be overwritten.
        LogOnClipPinTransition(mCurrentSpotlight, resolved);

        if (mBuilt && resolved == mCurrentSpotlight)
        {
            return;
        }

        mCurrentSpotlight = resolved;
        if (!mInitialized)
        {
            // Possibly before the host has loaded glad, and the strips are a GL
            // buffer: only record the config. Initialize builds them.
            return;
        }
        buildStrips(mCurrentSpotlight);
    }

    bool SpotlightRenderer::setupShaders()
    {
        mShaderProgram = ShaderProgram(ShaderSource::SPOTLIGHT_VERT_SRC,
                                       ShaderSource::SPOTLIGHT_FRAG_SRC,
                                       "SpotlightRenderer");
        // Its own blit, not the flare's: the scaled path dithers there, after the
        // bilinear read. See spotlight-blit.frag.
        mBlitShader = ShaderProgram(ShaderSource::NEON_VERT_SRC,
                                    ShaderSource::SPOTLIGHT_BLIT_FRAG_SRC,
                                    "SpotlightRenderer.Blit");
        // Handles are resolved once per link, on the program they belong to;
        // a null handle (a program that failed to build) ignores every write.
        mStrip = StripUniforms{mShaderProgram.Resolve<glm::mat4>("uMVP"),
                               mShaderProgram.Resolve<float>("uDither"),
                               mShaderProgram.Resolve<glm::vec4>("uClipRect"),
                               mShaderProgram.Resolve<glm::vec3>("uClipParams")};
        mBlit = BlitUniforms{mBlitShader.Resolve<glm::mat4>("uMVP"),
                             mBlitShader.Resolve<int>("uSource"),
                             mBlitShader.Resolve<glm::vec2>("uViewportSize")};
        return mShaderProgram.IsValid() && mBlitShader.IsValid();
    }

    void SpotlightRenderer::setupBlitGeometry()
    {
        // Static fullscreen NDC quad for the scaled path's composite. Built
        // unconditionally, so the first scaled frame does not stall on it.
        // clang-format off
        const float ndc[] = {
            -1.0f,  1.0f,  -1.0f, -1.0f,   1.0f, -1.0f,
            -1.0f,  1.0f,   1.0f, -1.0f,   1.0f,  1.0f,
        };
        // clang-format on
        mBlitQuad.SetVertexData(ndc, sizeof(ndc));
        mBlitQuad.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
    }

    void SpotlightRenderer::ensureBuffer()
    {
        if (mBufferReady)
        {
            return;
        }

        mVertexArray.SetVertexData(nullptr, MAX_VERTS * sizeof(StripVertex), GL_DYNAMIC_DRAW);

        const GLsizei stride = static_cast<GLsizei>(sizeof(StripVertex));
        mVertexArray.SetAttribPointer(0, 2, GL_FLOAT, stride, offsetof(StripVertex, pos));
        mVertexArray.SetAttribPointer(1, 2, GL_FLOAT, stride, offsetof(StripVertex, local));
        mVertexArray.SetAttribPointer(2, 4, GL_FLOAT, stride, offsetof(StripVertex, p0));
        mVertexArray.SetAttribPointer(3, 4, GL_FLOAT, stride, offsetof(StripVertex, p1));
        mVertexArray.SetAttribPointer(4, 3, GL_FLOAT, stride, offsetof(StripVertex, color));
        mVertexArray.SetAttribPointer(5, 1, GL_FLOAT, stride, offsetof(StripVertex, clipWeight));
        mVertexArray.SetAttribPointer(6, 1, GL_FLOAT, stride, offsetof(StripVertex, spreadFalloff));

        mBufferReady = true;
    }

    void SpotlightRenderer::buildStrips(const SpotlightConfig &spotlight)
    {
        ensureBuffer();
        mBuilt = true;

        // Reused, never reallocated: under an animation this runs every frame, and
        // clear() keeps the capacity.
        mStripVerts.clear();
        mStripVerts.reserve(static_cast<size_t>(MAX_VERTS));

        const int lampCount = std::min(static_cast<int>(spotlight.lamps.size()),
                                       static_cast<int>(SPOT_MAX_LAMPS));

        // First pass: how many lamps actually draw. Each strip is solved against
        // its share of the half-step budget, so the rig's total clipped remainder
        // stays under one half step however the lamps overlap.
        int drawnLamps = 0;
        for (int i = 0; i < lampCount; i++)
        {
            const SpotLight &lamp = spotlight.lamps[static_cast<size_t>(i)];
            if (lamp.enable && lamp.intensity > 0.0f)
            {
                drawnLamps++;
            }
        }
        if (drawnLamps == 0)
        {
            mVertexCount = 0;
            return;
        }
        const float sharedFloor = static_cast<float>(SPOT_VISIBILITY_FLOOR) /
                                  static_cast<float>(drawnLamps);

        // Resolved once for the whole rig. Not folded into drawnLamps: a lamp a
        // KEEP_INSIDE area cuts to nothing still counts towards the budget, so
        // moving the clip cannot change how the UNCLIPPED lamps are bounded.
        const ClipSolve clipSolve = DeriveClip(spotlight.clipArea);

        for (int i = 0; i < lampCount; i++)
        {
            const SpotLight &lamp = spotlight.lamps[static_cast<size_t>(i)];

            LampSolve s{};
            if (!DeriveLamp(lamp, sharedFloor, s))
            {
                continue;
            }

            // App space is +y down, so a clockwise-increasing angle is just the
            // usual (cos, sin). Ahead of the bound solve, because the clip
            // narrowing below works in this frame.
            const float rad = lamp.angle * DEG_TO_RAD;
            const float ca = std::cos(rad);
            const float sa = std::sin(rad);
            const float ox = lamp.position.x;
            const float oy = lamp.position.y;

            const bool clipped = lamp.clipped;

            // The strip spans [a0, a1] along the axis. a0 covers spotlight.frag's
            // near-end fade (at most 2 aperture widths for SPOT_NEAR_FADE <= 2) and
            // the bloom disc behind the lamp, whichever is further.
            float a0 = -std::max(2.0f * s.apertureWidth, s.bloomReach);
            float a1 = std::max(SolveConeReach(s), s.bloomReach);

            // NARROW TO THE CLIP, for KEEP_INSIDE only (what KEEP_OUTSIDE keeps is
            // unbounded). The bound is the area's axis-aligned box IN THIS LAMP'S
            // FRAME, from its four SHARP corners, which contain the rounded ones.
            //
            // Across the beam it stays SYMMETRIC, as the strip is: max(|acrossMin|,
            // |acrossMax|) is always conservative, and exact when the area
            // straddles the beam's axis.
            float acrossCap = 0.0f;
            if (clipped && clipSolve.keepInside)
            {
                if (clipSolve.half.x <= 0.0f || clipSolve.half.y <= 0.0f)
                {
                    // A KEEP_INSIDE area with no area keeps no light - see
                    // DeriveClip.
                    continue;
                }

                // Half a feather is how far past the sharp boundary the mask is
                // non-zero; the +1 is SupportAt's rasterisation margin.
                const float margin = clipSolve.softness * 0.5f + 1.0f;

                float alongMin = 0.0f;
                float alongMax = 0.0f;
                float acrossMin = 0.0f;
                float acrossMax = 0.0f;
                for (int c = 0; c < 4; c++)
                {
                    const float cx = clipSolve.center.x + ((c & 1) ? clipSolve.half.x : -clipSolve.half.x);
                    const float cy = clipSolve.center.y + ((c & 2) ? clipSolve.half.y : -clipSolve.half.y);
                    const float dx = cx - ox;
                    const float dy = cy - oy;
                    // The inverse of the corner transform at the bottom of
                    // this loop body - a rotation, so its transpose.
                    const float alongC = dx * ca + dy * sa;
                    const float acrossC = -dx * sa + dy * ca;
                    if (c == 0)
                    {
                        alongMin = alongMax = alongC;
                        acrossMin = acrossMax = acrossC;
                        continue;
                    }
                    alongMin = std::min(alongMin, alongC);
                    alongMax = std::max(alongMax, alongC);
                    acrossMin = std::min(acrossMin, acrossC);
                    acrossMax = std::max(acrossMax, acrossC);
                }

                a0 = std::max(a0, alongMin - margin);
                a1 = std::min(a1, alongMax + margin);
                acrossCap = std::max(std::fabs(acrossMin), std::fabs(acrossMax)) + margin;
            }

            if (a1 <= a0)
            {
                continue;
            }

            // Sample the support, then widen every sample to the MAXIMUM of the
            // support across the half-intervals it shares with its neighbours, so a
            // straight chord bulges OUTSIDE the true support. Sub-sampled, because
            // c(a) falls to zero at the far end with a near-vertical tangent, which
            // two midpoints do not bound.
            //
            // This is not the whole argument. At a = 0 the support has a corner
            // (SolveConeAcross reads max(a, 0)) that a long first segment cuts
            // inside by up to 1.7 px. No fragment is lost there only because
            // spotlight.frag's near-end fade, which the solve does not invert, is
            // still closing over that span: SPOT_NEAR_FADE is load bearing here.
            // Re-run the grid check in the notes if it or SPOT_STRIP_SEGMENTS
            // moves.
            //
            // Notes: docs/design/source-notes.md, "Why no strip clips a lit
            // fragment".
            float sampleA[SPOT_STRIP_SEGMENTS + 1];
            float sampleC[SPOT_STRIP_SEGMENTS + 1];
            for (int k = 0; k <= SPOT_STRIP_SEGMENTS; k++)
            {
                const float t = static_cast<float>(k) / static_cast<float>(SPOT_STRIP_SEGMENTS);
                sampleA[k] = a0 + (a1 - a0) * t;
                sampleC[k] = SupportAt(s, sampleA[k]);
            }
            for (int k = 0; k <= SPOT_STRIP_SEGMENTS; k++)
            {
                const float prev = sampleA[std::max(k - 1, 0)];
                const float next = sampleA[std::min(k + 1, SPOT_STRIP_SEGMENTS)];
                for (int t = 1; t <= WIDEN_SUBSAMPLES; t++)
                {
                    const float f = static_cast<float>(t) / static_cast<float>(WIDEN_SUBSAMPLES);
                    sampleC[k] = std::max(sampleC[k],
                                          std::max(SupportAt(s, sampleA[k] + (prev - sampleA[k]) * f * 0.5f),
                                                   SupportAt(s, sampleA[k] + (next - sampleA[k]) * f * 0.5f)));
                }
                // AFTER the widening, not before it: the widening takes a
                // maximum, so a cap applied first would just be undone.
                if (acrossCap > 0.0f)
                {
                    sampleC[k] = std::min(sampleC[k], acrossCap);
                }
            }

            const float clipWeight = clipped ? 1.0f : 0.0f;

            for (int seg = 0; seg < SPOT_STRIP_SEGMENTS; seg++)
            {
                const float aA = sampleA[seg];
                const float cA = sampleC[seg];
                const float aB = sampleA[seg + 1];
                const float cB = sampleC[seg + 1];

                const float corner[4][2] = {
                    {aA, -cA}, {aB, -cB}, {aB, cB}, {aA, cA}};
                // COUNTER-CLOCKWISE once Render's y-flipped ortho has been applied,
                // which is why the indices run backwards round the quad: the
                // corners above are listed for APP space (+y down), and the flip
                // reverses winding. Every other layer comes out CCW too, so a host
                // that culls back faces does not lose this one.
                const int idx[6] = {0, 2, 1, 0, 3, 2};

                for (int k = 0; k < 6; k++)
                {
                    const float along = corner[idx[k]][0];
                    const float across = corner[idx[k]][1];

                    StripVertex v{};
                    v.pos[0] = ox + along * ca - across * sa;
                    v.pos[1] = oy + along * sa + across * ca;
                    v.local[0] = along;
                    v.local[1] = across;
                    v.p0[0] = s.tanHalf;
                    v.p0[1] = s.throwLength;
                    v.p0[2] = s.softK;
                    v.p0[3] = s.intensity;
                    v.p1[0] = s.apertureWidth;
                    v.p1[1] = s.bloom;
                    v.p1[2] = s.bloomRadius;
                    v.p1[3] = s.bloomWindow;
                    v.color[0] = s.color.r;
                    v.color[1] = s.color.g;
                    v.color[2] = s.color.b;
                    v.clipWeight = clipWeight;
                    v.spreadFalloff = s.spreadFalloff;
                    mStripVerts.push_back(v);
                }
            }
        }

        mVertexCount = static_cast<int>(mStripVerts.size());
        if (mVertexCount == 0)
        {
            return;
        }

        // Sub-data into the ceiling-sized allocation from ensureBuffer: under an
        // animation this runs every frame, and must not reallocate.
        mVertexArray.BindBuffer();
        glBufferSubData(GL_ARRAY_BUFFER, 0,
                        static_cast<GLsizeiptr>(mStripVerts.size() * sizeof(StripVertex)),
                        mStripVerts.data());
    }

    void SpotlightRenderer::drawLamps(int viewportWidth, int viewportHeight, bool scaled)
    {
        // A y-FLIPPED ortho: bottom and top are swapped relative to the other
        // renderers', so the VBO holds app coordinates verbatim (top-left origin,
        // +y down) and a resize costs this uniform, not a rebuild. The flip
        // reverses triangle winding, which buildStrips winds for.
        const glm::mat4 mvp = glm::ortho(0.0f, static_cast<float>(viewportWidth),
                                         static_cast<float>(viewportHeight), 0.0f,
                                         -1.0f, 1.0f);

        mShaderProgram.Use();

        // The ONE uniform that differs between the two paths. The scale is all in
        // the viewport transform: the fragment stage reads interpolated full-res
        // lamp pixels, so its LIGHT never learns which buffer it shades into.
        //
        // At 1.0 this pass dithers its own output. Below it the buffer is half
        // float, so the pass writes undithered and the blit adds the noise once per
        // destination pixel; on the RGBA8 fallback both dither. Dithered into a
        // buffer that is read back filtered, the noise averages into blotches.
        const bool blitDithersAlone = scaled && mScaled.HoldsSubLevels();
        mStrip.mvp.Set(mvp);
        mStrip.dither.Set(blitDithersAlone ? 0.0f : 1.0f);

        // The clip area, in the APP coordinates the ortho maps, so the values do
        // not change with the scale; the mask's edge would, which is why a clipped
        // lamp pins it (GetClampedSpotScale). Uploaded even when no lamp is
        // clipped: the opt-in is a vertex attribute, so the uniforms are then
        // inert.
        const ClipSolve clipSolve = DeriveClip(mCurrentSpotlight.clipArea);
        mStrip.clipRect.Set(glm::vec4(clipSolve.center.x, clipSolve.center.y,
                                      clipSolve.half.x, clipSolve.half.y));
        mStrip.clipParams.Set(glm::vec3(clipSolve.radius, clipSolve.softness,
                                        clipSolve.keepInside ? 1.0f : 0.0f));

        mVertexArray.DrawArrays(GL_TRIANGLES, mVertexCount);

        mShaderProgram.Unuse();
    }
}
