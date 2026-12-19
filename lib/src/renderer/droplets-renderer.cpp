#include "renderer/droplets-renderer.h"
#include "gl/gl-state-scope.h"
#include "gl/gl-state.h"
#include "renderer/droplets-tuning.h"
#include "animation/clock.h"
#include "util/geometry-utils.h"
#include "shaders.h"
#include "util/log-util.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>

namespace EdgeLighting
{
    namespace
    {
        /// The signed-distance interval, in px from the rect edge, that
        /// @c droplets.frag can write into. Its early bail discards everything
        /// else, so this is exactly what the geometry has to cover - and
        /// exactly what it may leave out.
        typedef struct BandExtent
        {
            float inner; ///< Nearest distance written (negative = inside the rect).
            float outer; ///< Furthest distance written.

            bool operator==(const BandExtent &o) const { return inner == o.inner && outer == o.outer; }
            bool operator!=(const BandExtent &o) const { return !(*this == o); }
        } BandExtent;

        /// @ref BandExtent for the live glow side.
        ///
        /// This inverts the shader's @c BandAcross for sd over the window it
        /// keeps, @c across in [-GUARD, 1 + GUARD] (@ref DROPLET_BAND_GUARD,
        /// shared with it verbatim through droplets-tuning.h):
        ///
        ///   INSIDE   across = (-sd - offset) / bw
        ///   OUTSIDE  across = ( sd - offset) / bw
        ///   BOTH     across = ( sd + bw / 2 - offset) / bw
        ///
        /// The if / if / fallthrough shape is the shader's own, deliberately:
        /// "anything that is not INSIDE or OUTSIDE is BOTH" then holds on both
        /// sides, so no glow side can ever reach a different branch here than
        /// it does there. A switch with a default would let the two disagree.
        ///
        /// The quad this used to build only needed @c outer - it was centred
        /// on the rect and grown, so its interior was covered whatever the
        /// side. The ring cuts a hole, so @c inner has to be right too, and
        /// being loose about it costs coverage rather than just fill.
        inline BandExtent GetBandExtent(const Config &config)
        {
            const Shape &shape = config.ResolveShape(config.droplets.followShape);
            // The shader floors the band at 1 px (`max(uBandWidth, 1.0)`) and
            // then divides by it, so the CPU has to floor it identically or
            // the two disagree about where `across` 1.0 sits.
            const float bw = std::max(config.droplets.bandWidth, 1.0f);
            const float offset = config.droplets.bandOffset;
            const float guard = static_cast<float>(DROPLET_BAND_GUARD);
            const float lo = -guard;       ///< Lowest `across` the shader keeps.
            const float hi = 1.0f + guard; ///< Highest.

            if (shape.glowSide == GlowSide::INSIDE)
            {
                // Negating flips the ends, so hi gives the inner bound here.
                return {-(offset + hi * bw), -(offset + lo * bw)};
            }
            if (shape.glowSide == GlowSide::OUTSIDE)
            {
                return {offset + lo * bw, offset + hi * bw};
            }
            return {offset + (lo - 0.5f) * bw, offset + (hi - 0.5f) * bw};
        }

        /// How far in from the straight-edged box of a rounded rect with radius
        /// r the largest INSCRIBED axis-aligned box sits: r * (1 - 1/sqrt(2)).
        ///
        /// The inscribed box touches the 45-degree point of each corner arc.
        /// The ring's hole is a rounded rect, but the strips that surround it
        /// are axis-aligned, so the hole they may leave uncovered is this box
        /// and not the rounded shape itself - the difference is four corner
        /// slivers, which the strips cover rather than omit.
        constexpr float CORNER_INSET = 0.292893219f;

        /// Rasterisation slack, in px, on every boundary the geometry derives.
        /// The shader's bound is a hard discard, not a fade, so this only has
        /// to absorb pixel-centre rounding.
        constexpr float SAFETY_PX = 1.0f;
    }

    bool DropletsRenderer::Initialize()
    {
        if (!setupShaders())
        {
            LOG_E("Failed to compile/link DropletsRenderer shaders.");
            return false;
        }
        // mCurrentConfig is whatever the last OnConfigChanged left - the effect
        // calls it on registration, so by here it is usually the host's real
        // config rather than the defaults. Either way the quad exists from
        // this point on, and OnConfigChanged re-sizes it on every change.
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
        // The rate in drop-time per clock second. At speed 1 the product is
        // DROPLET_TIME_SCALE exactly, so a constant speed reads the
        // `time * DROPLET_TIME_SCALE * speed` it always did.
        return mDropTime.Advance(time, DROPLET_TIME_SCALE * static_cast<double>(config.droplets.speed),
                                 DROPLET_TIME_PERIOD);
    }

