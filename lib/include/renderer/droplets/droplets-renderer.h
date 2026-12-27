#ifndef _EDGE_LIGHTING_DROPLETS_RENDERER_H_
#define _EDGE_LIGHTING_DROPLETS_RENDERER_H_

#include "renderer/base-renderer.h"
#include "animation/clock.h"
#include "gl/shader-program.h"
#include "gl/vertex-array.h"

namespace EdgeLighting
{
    /// Rain-on-glass droplets in a band hugging the perimeter of a shape.
    ///
    /// The geometry is a ring of four strips bounding the band
    /// (DropletsBand::BuildBandStrips), so the pass costs what the perimeter and
    /// the band's width cost, not the rect's area or the display's.
    ///
    /// The droplet field is hashed in screen space under one gravity, so rain
    /// falls straight down: it streaks along vertical edges and beads along
    /// horizontal ones. Droplet size follows @c DropletsConfig::bandWidth. Drops
    /// are self-lit (a tinted body, a crescent rim, a specular dot); nothing
    /// behind them is captured or refracted.
    ///
    /// Parameters come from @c Config::droplets; the outline and the glow side
    /// from the shape @c DropletsConfig::followShape names. A disabled shape
    /// hides the band.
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
        /// @c mDropTime at @p time for @p config's speed.
        double advanceDropTime(double time, const Config &config);

    private:
        bool mLoggedDangling = false; ///< followShape named no shape at the last change: logged once per change.
        Config mCurrentConfig; ///< Last config seen; @ref setupGeometry builds the band from it.
        /// The program's uniforms, resolved once after link.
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
        /// @c uDropTime: DropletsConfig::speed integrated over the clock's time and
        /// wrapped by DROPLET_TIME_PERIOD, so a speed change changes the pace rather
        /// than jumping the field.
        PhaseAccumulator mDropTime;
    };
}

#endif // _EDGE_LIGHTING_DROPLETS_RENDERER_H_
