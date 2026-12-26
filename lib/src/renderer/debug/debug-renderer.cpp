#include "renderer/debug/debug-renderer.h"
#include "gl/gl-state-scope.h"
#include "gl/gl-state.h"
#include "gl/pipeline-state.h"
#include "buffer/shared-buffer-view.h"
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
        /// Strip size as a fraction of the rect: 60% of the width, and a sixth of
        /// the height capped at 20 px half-height.
        constexpr float STRIP_HALF_WIDTH_FRAC = 0.6f;
        constexpr float STRIP_HALF_HEIGHT_DIV = 6.0f;
        constexpr float STRIP_HALF_HEIGHT_MAX = 20.0f;

        /// Marker radius as a fraction of the smaller half-extent, capped.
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
        /// layer's one named read of neon config. @c DebugConfig::rect is an index,
        /// clamped to the rects that are DRAWN; an empty group gives a default
        /// rect.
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

        /// Whether the glow the strip and the dots describe is drawn: the annotated
        /// rect, its shape and the neon layer are on, and the neon is not in its
        /// fill-only mode.
        inline bool IsAnnotatedGlowVisible(const Config &config)
        {
            const NeonRectConfig &rect = GetAnnotatedRect(config);
            return config.neon.enable && !config.neon.rects.empty() && rect.enable && config.GetShapeOf(rect).enable &&
                   !config.debug.opaqueOnly;
        }

        /// Whether the LUT strip will be drawn this frame, and so whether this
        /// renderer's own ring is worth maintaining: only
        /// @ref DebugRenderer::renderGradientLUTStrip samples @c mGradientLUT. One
        /// predicate, shared by the upload and the draw, so the two cannot drift.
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
        // Unconditional, unlike the show in OnConfigChanged: a host whose config
        // never changes after registration gets no call there with a valid shader,
        // so this is the only upload the strip would ever have.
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
        // Every frame, whether or not the strip is shown, as the neon advances its
        // own, so the two agree when it comes back.
        advanceHuePhases(ctx.clockTime, config);

        // This renderer's own copy of the ring at the clock's time: a pure function
        // of (stops, overlay, time), the same one the neon evaluates. Only while
        // the strip is on screen, since nothing else samples it.
        // Not before Initialize, which uploads it: there may be no GL yet.
        mClockTime = ctx.clockTime;
        if (IsStripVisible(config) && mLUTDebugShader.IsValid())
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

        // Nothing selected: checked before any matrix work.
        //
        // The strip and the markers ANNOTATE the glow, so with no glow they are
        // suppressed: neon off, or the fill-only debug mode. The box annotates the
        // GEOMETRY and survives both.
        const bool glowVisible = IsAnnotatedGlowVisible(config);
        // The same predicate the ring's upload gates on, so the strip is never
        // drawn from a stale ring.
        const bool wantStrip = IsStripVisible(config);
        const bool wantMarkers = config.debug.showColorStops && glowVisible &&
                                 !GetAnnotatedRect(config).colorStops.empty();
        // A shape that is off hides its box, like every other follower.
        const bool wantBox = config.debug.showWireframe && GetBoxShape(config).enable;
        // This frame's shared buffer: the effect runs every layer's offscreen phase
        // before any layer composites. Not ready while there is no glow, so no glow
        // test.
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

        // Full-resolution throughout, whatever the neon's resolution scale: these
        // annotate the FINAL composited image. `center` places all of them, so they
        // stay aligned with each other and with the glow. Viewport y runs down in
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
            // Unblended: a 1 px line wants no coverage blending.
            gl.Apply(gl.OnCaller(PipelineState::Opaque()));
            renderWireframe(boxMvp, config);
        }
        if (wantStrip)
        {
            // Unblended: the strip overwrites the glow so it stays readable.
            gl.Apply(gl.OnCaller(PipelineState::Opaque()));
            renderGradientLUTStrip(mvp, time);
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
        // Only the geometry sizes the strip; the markers read the config at draw
        // time. Before mCurrentConfig is overwritten.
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

        // Only while the strip is drawn: it is the ring's one consumer, and off by
        // default. Becoming visible is itself a config change, so the show it needs
        // arrives with it.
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
        // Both reuse the shared vertex shader (uMVP + aPos -> vPos), so the strip
        // respects the glow's transform and each marker is placed by its own model
        // matrix.
        mLUTDebugShader = ShaderProgram(ShaderSource::QUAD_VERT_SRC,
                                        ShaderSource::NEON_LUT_DEBUG_FRAG_SRC,
                                        "DebugRenderer.LUTDebug");
        mStopMarkerShader = ShaderProgram(ShaderSource::QUAD_VERT_SRC,
                                          ShaderSource::NEON_STOP_MARKER_FRAG_SRC,
                                          "DebugRenderer.StopMarker");
        // The box keeps its own minimal vertex shader: a line list has nothing to
        // interpolate.
        mWireframeShader = ShaderProgram(ShaderSource::WIREFRAME_VERT_SRC,
                                         ShaderSource::WIREFRAME_FRAG_SRC,
                                         "DebugRenderer.Wireframe");
        // The shared-buffer inset reuses the shared vertex shader too: its quad
        // is placed by uMVP and the fragment reads vPos as inset-local px.
        mSharedBufferShader = ShaderProgram(ShaderSource::QUAD_VERT_SRC,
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
        // Unit quad for the per-stop markers, [-1,+1] on both axes: uMVP scales and
        // translates it to each stop, and the marker shader treats vPos as disc
        // space. It never changes, so it is uploaded once.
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
        // Full-res: the strip annotates the composited frame.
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
        // Bounding box: four corners, drawn as a GL_LINE_LOOP. Sharp even with a
        // cornerRadius: it shows the extent the config asked for.
        // clang-format off
        float boxVerts[] = {
            -halfW,  halfH,   halfW,  halfH,
             halfW, -halfH,  -halfW, -halfH,
        };
        // clang-format on
        mWireframeVertexArray.SetVertexData(boxVerts, sizeof(boxVerts));
        mWireframeVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
    }

    void DebugRenderer::renderGradientLUTStrip(const glm::mat4 &mvp, double time)
    {
        // Overwrites the neon within the strip (the caller draws it unblended), so
        // the ring is readable whatever the glow's brightness.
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
        // Draws a disc in each stop's colour at its perimeter position. The caller
        // sets the straight-alpha blend its ring and antialiased edge need.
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