    void DropletsRenderer::Render(const FrameContext &ctx)
    {
        // Settings arrive through OnConfigChanged only (see BaseRenderer).
        const Config &config = mCurrentConfig;
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        // The shape the band follows: its place, size, corner radius and side,
        // and its switch - a shape that is off hides the layer (E1).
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

        // The quad is built in rect-local px around the origin (@ref
        // setupGeometry), so the transform is just "put the origin at the rect
        // centre" under a projection that maps px 1:1 onto gl_FragCoord. This
        // is what carries geometry.position - setupGeometry does not read it,
        // which is why a pure move never re-uploads the quad.
        //
        // The shader shapes everything from gl_FragCoord, not vPos, so the
        // transform only decides WHICH fragments are rasterised. Every one it
        // drops was discarded by the shader anyway.
        const glm::mat4 proj = glm::ortho(0.0f, static_cast<float>(viewportWidth),
                                          0.0f, static_cast<float>(viewportHeight), -1.0f, 1.0f);
        const glm::mat4 mvp = proj * glm::translate(glm::mat4(1.0f), glm::vec3(rectCenter, 0.0f));

        // Premultiplied-alpha "over" - the band feathers into the existing
        // framebuffer at its discard boundary - under the host's clip. The
        // whole state, so nothing of the host's is a precondition.
        GLStateScope glScope = EnterGLState(ctx);
        GLState &gl = glScope.Get();
        gl.Apply(gl.OnCaller(PipelineState::PremultipliedOver()));

        mShaderProgram.Use();
        mUniforms.mvp.Set(mvp);
        mUniforms.rectSize.Set(glm::vec2(shape.geometry.width, shape.geometry.height));
        mUniforms.rectCenter.Set(rectCenter);
        mUniforms.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
        mUniforms.cornerRadius.Set(GeometryUtils::GetEffectiveCornerRadius(shape.geometry));
        // The field's own time, wrapped in double before it becomes a float:
        // see DROPLET_HASH_ROWS for why the wrap leaves no seam. The speed is
        // integrated rather than multiplied by the time (mDropTime): a changed
        // speed used to jump the whole field by time * the change.
        const double dropTime = advanceDropTime(ctx.clockTime, config);
        mUniforms.dropTime.Set(static_cast<float>(dropTime));
        mUniforms.amount.Set(config.droplets.amount);
        mUniforms.lanes.Set(std::max(config.droplets.lanes, 1));
        mUniforms.bandWidth.Set(config.droplets.bandWidth);
        mUniforms.bandOffset.Set(config.droplets.bandOffset);
        mUniforms.tint.Set(config.droplets.tint);
        // The band's side-mask is the followed shape's own glow side - there
        // is no droplet-side duplicate. Change the shape's side (or softness)
        // and the wet region re-masks automatically.
        mUniforms.glowSide.Set(static_cast<int>(shape.glowSide));
        mUniforms.glowSideSoftness.Set(shape.glowSideSoftness);

        mVertexArray.DrawArrays(GL_TRIANGLES, mVertexCount);

        mShaderProgram.Unuse();
    }

    void DropletsRenderer::OnConfigChanged(const Config &config)
    {
        // The ring is sized from the rect's extents and the band's extent, so
        // it is rebuilt when either moves and left alone otherwise - every
        // other droplet parameter is a per-frame uniform. Dragging Rain Amount
        // or Speed must not re-upload a VBO.
        //
        // The band is compared as the extent setupGeometry builds from
        // (GetBandExtent), not as a list of the fields behind it, so the gate
        // cannot miss one. It did: the extent follows Shape::glowSide as
        // well as the band's width and offset, and a gate on those two alone
        // kept the ring built for the old side - switching OUTSIDE to INSIDE
        // drew 8409 of a fresh renderer's 12891 lit px, the inner third of the
        // band falling into the old ring's hole.
        //
        // geometry.position is compared along with the rest of RectGeometry
        // even though setupGeometry ignores it (Render's transform carries the
        // position instead): one redundant rebuild on a move is cheaper than a
        // gate that silently stops matching if the ring ever grows a
        // dependency on it.
        bool dangling = false;
        const Shape &shape = config.ResolveShape(config.droplets.followShape, &dangling);
        const Shape &lastShape = mCurrentConfig.ResolveShape(mCurrentConfig.droplets.followShape);
        const bool geometryDirty = shape.geometry != lastShape.geometry ||
                                   GetBandExtent(config) != GetBandExtent(mCurrentConfig);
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

        if (geometryDirty)
        {
            setupGeometry(config);
        }
    }

