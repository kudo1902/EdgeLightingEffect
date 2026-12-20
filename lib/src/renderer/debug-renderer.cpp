#include "renderer/debug-renderer.h"
#include "gl/gl-state-scope.h"
#include "gl/gl-state.h"
#include "gl/pipeline-state.h"
#include "core/shared-buffer-view.h"
#include "gl/bind-shared-buffer.h"
#include "animation/clock.h"
#include "util/geometry-utils.h"
#include "shaders.h"
#include "util/log-util.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace EdgeLighting
{
    namespace
    {
        /// Strip size as a fraction of the rect: 60% of the width, and a sixth
        /// of the height capped at 20 px half-height, so it stays a readable
        /// band inside the rounded box on any geometry.
        constexpr float STRIP_HALF_WIDTH_FRAC = 0.6f;
        constexpr float STRIP_HALF_HEIGHT_DIV = 6.0f;
        constexpr float STRIP_HALF_HEIGHT_MAX = 20.0f;

        /// Marker radius as a fraction of the smaller half-extent, capped so it
        /// is not huge on a large rect. Scaling with the smaller side is what
        /// keeps the discs inside the rect on very tall or thin geometries.
        constexpr float MARKER_RADIUS_FRAC = 0.06f;
        constexpr float MARKER_RADIUS_MAX = 12.0f;

        /// The shared-buffer inset's distance from the viewport's bottom-left
        /// corner, px, and the bounds of its width as a share of the
        /// viewport's (DebugConfig::sharedBufferInsetSize).
        constexpr float SHARED_BUFFER_INSET_MARGIN = 16.0f;
        constexpr float SHARED_BUFFER_INSET_MIN = 0.1f;
        constexpr float SHARED_BUFFER_INSET_MAX = 1.0f;

        /// The inset's frame: not the bounding box's green, so the two are not
        /// taken for one another.
        const glm::vec4 SHARED_BUFFER_FRAME_COLOR(1.0f, 0.8f, 0.2f, 1.0f);

        /// The neon rect the strip, the stop dots and the hue annotate: the debug
        /// layer's one named read of neon config (E1). @c DebugConfig::rect is an
        /// index, clamped to the rects that are DRAWN (at most MAX_NEON_RECTS, as
        /// the neon renderer caps them); an empty group gives a default rect.
        inline const NeonRectConfig &GetAnnotatedRect(const Config &config)
        {
            if (config.neon.rects.empty())
            {
                return config.GetNeonRectOrDefault(0);
            }
            const int drawn = static_cast<int>(std::min(config.neon.rects.size(), static_cast<size_t>(MAX_NEON_RECTS)));
            const int last = drawn - 1;
            return config.neon.rects[static_cast<size_t>(std::min(std::max(config.debug.rect, 0), last))];
        }

        /// The geometry the strip and the dots are drawn on: the annotated
        /// rect's own shape, so they sit on the glow they describe.
        inline const RectGeometry &GetAnnotatedGeometry(const Config &config)
        {
            return config.GetShapeOf(GetAnnotatedRect(config)).geometry;
        }

        /// The shape the bounding box is drawn around (@c DebugConfig::shape).
        inline const Shape &GetBoxShape(const Config &config)
        {
            return config.ResolveShape(config.debug.shape);
        }

        /// Whether the glow the strip and the dots describe is drawn: the
        /// annotated rect is on, its shape is on and the neon layer is on (the
        /// neon's own enable rule), and the neon is not in its fill-only mode.
        /// With several rects, another rect being on does not count: the strip
        /// would annotate a glow that is not there.
        inline bool IsAnnotatedGlowVisible(const Config &config)
        {
            const NeonRectConfig &rect = GetAnnotatedRect(config);
            return config.neon.enable && !config.neon.rects.empty() && rect.enable && config.GetShapeOf(rect).enable &&
                   !config.debug.opaqueOnly;
        }

        /// Whether the LUT strip will be drawn this frame.
        ///
        /// @ref DebugRenderer::renderGradientLUTStrip is the ONLY thing that
        /// samples @c mGradientLUT, so this is also the condition under which
        /// the ring is worth maintaining at all - the bake and the cross-fade
        /// tick both gate on it. This renderer keeps its own ring rather than
        /// borrowing the neon one (that separation is the point - see the
        /// class note), which means every frame of a colour cross-fade blended
        /// and re-uploaded a SECOND ring for an overlay that is off by
        /// default and invisible even when the whole debug layer is on.
        ///
        /// One predicate, shared by the gate and the draw, so the two cannot
        /// drift: a gate that stopped matching would show a stale ring the
        /// moment the strip was switched on, which is exactly the sort of bug
        /// a debug overlay must not have.
        inline bool IsStripVisible(const Config &config)
        {
            return config.debug.enable && config.debug.showGradientLUT && IsAnnotatedGlowVisible(config);
        }
    }

    bool DebugRenderer::Initialize()
    {
        if (!setupShaders())
        {
            LOG_E("Failed to compile/link DebugRenderer shaders.");
            return false;
        }
        setupStopMarkerQuad();
        setupGeometry(mCurrentConfig);
        // Unconditional, unlike the show in OnConfigChanged, and it is the
        // safety net that lets that one be gated: a host whose config never
        // changes after registration gets no OnConfigChanged with a valid
        // shader, so this is the only upload the strip would ever have. Seeding
        // it here costs one ring at startup and makes "the strip is visible"
        // imply "the ring is uploaded" for the life of the renderer.
        showRing(mCurrentConfig);
        return true;
    }

    void DebugRenderer::advanceHuePhases(double time, const Config &config)
    {
        // The neon keeps max(drawn, 1) instances; an empty group's instance 0
        // integrates a default rect's rate.
        const size_t drawn = std::min(config.neon.rects.size(), static_cast<size_t>(MAX_NEON_RECTS));
        const size_t live = std::max<size_t>(drawn, 1);
        for (size_t i = 0; i < mHuePhases.size(); ++i)
        {
            if (i < live)
            {
                mHuePhases[i].AdvanceCyclePhase(time, config.GetNeonRectOrDefault(static_cast<int>(i)).hueRotationRate);
            }
            else
            {
                mHuePhases[i] = PhaseAccumulator();
            }
        }
    }

    float DebugRenderer::GetStripHuePhase(double time)
    {
        const Config &config = mCurrentConfig;
        const size_t drawn = std::min(config.neon.rects.size(), static_cast<size_t>(MAX_NEON_RECTS));
        const size_t live = std::max<size_t>(drawn, 1);
        const size_t index = std::min(static_cast<size_t>(std::max(config.debug.rect, 0)), live - 1);
        return mHuePhases[index].AdvanceCyclePhase(time, GetAnnotatedRect(config).hueRotationRate);
    }

    void DebugRenderer::Update(const FrameContext &ctx)
    {
        // Settings arrive through OnConfigChanged only (see BaseRenderer).
        const Config &config = mCurrentConfig;
        // The strip's hue phase, every frame whether or not it is shown: the
        // neon advances its own the same way, so a rate that moves while the
        // strip is hidden still leaves the two agreeing when it comes back.
        advanceHuePhases(ctx.clockTime, config);

        // Shows this renderer's own copy of the ring at the clock's time. The
        // cross-fade is the config's overlay, the same one the neon reads, and
        // the ring is a pure function of (stops, overlay, time), so the strip
        // is a preview of the glow by construction rather than by two copies
        // ticking in step - and a strip hidden for a while has no stale state
        // to protect: it is recomputed on re-show.
        //
        // Only while the strip is actually on screen: a show is a full ring
        // blend plus, on a fade frame, a texture upload, and with the strip
        // hidden nothing samples the result.
        mClockTime = ctx.clockTime;
        if (IsStripVisible(config))
        {
            showRing(config);
        }
    }

    void DebugRenderer::Render(const FrameContext &ctx)
    {
        const Config &config = mCurrentConfig;
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        const double time = ctx.clockTime;
        if (!config.debug.enable)
        {
            return;
        }

        // Nothing selected. Checked before the transform so an idle overlay
        // layer costs a few branches and no matrix work.
        //
        // The box is gated differently from the other two, on purpose. They
        // ANNOTATE the glow - the strip previews the ring it samples, the
        // markers show where its stops land - so with no glow they annotate
        // nothing and are suppressed: neon off, or the fill-only debug mode,
        // which deliberately leaves the opaque silhouette alone on screen so
        // its square corner can be compared against the emission's round one.
        //
        // The box annotates the GEOMETRY, which is there whether or not
        // anything is lit - and seeing the configured extent with the neon off
        // is a good part of what it is for, so it survives both.
        //
        // (`enable` above covers all three but NOT opaqueOnly, which is a mode
        // of the neon renderer that happens to live in the same struct.)
        const bool glowVisible = IsAnnotatedGlowVisible(config);
        // The same predicate the ring's bake and tick gate on, so the strip can
        // never be drawn from a ring those two decided not to maintain.
        // (Re-tests debug.enable, which the early return above already
        // guarantees - the helper is self-contained because its other two
        // callers have no such early return.)
        const bool wantStrip = IsStripVisible(config);
        const bool wantMarkers = config.debug.showColorStops && glowVisible &&
                                 !GetAnnotatedRect(config).colorStops.empty();
        // A shape that is off hides its box, like every other follower.
        const bool wantBox = config.debug.showWireframe && GetBoxShape(config).enable;
        // The shared buffer as the effect hands it to any reader: this frame's,
        // since the effect runs every layer's offscreen phase before any layer
        // composites. Not ready while the neon is off or in its fill-only mode,
        // so no glow test.
        std::shared_ptr<const SharedBufferView> shared;
        if (config.debug.showSharedBuffer && GetSharedBufferRegistry())
        {
            shared = GetSharedBufferRegistry()->Find(SharedBufferId::NEON);
        }
        const bool wantSharedBuffer = shared && shared->IsReady();
        if (!wantStrip && !wantMarkers && !wantBox && !wantSharedBuffer)
        {
            return;
        }

        // Full-resolution throughout, whatever the neon layer's resolution
        // scale: these annotate the FINAL composited image, and a debug
        // annotation that inherited the effect's blurring would be a poor one.
        //
        // `center` reaches the screen by two routes - folded into `mvp` for the
        // strip and the box, and added to each stop's perimeter point for the
        // markers - so deriving it once here is what keeps the three overlays
        // aligned with each other and with the glow they annotate. Viewport y runs down in
        // Config but up in the projection, hence the mirror.
        const RectGeometry &stripGeometry = GetAnnotatedGeometry(config);
        const RectGeometry &boxGeometry = GetBoxShape(config).geometry;
        const float halfRectW = stripGeometry.width * 0.5f;
        const float halfRectH = stripGeometry.height * 0.5f;
        const glm::mat4 proj = glm::ortho(0.0f, static_cast<float>(viewportWidth),
                                          0.0f, static_cast<float>(viewportHeight), -1.0f, 1.0f);
        const glm::vec2 center(stripGeometry.position.x + halfRectW,
                               static_cast<float>(viewportHeight) - stripGeometry.position.y - halfRectH);
        const glm::mat4 mvp = proj * glm::translate(glm::mat4(1.0f), glm::vec3(center, 0.0f));
        // The box is centred on its own shape, which is the strip's unless
        // debug.shape names another.
        const glm::vec2 boxCenter(boxGeometry.position.x + boxGeometry.width * 0.5f,
                                  static_cast<float>(viewportHeight) - boxGeometry.position.y -
                                      boxGeometry.height * 0.5f);
        const glm::mat4 boxMvp = proj * glm::translate(glm::mat4(1.0f), glm::vec3(boxCenter, 0.0f));

        // Every overlay applies the whole state it draws under, onto the
        // caller's framebuffer and so under the host's clip.
        GLStateScope glScope = EnterGLState(ctx);
        GLState &gl = glScope.Get();

        // Box first, so the strip and the markers land on top of it rather
        // than being crossed out by a line drawn through them.
        if (wantBox)
        {
            // Unblended, as the old WireframeRenderer drew it: a 1 px line
            // wants no coverage blending.
            gl.Apply(gl.OnCaller(PipelineState::Opaque()));
            renderWireframe(boxMvp, config);
        }
        if (wantStrip)
        {
            // Unblended: the strip overwrites the glow so it stays readable.
            gl.Apply(gl.OnCaller(PipelineState::Opaque()));
            renderGradientLUTStrip(mvp, time, config);
        }
        if (wantMarkers)
        {
            // Straight alpha for the discs' anti-aliased edges.
            gl.Apply(gl.OnCaller(PipelineState::StraightOver()));
            renderColorStopMarkers(proj, center, halfRectW, halfRectH, config);
        }
        if (wantSharedBuffer)
        {
            // Last, over everything: the inset is opaque and overwrites its
            // corner, and its frame is a 1 px line.
            gl.Apply(gl.OnCaller(PipelineState::Opaque()));
            renderSharedBuffer(*shared, proj, viewportWidth, viewportHeight, config);
        }
    }

    void DebugRenderer::OnConfigChanged(const Config &config)
    {
        // Only the geometry sizes the strip; the markers read the config at
        // draw time and need no rebuild at all. Snapshot the dirtiness before
        // mCurrentConfig is overwritten.
        const bool geometryDirty = GetAnnotatedGeometry(config) != GetAnnotatedGeometry(mCurrentConfig) ||
                                   GetBoxShape(config).geometry != GetBoxShape(mCurrentConfig).geometry;

        mCurrentConfig = config;
        if (!mLUTDebugShader.IsValid())
        {
            return;
        }

        if (geometryDirty)
        {
            setupGeometry(config);
        }

        // Self-guarding (see GradientRingLUT::Show), so within a visible strip
        // it is called unconditionally.
        //
        // Gated on the strip being drawn at all, though, because unlike the
        // neon renderer's ring this one has exactly one consumer and it is an
        // overlay that is off by default. Becoming visible is itself a config
        // change, so the show it needs arrives with it, at the time of the
        // last frame.
        if (IsStripVisible(config))
        {
            showRing(config);
        }
    }

    void DebugRenderer::showRing(const Config &config)
    {
        const NeonRectConfig &rect = GetAnnotatedRect(config);
        mGradientLUT.Show(rect.colorStops, rect.blendSpace, rect.gradientLutSize, rect.colorTransition, mClockTime);
    }

    bool DebugRenderer::setupShaders()
    {
        // Both reuse the standard neon vertex shader (uMVP + aPos -> vPos), so
        // the strip quad respects the same rect-local transform as the glow and
        // each marker quad can be placed by its own model matrix.
        mLUTDebugShader = ShaderProgram(ShaderSource::NEON_VERT_SRC,
                                        ShaderSource::NEON_LUT_DEBUG_FRAG_SRC,
                                        "DebugRenderer.LUTDebug");
        mStopMarkerShader = ShaderProgram(ShaderSource::NEON_VERT_SRC,
                                          ShaderSource::NEON_STOP_MARKER_FRAG_SRC,
                                          "DebugRenderer.StopMarker");
        // The box keeps its own minimal vertex shader (uMVP + aPos, no vPos
        // varying) rather than borrowing the neon one - it is a line list, not
        // a quad, and has nothing to interpolate.
        mWireframeShader = ShaderProgram(ShaderSource::WIREFRAME_VERT_SRC,
                                         ShaderSource::WIREFRAME_FRAG_SRC,
                                         "DebugRenderer.Wireframe");
        // The shared-buffer inset reuses the neon vertex shader too: its quad
        // is placed by uMVP and the fragment reads vPos as inset-local px.
        mSharedBufferShader = ShaderProgram(ShaderSource::NEON_VERT_SRC,
                                            ShaderSource::SHARED_BUFFER_DEBUG_FRAG_SRC,
                                            "DebugRenderer.SharedBuffer");
        // Handles resolve once per link; a program that failed to build gives
        // null handles that ignore every write.
        mLUTDebug = LUTDebugUniforms{mLUTDebugShader.Resolve<glm::mat4>("uMVP"),
                                     mLUTDebugShader.Resolve<glm::vec2>("uStripHalfSize"),
                                     mLUTDebugShader.Resolve<float>("uHuePhase"),
                                     mLUTDebugShader.Resolve<int>("uGradientLUT")};
        mStopMarker = StopMarkerUniforms{mStopMarkerShader.Resolve<glm::mat4>("uMVP"),
                                         mStopMarkerShader.Resolve<glm::vec4>("uMarkerColor")};
        mWireframe = WireframeUniforms{mWireframeShader.Resolve<glm::mat4>("uMVP"),
                                       mWireframeShader.Resolve<glm::vec4>("uColor")};
        mSharedBuffer = SharedBufferUniforms{mSharedBufferShader.Resolve<glm::mat4>("uMVP"),
                                             mSharedBufferShader.Resolve<glm::vec2>("uInsetSize"),
                                             mSharedBufferShader.Resolve<glm::vec4>("uFrameColor"),
                                             mSharedBufferShader.Resolve<int>("uBuffer")};
        return mLUTDebugShader.IsValid() && mStopMarkerShader.IsValid() &&
               mWireframeShader.IsValid() && mSharedBufferShader.IsValid();
    }

    void DebugRenderer::setupStopMarkerQuad()
    {
        // Unit quad for the per-stop markers ([-1,+1] on both axes). Each
        // marker is drawn by scaling + translating this quad via uMVP so it
        // lands at that stop's perimeter position; the marker fragment shader
        // treats vPos in [-1,+1] as disc space.
        //
        // Unlike the strip and the box in setupGeometry, this one never
        // changes: the geometry reaches it through the per-marker model
        // matrix, not through the vertices. Hence uploaded once from
        // Initialize and never revisited.
        // clang-format off
        float unitQuad[] = {
            -1.0f,  1.0f,  -1.0f, -1.0f,   1.0f, -1.0f,
            -1.0f,  1.0f,   1.0f, -1.0f,   1.0f,  1.0f,
        };
        // clang-format on
        mStopMarkerVertexArray.SetVertexData(unitQuad, sizeof(unitQuad));
        mStopMarkerVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
    }

    void DebugRenderer::setupGeometry(const Config &config)
    {
        // Centred on the geometry origin so it sits inside the rounded box.
        // Full-res: the strip annotates the composited frame, so unlike the
        // neon quad it is never built in the scaled space.
        float halfW = GetAnnotatedGeometry(config).width * 0.5f;
        float halfH = GetAnnotatedGeometry(config).height * 0.5f;
        float stripHalfW = halfW * STRIP_HALF_WIDTH_FRAC;
        float stripHalfH = std::min(halfH / STRIP_HALF_HEIGHT_DIV, STRIP_HALF_HEIGHT_MAX);
        mLUTStripHalfSize = glm::vec2(stripHalfW, stripHalfH);
        // clang-format off
        float stripVerts[] = {
            -stripHalfW,  stripHalfH,  -stripHalfW, -stripHalfH,   stripHalfW, -stripHalfH,
            -stripHalfW,  stripHalfH,   stripHalfW, -stripHalfH,   stripHalfW,  stripHalfH,
        };
        // clang-format on
        mLUTStripVertexArray.SetVertexData(stripVerts, sizeof(stripVerts));
        mLUTStripVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);

        halfW = GetBoxShape(config).geometry.width * 0.5f;
        halfH = GetBoxShape(config).geometry.height * 0.5f;
        // Bounding box: four corners, drawn as a GL_LINE_LOOP. Sharp on
        // purpose even when geometry.cornerRadius is set - it shows the extent
        // the config asked for rather than tracing the rounded outline the
        // neon actually draws, which is what makes the two comparable.
        // clang-format off
        float boxVerts[] = {
            -halfW,  halfH,   halfW,  halfH,
             halfW, -halfH,  -halfW, -halfH,
        };
        // clang-format on
        mWireframeVertexArray.SetVertexData(boxVerts, sizeof(boxVerts));
        mWireframeVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
    }

    void DebugRenderer::renderGradientLUTStrip(const glm::mat4 &mvp, double time, const Config &config)
    {
        // Overwrites the neon output within the strip rect so the baked ring is
        // readable regardless of the glow's tone-mapped brightness, which is
        // why the caller draws it unblended.
        mLUTDebugShader.Use();
        mLUTDebug.mvp.Set(mvp);
        mLUTDebug.stripHalfSize.Set(mLUTStripHalfSize);
        // The same phase the neon integrates the hue rate to (uHuePhase), so
        // the strip scrolls with the ring it previews.
        mLUTDebug.huePhase.Set(GetStripHuePhase(time));
        mGradientLUT.Bind(0);
        mLUTDebug.gradientLUT.Set(0);
        mLUTStripVertexArray.DrawArrays(GL_TRIANGLES, 6);
        mLUTDebugShader.Unuse();
    }

    void DebugRenderer::renderColorStopMarkers(const glm::mat4 &proj, const glm::vec2 &center,
                                               float halfWidth, float halfHeight, const Config &config)
    {
        // Draws a filled disc in each stop's colour at its perimeter position,
        // so the raw (position, colour) inputs can be checked against the LUT
        // strip and the on-screen glow. Uses standard alpha blending for the
        // ring / anti-aliased edge to composite cleanly - the caller sets that
        // blend mode before calling.
        float markerRadius = std::min(std::min(halfWidth, halfHeight) * MARKER_RADIUS_FRAC,
                                      MARKER_RADIUS_MAX);
        mStopMarkerShader.Use();
        for (const auto &stop : GetAnnotatedRect(config).colorStops)
        {
            glm::vec2 localPt = GeometryUtils::GetPointOnRectangle(stop.position, GetAnnotatedGeometry(config));
            glm::mat4 markerModel =
                glm::translate(glm::mat4(1.0f), glm::vec3(center + localPt, 0.0f)) *
                glm::scale(glm::mat4(1.0f), glm::vec3(markerRadius, markerRadius, 1.0f));
            mStopMarker.mvp.Set(proj * markerModel);
            mStopMarker.markerColor.Set(stop.color);
            mStopMarkerVertexArray.DrawArrays(GL_TRIANGLES, 6);
        }
        mStopMarkerShader.Unuse();
    }

    void DebugRenderer::renderWireframe(const glm::mat4 &mvp, const Config &config)
    {
        mWireframeShader.Use();
        mWireframe.mvp.Set(mvp);
        mWireframe.color.Set(config.debug.wireframeColor);
        mWireframeVertexArray.DrawArrays(GL_LINE_LOOP, 4);
        mWireframeShader.Unuse();
    }

    void DebugRenderer::renderSharedBuffer(const SharedBufferView &buffer, const glm::mat4 &proj, int viewportWidth,
                                           int viewportHeight, const Config &config)
    {
        // The inset: the asked-for share of the viewport's width, the
        // buffer's aspect, then shrunk to fit inside the margins on both axes.
        // Whole px, so its frame is one crisp pixel.
        const float texelsW = static_cast<float>(buffer.GetTexels().x);
        const float texelsH = static_cast<float>(buffer.GetTexels().y);
        const float share = std::clamp(config.debug.sharedBufferInsetSize, SHARED_BUFFER_INSET_MIN,
                                       SHARED_BUFFER_INSET_MAX);
        const float roomW = std::max(static_cast<float>(viewportWidth) - 2.0f * SHARED_BUFFER_INSET_MARGIN, 1.0f);
        const float roomH = std::max(static_cast<float>(viewportHeight) - 2.0f * SHARED_BUFFER_INSET_MARGIN, 1.0f);
        float insetW = share * static_cast<float>(viewportWidth);
        float insetH = insetW * texelsH / texelsW;
        const float fit = std::min({1.0f, roomW / insetW, roomH / insetH});
        insetW = std::max(std::floor(insetW * fit), 3.0f);
        insetH = std::max(std::floor(insetH * fit), 3.0f);
        // clang-format off
        const float inset[] = {
            0.0f,   0.0f,     insetW, 0.0f,     insetW, insetH,
            0.0f,   0.0f,     insetW, insetH,   0.0f,   insetH,
        };
        // clang-format on
        mSharedBufferInsetVertexArray.SetVertexData(inset, sizeof(inset), GL_DYNAMIC_DRAW);
        mSharedBufferInsetVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        const glm::mat4 mvp =
            proj * glm::translate(glm::mat4(1.0f), glm::vec3(SHARED_BUFFER_INSET_MARGIN, SHARED_BUFFER_INSET_MARGIN, 0.0f));

        mSharedBufferShader.Use();
        mSharedBuffer.mvp.Set(mvp);
        mSharedBuffer.insetSize.Set(glm::vec2(insetW, insetH));
        mSharedBuffer.frameColor.Set(SHARED_BUFFER_FRAME_COLOR);
        BindSharedBuffer(buffer, 0);
        mSharedBuffer.buffer.Set(0);
        mSharedBufferInsetVertexArray.DrawArrays(GL_TRIANGLES, 6);
        mSharedBufferShader.Unuse();
    }

} // namespace EdgeLighting
