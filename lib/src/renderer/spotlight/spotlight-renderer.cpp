#include "renderer/spotlight/spotlight-renderer.h"
#include "gl/gl-state-scope.h"
#include "renderer/spotlight/spotlight-strips.h"
#include "renderer/spotlight/spotlight-tuning.h"
#include "util/log-util.h"
#include "shaders.h"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cstddef>

namespace EdgeLighting
{
    namespace
    {
        using namespace SpotlightStrips;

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
        /// BuildStrips counts with. A lamp only its black tint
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

        /// Warn when a host hands over more lamps than one pass can draw:
        /// BuildStrips drops everything past @c SPOT_MAX_LAMPS.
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
        uploadStrips(mCurrentSpotlight);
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
        uploadStrips(mCurrentSpotlight);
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

    void SpotlightRenderer::uploadStrips(const SpotlightConfig &spotlight)
    {
        ensureBuffer();
        mBuilt = true;

        BuildStrips(spotlight, mStripVerts);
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
        // reverses triangle winding, which BuildStrips winds for.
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
