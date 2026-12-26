#include "renderer/droplets/droplets-renderer.h"
#include "gl/gl-state-scope.h"
#include "gl/gl-state.h"
#include "renderer/droplets/droplets-tuning.h"
#include "renderer/droplets/droplets-band.h"
#include "animation/clock.h"
#include "util/geometry-utils.h"
#include "config/capacities.h"
#include "shaders.h"
#include "util/log-util.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>

namespace EdgeLighting
{
    bool DropletsRenderer::Initialize()
    {
        if (!setupShaders())
        {
            LOG_E("Failed to compile/link DropletsRenderer shaders.");
            return false;
        }
        // mCurrentConfig is whatever the last OnConfigChanged left, usually the
        // host's real config: the effect calls it on registration.
        setupGeometry(mCurrentConfig);
        return true;
    }

    void DropletsRenderer::Update(const FrameContext &ctx)
    {
        // The field's time, every frame, so a speed that moves while the layer
        // is off is integrated as it moved; Render reads it again.
        advanceDropTime(ctx.clockTime, mCurrentConfig);
    }

    double DropletsRenderer::advanceDropTime(double time, const Config &config)
    {
        // The rate in drop-time per clock second.
        return mDropTime.Advance(time, DROPLET_TIME_SCALE * static_cast<double>(config.droplets.speed),
                                 DROPLET_TIME_PERIOD);
    }

    void DropletsRenderer::Render(const FrameContext &ctx)
    {
        // Settings arrive through OnConfigChanged only (see BaseRenderer).
        const Config &config = mCurrentConfig;
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        // The shape the band follows: place, size, corner radius, side and switch.
        const Shape &shape = config.ResolveShape(config.droplets.followShape);
        if (!config.droplets.enable || !shape.enable || viewportWidth <= 0 || viewportHeight <= 0)
        {
            return;
        }

        float halfRectW = shape.geometry.width * 0.5f;
        float halfRectH = shape.geometry.height * 0.5f;
        // Rect centre in framebuffer pixel space (origin at bottom-left, matching
        // gl_FragCoord). A shape's geometry uses a top-left origin, hence the flip.
        glm::vec2 rectCenter(shape.geometry.position.x + halfRectW,
                             static_cast<float>(viewportHeight) - shape.geometry.position.y - halfRectH);

        // The quad is in rect-local px round the origin, so the transform carries
        // geometry.position and a pure move never re-uploads it. The shader shapes
        // everything from gl_FragCoord, so this only decides WHICH fragments are
        // rasterised.
        const glm::mat4 proj = glm::ortho(0.0f, static_cast<float>(viewportWidth),
                                          0.0f, static_cast<float>(viewportHeight), -1.0f, 1.0f);
        const glm::mat4 mvp = proj * glm::translate(glm::mat4(1.0f), glm::vec3(rectCenter, 0.0f));

        // Premultiplied-alpha "over", under the host's clip: the band feathers into
        // the framebuffer at its discard boundary.
        GLStateScope glScope = EnterGLState(ctx);
        GLState &gl = glScope.Get();
        gl.Apply(gl.OnCaller(PipelineState::PremultipliedOver()));

        mShaderProgram.Use();
        mUniforms.mvp.Set(mvp);
        mUniforms.rectSize.Set(glm::vec2(shape.geometry.width, shape.geometry.height));
        mUniforms.rectCenter.Set(rectCenter);
        mUniforms.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
        mUniforms.cornerRadius.Set(GeometryUtils::GetEffectiveCornerRadius(shape.geometry));
        // The field's own time, the speed integrated (mDropTime) and wrapped in
        // double before it becomes a float: see DROPLET_HASH_ROWS for why the wrap
        // leaves no seam.
        const double dropTime = advanceDropTime(ctx.clockTime, config);
        mUniforms.dropTime.Set(static_cast<float>(dropTime));
        mUniforms.amount.Set(config.droplets.amount);
        mUniforms.lanes.Set(std::clamp(config.droplets.lanes, 1, Limits::DROPLET_LANES));
        mUniforms.bandWidth.Set(config.droplets.bandWidth);
        mUniforms.bandOffset.Set(config.droplets.bandOffset);
        mUniforms.tint.Set(config.droplets.tint);
        // The band's side-mask is the followed shape's own glow side.
        mUniforms.glowSide.Set(static_cast<int>(shape.glowSide));
        mUniforms.glowSideSoftness.Set(shape.glowSideSoftness);

        mVertexArray.DrawArrays(GL_TRIANGLES, mVertexCount);

        mShaderProgram.Unuse();
    }

