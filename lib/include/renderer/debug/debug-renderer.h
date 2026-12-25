#ifndef _EDGE_LIGHTING_DEBUG_RENDERER_H_
#define _EDGE_LIGHTING_DEBUG_RENDERER_H_

#include "renderer/base-renderer.h"
#include "animation/clock.h"
#include "gl/shader-program.h"
#include "gl/vertex-array.h"
#include "renderer/lut/gradient-ring-lut.h"
#include "config/config.h"
#include <glm/glm.hpp>
#include <array>

namespace EdgeLighting
{
    /// Debug annotations, drawn over whatever is already on the target. Four
    /// overlays, each behind a flag of @c DebugConfig:
    ///   - the baked colour ring as a strip at the rect's centre
    ///     (@c showGradientLUT),
    ///   - a disc per colour stop at its perimeter position (@c showColorStops),
    ///   - a 1 px sharp bounding box round a shape (@c showWireframe),
    ///   - the neon's shared buffer as an inset in the bottom-left corner
    ///     (@c showSharedBuffer), read from the @ref SharedBufferRegistry like any
    ///     other reader's.
    ///
    /// The strip, the discs and the glow should agree: the ring the shader
    /// samples, where each stop lands, and the result.
    ///
    /// Register it last: it annotates what the layers under it drew. Always
    /// full resolution.
    ///
    /// The one layer besides the neon that reads @c Config::neon: it annotates
    /// the rect @c debug.rect names, and needs that rect's stops, blend space and
    /// hue rate. The box goes round the shape @c debug.shape names.
    /// has to read that layer's state.
    class DebugRenderer : public BaseRenderer
    {
    public:
        DebugRenderer() = default;
        virtual ~DebugRenderer() = default;

        virtual bool Initialize() override;
        virtual void Update(const FrameContext &ctx) override;
        virtual void Render(const FrameContext &ctx) override;
        virtual void OnConfigChanged(const Config &config) override;

        /// The hue phase of the rect @c debug.rect annotates at @p time, in
        /// [0, 1): what the strip scrolls by. The accumulators advance in
        /// @ref Update; asking again for the same time moves nothing. Public so
        /// a CPU test reads what the strip is handed without drawing it.
        float GetStripHuePhase(double time);
        virtual RendererId GetRendererId() const override { return ToId(RendererLayer::DEBUG); }

    private:
        bool setupShaders();

        /// Show the strip's ring for @p config's annotated rect (DebugConfig::rect) at @c mClockTime.
        void showRing(const Config &config);
        /// Upload the static unit quad every colour-stop marker is drawn from.
        /// Called once from @ref Initialize "Initialize": the geometry reaches each
        /// marker through its own model matrix, so unlike @ref setupGeometry's
        /// quads the vertices never change.
        void setupStopMarkerQuad();
        /// Size the strip and the bounding box to the current geometry. The
        /// markers are not here - see @ref setupStopMarkerQuad.
        void setupGeometry(const Config &config);

        // Render applies the whole PipelineState before each overlay, since they want
        // different blends, and never retargets the framebuffer.

        /// Advance every rect index's hue phase to @p time (see @c mHuePhases).
        void advanceHuePhases(double time, const Config &config);

        /// The baked ring as a strip at the geometry's centre. Caller guards on
        /// @c showGradientLUT.
        /// @pre Blending disabled - the strip overwrites the glow beneath it.
        void renderGradientLUTStrip(const glm::mat4 &mvp, double time);

        /// One filled disc per colour stop at its perimeter position.
        /// Caller guards on @c showColorStops + a non-empty list.
        /// @pre Straight-alpha blending, for the discs' anti-aliased edges.
        /// @note Takes @p proj, not the composed mvp: every marker gets its own
        ///       model matrix, so it needs the projection un-premultiplied.
        void renderColorStopMarkers(const glm::mat4 &proj, const glm::vec2 &center,
                                    float halfWidth, float halfHeight, const Config &config);

        /// The 1 px bounding box. Caller guards on @c showWireframe.
        /// @pre Blending disabled.
        void renderWireframe(const glm::mat4 &mvp, const Config &config);

        /// The neon's shared buffer @p buffer as an opaque inset in the bottom-left
        /// corner, sized by @c sharedBufferInsetSize, one block per texel, in a 1 px
        /// frame. Read with texelFetch: the shared texture's filter is not ours to
        /// change. Caller guards on @c showSharedBuffer and a ready buffer.
        /// @pre Blending disabled - the inset overwrites what is under it.
        void renderSharedBuffer(const SharedBufferView &buffer, const glm::mat4 &proj, int viewportWidth,
                                int viewportHeight, const Config &config);

    private:
        Config mCurrentConfig;
        /// The four programs' uniforms, resolved once after link.
        typedef struct LUTDebugUniforms
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec2> stripHalfSize;
            Uniform<float> huePhase;
            Uniform<int> gradientLUT;
        } LUTDebugUniforms;
        typedef struct StopMarkerUniforms
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec4> markerColor;
        } StopMarkerUniforms;
        typedef struct WireframeUniforms
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec4> color;
        } WireframeUniforms;
        typedef struct SharedBufferUniforms
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec2> insetSize;
            Uniform<glm::vec4> frameColor;
            Uniform<int> buffer;
        } SharedBufferUniforms;

        LUTDebugUniforms mLUTDebug;
        StopMarkerUniforms mStopMarker;
        WireframeUniforms mWireframe;
        SharedBufferUniforms mSharedBuffer;

        ShaderProgram mLUTDebugShader;                                                ///< LUT strip (neon-lut-debug.frag).
        ShaderProgram mStopMarkerShader;                                              ///< Per-stop marker (neon-stop-marker.frag).
        ShaderProgram mWireframeShader;                                               ///< Bounding box (wireframe.frag).
        ShaderProgram mSharedBufferShader;                                            ///< Shared-buffer inset (shared-buffer-debug.frag).
        VertexArray mLUTStripVertexArray{"DebugRenderer.LUTStrip"};                   ///< Small centred quad, sized to the rect.
        VertexArray mStopMarkerVertexArray{"DebugRenderer.StopMarker"};               ///< Unit quad ([-1,+1]), scaled per marker.
        VertexArray mWireframeVertexArray{"DebugRenderer.Wireframe"};                 ///< 4 corners, drawn as GL_LINE_LOOP.
        VertexArray mSharedBufferInsetVertexArray{"DebugRenderer.SharedBufferInset"}; ///< The inset quad, inset-local px; uploaded each frame it is drawn.
        glm::vec2 mLUTStripHalfSize{0.0f};                                            ///< Half extents of the strip in local px (matches mLUTStripVertexArray).

        /// This renderer's own bake of the annotated rect's ring, from the inputs the
        /// neon bakes from, cross-fade included (@c NeonRectConfig::colorTransition at
        /// the clock's time). A second 1 KB texture, so that neither renderer reaches
        /// into the other.
        GradientRingLUT mGradientLUT;

        /// The clock time of the last @ref Update, which is what a config change between
        /// frames shows the ring at.
        double mClockTime = 0.0;

        /// One hue phase per neon rect index, each integrating that rect's
        /// NeonRectConfig::hueRotationRate as the neon instance of that index does,
        /// all advanced in @ref Update, shown or not - so switching @c debug.rect
        /// shows the phase that rect's glow has. An index past the drawn rects is
        /// reset, as the neon builds a fresh accumulator with the instance.
        std::array<PhaseAccumulator, MAX_NEON_RECTS> mHuePhases;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_DEBUG_RENDERER_H_
