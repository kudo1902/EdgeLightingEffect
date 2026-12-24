#ifndef _NEON_SCALE_CHECK_INSTANCES_COMMON_H_
#define _NEON_SCALE_CHECK_INSTANCES_COMMON_H_

// What `instances` and `notch` share: the rects of a case (RectSpec, BuildRects,
// RectsAt and the configs of the one effect and of each rect alone), the effects
// that draw them, and the probe that reads the neon's shared buffer back.
// Everything is inline; include it from a .cpp that has `using namespace
// NeonScaleCheck::InstancesCommon`.

#include "probe-id.h"

#include "config-shapes.h"
#include "harness.h"
#include "scenes.h"

#include "buffer/shared-buffer-registry.h"
#include "buffer/shared-buffer.h"
#include "renderer/base-renderer.h"
#include "renderer/neon/neon-renderer.h"
#include "gl/capture-util.h"

#include "pass-recorder.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace NeonScaleCheck
{
    namespace InstancesCommon
    {
    static const float DT = 1.0f / 60.0f;

    /// Frames per timed run of --time: frames are 0.04-0.6 ms here, so many are needed
    /// before a mean is steadier than the difference it is looking for.
    static const int TIMED_FRAMES = 300;

    /// What moves between the frames of a case.
    typedef enum class Motion
    {
        STILL,
        HUE,
        INTENSITY,
        /// Every rect slides across the viewport (alternating directions, the odd ones
        /// also up and down), partly off screen at both ends, so the instances'
        /// regions move, resize against the viewport's edge and reallocate while
        /// the frames are compared (step 4 of the multi-rect plan).
        MOVE,
    } Motion;

    inline const char *MotionName(Motion m)
    {
        return m == Motion::STILL ? "still"
                                  : (m == Motion::HUE ? "hue" : (m == Motion::INTENSITY ? "intensity" : "move"));
    }

    /// One rect of a case: its geometry and per-rect config (kept apart so
    /// the cases read as before; Group() folds them into a NeonRectConfig)
    /// and the layer scale it was built with (the group takes rects[0]'s).
    typedef struct RectSpec
    {
        RectGeometry geometry;
        GlowSide glowSide = GlowSide::BOTH;     ///< The shape's one-sided cut
        float glowSideSoftness = 0.0f;
        NeonRectConfig neon;
        float scale = 0.5f;
    } RectSpec;

    inline NeonRectConfig AsRect(const RectSpec &spec)
    {
        return spec.neon;
    }

    /// The shape a spec's rect is drawn on: its own, so rect i sits on shape i.
    inline ToolShapes::ShapeData AsShape(const RectSpec &spec)
    {
        return ToolShapes::MakeShape(spec.geometry, spec.glowSide, spec.glowSideSoftness);
    }

    /// One case's rects, back to front, as the frame's own config: one
    /// group, the layer's scale being rects[0]'s.
    inline Config MultiConfig(const std::vector<RectSpec> &rects)
    {
        Config c = BaseConfig();
        c.neon.resolutionScale = rects[0].scale;
        ToolShapes::ClearRects(c);
        for (const RectSpec &spec : rects)
        {
            ToolShapes::AddRectOnShape(c, AsRect(spec), AsShape(spec));
        }
        return c;
    }

    /// Rect @p k alone, as the renderer draws it inside the stack: the
    /// layer's scale (the group's), and the opaque ALL only on the
    /// backmost enabled rect (D8).
    inline Config SingleConfig(const std::vector<RectSpec> &rects, size_t k)
    {
        size_t firstEnabled = rects.size();
        for (size_t i = 0; i < rects.size(); ++i)
        {
            if (rects[i].neon.enable)
            {
                firstEnabled = i;
                break;
            }
        }
        Config c = BaseConfig();
        c.neon.resolutionScale = rects[0].scale;
        c.neon.rects[0] = AsRect(rects[k]);
        ToolShapes::AssignShape(c, 0, AsShape(rects[k]));
        if (k != firstEnabled && c.neon.rects[0].opaqueMode == OpaqueMode::ALL)
        {
            c.neon.rects[0].opaqueMode = OpaqueMode::NONE;
        }
        return c;
    }

    /// The frame the rects of a case are in at @p frame: the hue rates and
    /// intensity pulses of the motion, and the on / off schedule.
    inline std::vector<RectSpec> RectsAt(const std::vector<RectSpec> &base, Motion motion, int frame, int variant,
                                  bool schedule = true)
    {
        std::vector<RectSpec> rects = base;
        static const float HUE_RATES[] = {0.5f, -0.3f, 0.2f, 0.7f};
        for (size_t i = 0; i < rects.size(); ++i)
        {
            NeonRectConfig &n = rects[i].neon;
            if (motion == Motion::HUE)
            {
                n.hueRotationRate = HUE_RATES[i % 4];
            }
            else if (motion == Motion::INTENSITY)
            {
                n.intensity = base[i].neon.intensity * (1.0f + 0.1f * std::sin(0.7f * float(frame) + float(i)));
            }
            else if (motion == Motion::MOVE)
            {
                const float dir = i % 2 == 0 ? 1.0f : -1.0f;
                rects[i].geometry.position +=
                    glm::vec2(dir * 110.0f * float(frame - 6), float(i % 2) * 30.0f * float(frame - 8));
            }
        }
        // Rect 1 off for frames 8-11; with the third variant of three,
        // rect 0 off for 12-13 too (the next rect becomes the back one).
        if (!schedule)
        {
            return rects;
        }
        if (rects.size() > 1 && frame >= 8 && frame < 12)
        {
            rects[1].neon.enable = false;
        }
        if (variant % 3 == 2 && frame >= 12 && frame < 14)
        {
            rects[0].neon.enable = false;
        }
        return rects;
    }

    /// The z-ordered stack of one variant: @p count overlapping rects, each
    /// from another scene of the page, spread so each overlaps the next.
    inline std::vector<RectSpec> BuildRects(int count, int variant, float scale)
    {
        const int sceneCount = int(sizeof(SCENES) / sizeof(SCENES[0]));
        std::vector<RectSpec> rects;
        for (int i = 0; i < count; ++i)
        {
            Config c = BaseConfig();
            SCENES[(variant * 5 + i * 7) % sceneCount].apply(c);
            RectGeometry &g = ToolShapes::Sh(c, 0).geometry;
            g.width = 420.0f + 70.0f * float((i + variant) % 4);
            g.height = 240.0f + 50.0f * float((i * 2 + variant) % 3);
            g.position = glm::vec2(80.0f + 190.0f * float(i), 60.0f + 120.0f * float((i + variant) % 3));
            g.cornerRadius = (i + variant) % 4 == 0 ? 0.0f : 18.0f + 9.0f * float(i);
            NeonRectConfig &n = c.neon.rects[0];
            // One-sided glow, cutoffs and arcs on the second and third.
            if (i == 1 && variant % 2 == 0)
            {
                ToolShapes::Sh(c, 0).glowSide = GlowSide::OUTSIDE;
                n.outsideCutoff = Cutoff{true, 18.0f, 4.0f};
            }
            if (i == 2)
            {
                n.insideCutoff = Cutoff{variant % 2 == 1, 10.0f, 3.0f};
                Arc a;
                a.start = 0.1f * float(variant);
                a.length = 0.35f;
                n.arcs = {a};
            }
            if (i == 3)
            {
                SegmentBoost s;
                s.position = 0.3f;
                s.length = 0.1f;
                s.boost = 1.5f;
                n.segmentBoosts = {s};
            }
            // Fills: ALL on the back rect of every third variant, a card on
            // the rest, none elsewhere. ALL elsewhere is the demotion
            // case, below.
            if (i == 0 && variant % 3 == 0)
            {
                n.opaqueMode = OpaqueMode::ALL;
                n.opaqueColor = glm::vec4(0.04f, 0.05f, 0.09f, 1.0f);
            }
            else if (i == 1 && variant % 3 == 1)
            {
                n.opaqueMode = OpaqueMode::INSIDE;
                n.opaqueColor = glm::vec4(0.12f, 0.1f, 0.16f, 1.0f);
            }
            else if (i == 2 && variant % 3 == 2)
            {
                n.opaqueMode = OpaqueMode::BOTH;
                n.opaqueColor = glm::vec4(0.1f, 0.14f, 0.1f, 0.8f);
            }
            else if (i == 1 && variant % 3 == 2)
            {
                // Demoted: ALL on a rect that is not the back one.
                n.opaqueMode = OpaqueMode::ALL;
                n.opaqueColor = glm::vec4(0.3f, 0.0f, 0.0f, 1.0f);
            }
            else
            {
                n.opaqueMode = OpaqueMode::NONE;
            }
            // Past the fourth the spread above runs off the frame: place these
            // inside it, each with a size of its own (a rect is told apart by
            // uRectSize), some with a fill or a one-sided cut.
            if (i >= 4)
            {
                const int k = i - 4;
                g.width = 150.0f + 11.0f * float(k);
                g.height = 100.0f + 7.0f * float(k);
                g.position = glm::vec2(60.0f + 250.0f * float(k % 4) + 30.0f * float(variant % 3),
                                       50.0f + 190.0f * float((k / 4 + k) % 3));
                if (k % 4 == 1)
                {
                    n.opaqueMode = OpaqueMode::INSIDE;
                    n.opaqueColor = glm::vec4(0.1f, 0.08f, 0.14f, 0.85f);
                }
                if (k % 3 == 2)
                {
                    ToolShapes::Sh(c, 0).glowSide = GlowSide::INSIDE;
                    n.insideCutoff = Cutoff{true, 30.0f, 8.0f};
                }
            }
            RectSpec spec;
            spec.geometry = ToolShapes::Sh(c, 0).geometry;
            spec.glowSide = ToolShapes::Sh(c, 0).glowSide;
            spec.glowSideSoftness = ToolShapes::Sh(c, 0).glowSideSoftness;
            spec.neon = c.neon.rects[0];
            spec.scale = scale;
            rects.push_back(spec);
        }
        return rects;
    }

    /// @p count cards in a grid that fits the 1280 x 720 frame, each from another scene of
    /// the page (so the hues differ), no fills, the cards a little smaller than their cells
    /// so neighbours' glows overlap without the lines touching (`instances --grid`).
    inline std::vector<RectSpec> BuildGridRects(int count, float scale)
    {
        const int sceneCount = int(sizeof(SCENES) / sizeof(SCENES[0]));
        const int cols = std::max(1, int(std::ceil(std::sqrt(double(count) * double(FRAME_WIDTH) / double(FRAME_HEIGHT)))));
        const int rows = (count + cols - 1) / cols;
        const float cellW = float(FRAME_WIDTH) / float(cols);
        const float cellH = float(FRAME_HEIGHT) / float(rows);
        const float CARD_FRACTION = 0.78f;
        std::vector<RectSpec> rects;
        for (int i = 0; i < count; ++i)
        {
            Config c = BaseConfig();
            SCENES[(i * 5) % sceneCount].apply(c);
            RectGeometry &g = ToolShapes::Sh(c, 0).geometry;
            g.width = cellW * CARD_FRACTION;
            g.height = cellH * CARD_FRACTION;
            g.position = glm::vec2(cellW * float(i % cols) + 0.5f * cellW * (1.0f - CARD_FRACTION),
                                   cellH * float(i / cols) + 0.5f * cellH * (1.0f - CARD_FRACTION));
            NeonRectConfig &n = c.neon.rects[0];
            n.opaqueMode = OpaqueMode::NONE;
            RectSpec spec;
            spec.geometry = g;
            spec.glowSide = ToolShapes::Sh(c, 0).glowSide;
            spec.glowSideSoftness = ToolShapes::Sh(c, 0).glowSideSoftness;
            spec.neon = n;
            spec.scale = scale;
            rects.push_back(spec);
        }
        return rects;
    }

    /// An effect with the neon only, its skips set to @p bypass.
    inline void CreateWithBypass(EdgeLightingEffect &effect, uint32_t bypass)
    {
        CreateEffect(effect);
        for (const std::shared_ptr<BaseRenderer> &r : effect.GetRenderers())
        {
            if (const std::shared_ptr<NeonRenderer> neon = std::dynamic_pointer_cast<NeonRenderer>(r))
            {
                neon->SetBypass(bypass);
            }
        }
    }

    /// Render @p effects in turn onto one target cleared to transparent
    /// black, as a host drawing several effects into one frame would.
    /// @p effects drawn in turn onto one cleared target, read back. With
    /// @p draws, every neon pass they ran is recorded into it (PassRecorder;
    /// begun here, after the capture's framebuffer is bound, so the
    /// recorder takes it as the caller's).
    inline RGBA RenderInTurn(const std::vector<EdgeLightingEffect *> &effects, int width, int height,
                      std::vector<NeonTools::DrawRecord> *draws = nullptr)
    {
        OffscreenCapture capture;
        capture.Begin(width, height);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        if (draws)
        {
            NeonTools::PassRecorder::Begin();
        }
        for (EdgeLightingEffect *effect : effects)
        {
            effect->Render(width, height);
        }
        if (draws)
        {
            NeonTools::PassRecorder::End();
            *draws = NeonTools::PassRecorder::GetDraws();
        }
        CaptureUtil::Image image;
        capture.Read(image);
        capture.End();
        return image.pixels;
    }




    /// The neon's shared buffer as a reader's Render is handed it, read back as
    /// floats (RGBA, bottom row first). Draws nothing; one per effect.
    class BufferTap : public BaseRenderer
    {
    public:
        bool Initialize() override { return true; }
        void Update(const FrameContext &) override {}
        void OnConfigChanged(const Config &) override {}
        /// Registered so the effect accepts this probe; one id per probe.
        const RendererId mId = ToolsCommon::NewProbeId();
        RendererId GetRendererId() const override { return mId; }
        void Render(const FrameContext &ctx) override
        {
            const auto buffer = /* a shared_ptr to the reader's view (a SharedBuffer before E2) */ GetSharedBufferRegistry()->Find(SharedBufferId::NEON);
            ready = buffer && buffer->IsReady();
            texels = ready ? buffer->GetTexels() : glm::ivec2(0);
            data.clear();
            if (!ready)
            {
                return;
            }
            data.assign(size_t(texels.x) * size_t(texels.y) * 4, 0.0f);
                            GLuint fbo = 0;
            glGenFramebuffers(1, &fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, buffer->GetTextureId(), 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
            {
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, texels.x, texels.y, GL_RGBA, GL_FLOAT, data.data());
            }
            glBindFramebuffer(GL_FRAMEBUFFER, ctx.targetFbo);
            glDeleteFramebuffers(1, &fbo);
        }

        bool ready = false;
        glm::ivec2 texels{0};
        std::vector<float> data;
    };

    /// The shared buffer the rects' own single-rect effects would give,
    /// combined on the CPU as the combine pass does: back to front,
    /// premultiplied over, in double. A rect that is not drawing adds
    /// nothing. Empty (and @p any false) when no rect drew.
    inline std::vector<double> CombineOnCpu(const std::vector<BufferTap *> &taps, bool &any)
    {
        std::vector<double> out;
        any = false;
        for (const BufferTap *tap : taps)
        {
            if (!tap->ready)
            {
                continue;
            }
            if (!any)
            {
                out.assign(tap->data.size(), 0.0);
                any = true;
            }
            for (size_t i = 0; i + 3 < tap->data.size() && i + 3 < out.size(); i += 4)
            {
                const double a = double(tap->data[i + 3]);
                for (size_t k = 0; k < 4; ++k)
                {
                    out[i + k] = double(tap->data[i + k]) + out[i + k] * (1.0 - a);
                }
            }
        }
        return out;
    }

    /// How far @p tap's buffer is from @p reference, as the worst ratio of
    /// the error to the tolerance (half-float rounding of a few blend
    /// operations: 4e-3 relative plus 1e-5 absolute); > 1 fails. -1 when
    /// readiness or size disagree.
    inline double BufferError(const BufferTap &tap, const std::vector<double> &reference, bool referenceReady)
    {
        if (tap.ready != referenceReady)
        {
            return -1.0;
        }
        if (!tap.ready)
        {
            return 0.0;
        }
        if (tap.data.size() != reference.size())
        {
            return -1.0;
        }
        double worst = 0.0;
        for (size_t i = 0; i < reference.size(); ++i)
        {
            const double err = std::fabs(double(tap.data[i]) - reference[i]);
            worst = std::max(worst, err / (4e-3 * std::fabs(reference[i]) + 1e-5));
        }
        return worst;
    }
    }
}

#endif