    void DropletsRenderer::OnConfigChanged(const Config &config)
    {
        // The ring is rebuilt when the rect or the band's extent moves; every other
        // droplet parameter is a per-frame uniform. The band is compared as the
        // extent setupGeometry builds from (GetBandExtent), not as a list of the
        // fields behind it, so the gate cannot miss one.
        bool dangling = false;
        const Shape &shape = config.ResolveShape(config.droplets.followShape, &dangling);
        const Shape &lastShape = mCurrentConfig.ResolveShape(mCurrentConfig.droplets.followShape);
        const bool geometryDirty = shape.geometry != lastShape.geometry ||
                                   DropletsBand::GetBandExtent(config) != DropletsBand::GetBandExtent(mCurrentConfig);
        if (dangling != mLoggedDangling)
        {
            if (dangling)
            {
                LOG_W("DropletsRenderer: followShape %u names no shape - following the first shape.",
                      config.droplets.followShape);
            }
            mLoggedDangling = dangling;
        }

        mCurrentConfig = config;

        // Before Initialize there may be no GL: record the config only, and
        // Initialize builds the band from it. No program means not initialised.
        if (geometryDirty && mShaderProgram.IsValid())
        {
            setupGeometry(config);
        }
    }

    bool DropletsRenderer::setupShaders()
    {
        // Reuses the shared vertex shader (uMVP + aPos -> vPos) so the
        // pane quad lives in the same rect-local space as the glow quad.
        mShaderProgram = ShaderProgram(ShaderSource::QUAD_VERT_SRC,
                                       ShaderSource::DROPLETS_FRAG_SRC,
                                       "DropletsRenderer");
        // Resolved once per link; a program that failed to build gives null
        // handles that ignore every write.
        mUniforms = Uniforms{mShaderProgram.Resolve<glm::mat4>("uMVP"),
                             mShaderProgram.Resolve<glm::vec2>("uRectSize"),
                             mShaderProgram.Resolve<glm::vec2>("uRectCenter"),
                             mShaderProgram.Resolve<glm::vec2>("uViewportOrigin"),
                             mShaderProgram.Resolve<float>("uCornerRadius"),
                             mShaderProgram.Resolve<float>("uDropTime"),
                             mShaderProgram.Resolve<float>("uAmount"),
                             mShaderProgram.Resolve<int>("uLanes"),
                             mShaderProgram.Resolve<float>("uBandWidth"),
                             mShaderProgram.Resolve<float>("uBandOffset"),
                             mShaderProgram.Resolve<glm::vec4>("uTint"),
                             mShaderProgram.Resolve<int>("uGlowSide"),
                             mShaderProgram.Resolve<float>("uGlowSideSoftness")};
        return mShaderProgram.IsValid();
    }

    void DropletsRenderer::setupGeometry(const Config &config)
    {
        // A RING of four strips round the band, in rect-local px centred on the
        // origin (DropletsBand::BuildBandStrips): the band hugs the perimeter, so a
        // fullscreen quad would spend almost every fragment on a discard.
        //
        // Measured on an 800x600 rect in a 1600x1200 viewport, for a band of ~100k
        // px: ~1.9M fragments for a fullscreen quad, ~140k for the ring.
        const std::vector<float> strips = DropletsBand::BuildBandStrips(config);
        mVertexCount = static_cast<int>(strips.size() / 2);
        mVertexArray.SetVertexData(strips.data(), strips.size() * sizeof(float));
        mVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
    }
}