    bool DropletsRenderer::setupShaders()
    {
        // Reuses the standard neon vertex shader (uMVP + aPos -> vPos) so the
        // pane quad lives in the same rect-local space as the glow quad.
        mShaderProgram = ShaderProgram(ShaderSource::NEON_VERT_SRC,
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
        // A RING of four strips around the band, in rect-local px centred on
        // the origin - not a fullscreen quad, and no longer a solid one.
        //
        // The band is a thin rounded ring hugging the perimeter, so a
        // fullscreen quad spent almost every fragment computing a band
        // coordinate and discarding: on an 800x600 rect in a 1600x1200
        // viewport, ~1.9M invocations to shade a band of ~100k. Bounding the
        // geometry by the rect took that to ~570k; cutting the rect's own
        // interior out takes it to ~140k. Neither changes a drawn pixel -
        // everything removed was discarded by the shader anyway.
        const BandExtent band = GetBandExtent(config);

        const RectGeometry &geometry = config.ResolveShape(config.droplets.followShape).geometry;
        const float halfW = geometry.width * 0.5f;
        const float halfH = geometry.height * 0.5f;

        // Outer bound. Offsetting the rounded rect outward by the furthest
        // distance written gives a shape contained in the axis-aligned box of
        // these half-extents, whatever the corner radius. Floored at zero: a
        // band that sits far enough inside erodes the rect away entirely, and
        // a zero-size ring correctly draws nothing.
        const float ox = std::max(halfW + band.outer + SAFETY_PX, 0.0f);
        const float oy = std::max(halfH + band.outer + SAFETY_PX, 0.0f);

        // Inner bound - the hole. Offsetting the rounded rect by band.inner
        // gives a rounded rect of these half-extents and this radius; the ring
        // may only omit what fits strictly inside it.
        //
        // The effective radius is the one the shader is handed, so the two
        // agree on the shape being offset. It never exceeds min(halfW, halfH),
        // and the offset moves radius and half-extents together, so holeR
        // cannot outgrow the box it rounds.
        const float radius = GeometryUtils::GetEffectiveCornerRadius(geometry);
        const float holeR = std::max(radius + band.inner, 0.0f);
        const float ix = halfW + band.inner - holeR * CORNER_INSET - SAFETY_PX;
        const float iy = halfH + band.inner - holeR * CORNER_INSET - SAFETY_PX;

        if (ix <= 0.0f || iy <= 0.0f)
        {
            // The band reaches the middle - a BOTH or INSIDE band as wide as
            // the rect, or a deep negative offset - so there is no hole to
            // cut. One quad, which is what the ring degenerates to.
            // clang-format off
            const float quad[] = {
                -ox,  oy,  -ox, -oy,   ox, -oy,
                -ox,  oy,   ox, -oy,   ox,  oy,
            };
            // clang-format on
            mVertexCount = 6;
            mVertexArray.SetVertexData(quad, sizeof(quad));
            mVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
            return;
        }

        // Four strips tiling the outer box minus the hole: top and bottom run
        // the full width, left and right fill the remaining height between
        // them.
        //
        // They must TILE, not merely cover. The pass blends premultiplied, so
        // a pixel covered by two strips would be composited twice and come out
        // brighter - a visible seam, not just wasted fill. Sharing exact edge
        // coordinates is what prevents that: GL's fill rule hands a pixel on a
        // shared edge to exactly one of the two triangles. Perturb one of these
        // values without the other and the guarantee is gone in both
        // directions - a bright seam, or a missing pixel line.
        // clang-format off
        const float ring[] = {
            // top strip: full width, above the hole
            -ox,  oy,  -ox,  iy,   ox,  iy,
            -ox,  oy,   ox,  iy,   ox,  oy,
            // bottom strip: full width, below the hole
            -ox, -iy,  -ox, -oy,   ox, -oy,
            -ox, -iy,   ox, -oy,   ox, -iy,
            // left strip: between the two, left of the hole
            -ox,  iy,  -ox, -iy,  -ix, -iy,
            -ox,  iy,  -ix, -iy,  -ix,  iy,
            // right strip: between the two, right of the hole
             ix,  iy,   ix, -iy,   ox, -iy,
             ix,  iy,   ox, -iy,   ox,  iy,
        };
        // clang-format on

        mVertexCount = 24;
        mVertexArray.SetVertexData(ring, sizeof(ring));
        mVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
    }
}
