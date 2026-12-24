#ifndef _EDGE_LIGHTING_DROPLETS_RENDERER_H_
#define _EDGE_LIGHTING_DROPLETS_RENDERER_H_

#include "renderer/base-renderer.h"
#include "animation/clock.h"
#include "gl/shader-program.h"
#include "gl/vertex-array.h"

namespace EdgeLighting
{
    /// Rain-on-glass droplets renderer.
    ///
    /// Draws a band-fitted RING whose fragment shader (droplets.frag) paints
    /// self-lit droplets into a band hugging the rounded-rect perimeter.
    ///
    /// The geometry is four strips bounding the band itself - not the
    /// viewport, and not the rect either. The band is thin, so a fullscreen
    /// quad rasterised millions of fragments that computed a band coordinate
    /// and discarded; the ring rasterises roughly what it shades. This pass's
    /// cost is therefore a function of the PERIMETER and the band width, not
    /// of the rect's area and not of the display it lands on.
    /// @ref setupGeometry builds it; the transform in @ref Render places it.
    /// Nothing drawn changes - every fragment the ring drops was discarded by
    /// the shader anyway.
    ///
    /// The droplet field is hashed in screen space under a single global
    /// gravity, so rain falls straight down rather than circulating around the
    /// perimeter. What the followed shape's geometry contributes is the band mask and the
    /// droplet size, which is derived from @c DropletsConfig::bandWidth - that
    /// is what lets the effect hold up in a band only a handful of pixels
    /// thick. Layer amplitudes are weighted by how vertical the local edge is,
    /// so rain streaks down the sides and beads along the top and bottom.
    ///
    /// Drops are self-lit: a faint tinted body plus a crescent rim and a
    /// specular dot. No framebuffer capture, no refraction - the smooth neon
    /// gradient this band lives on has nothing worth refracting anyway.
    ///
    /// Parameters come from @c Config::droplets; the band's side and outline come from
    /// the shape @c DropletsConfig::followShape names: its geometry and its glow side.
    /// A disabled shape hides the band.
    class DropletsRenderer : public BaseRenderer
    {
    public:
        DropletsRenderer() = default;
        virtual ~DropletsRenderer() = default;

        virtual bool Initialize() override;
        virtual void Update(const FrameContext &ctx) override;
        virtual void Render(const FrameContext &ctx) override;
        virtual void OnConfigChanged(const Config &config) override;
        virtual RendererId GetRendererId() const override { return ToId(RendererLayer::DROPLETS); }

    private:
        bool setupShaders();
        void setupGeometry(const Config &config);
        /// @c mDropTime at @p time for @p config's speed; see Update.
        double advanceDropTime(double time, const Config &config);

    private:
        bool mLoggedDangling = false; ///< followShape named no shape at the last change: logged once per change.
        Config mCurrentConfig; ///< Last config seen; @ref setupGeometry sizes the quad from it.
        /// The program's uniforms, resolved once after link in setupShaders.
        typedef struct Uniforms
        {
            Uniform<glm::mat4> mvp;
            Uniform<glm::vec2> rectSize;
            Uniform<glm::vec2> rectCenter;
            Uniform<glm::vec2> viewportOrigin;
            Uniform<float> cornerRadius;
            Uniform<float> dropTime;
            Uniform<float> amount;
            Uniform<int> lanes;
            Uniform<float> bandWidth;
            Uniform<float> bandOffset;
            Uniform<glm::vec4> tint;
            Uniform<int> glowSide;
            Uniform<float> glowSideSoftness;
        } Uniforms;

        ShaderProgram mShaderProgram;
        Uniforms mUniforms;
        VertexArray mVertexArray{"DropletsRenderer"}; ///< Band ring (or one quad when the band has no hole).
        int mVertexCount = 6;                         ///< Vertices @ref setupGeometry last built: 24 for a ring, 6 for a quad.
        /// The field's own time, uDropTime: DropletsConfig::speed integrated
        /// over the clock's time and wrapped by DROPLET_TIME_PERIOD
        /// (PhaseAccumulator), so a speed change slows or speeds the rain
        /// rather than jumping the whole field by time * the change.
        PhaseAccumulator mDropTime;
    };
}

#endif // _EDGE_LIGHTING_DROPLETS_RENDERER_H_
