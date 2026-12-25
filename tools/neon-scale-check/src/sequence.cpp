#include "modes.h"

#include "sequence-steps.h"

#include "harness.h"
#include "buffer-probe.h"

#include "pass-recorder.h"

#include "gl/gl-header.h"
#include "renderer/base-renderer.h"
#include "gl/capture-util.h"
#include "renderer/neon/neon-rect-types.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        /// `normal` against `forced`, in 8-bit levels, on any channel of the
        /// frame or of the shared buffer: the held gather region reads within
        /// 1 level (I55), and each field's composite within 1 (I46, I52) - the
        /// two can meet on one pixel.
        const int NORMAL_TOLERANCE = 2;

        /// On a frame whose intensity moved: the fields keep their bake and
        /// composite it scaled by I / I0 (I56), up to 2 levels off on the
        /// default look and 6 at bloom 1.5 - the generator's ceiling.
        const int INTENSITY_TOLERANCE = 6;

        /// Failures listed per run before the rest are only counted.
        const int REPORT_LIMIT = 12;

        /// The buffer as 8-bit RGBA, top row first - for --dump.
        RGBA BufferPixels(const BufferProbe &probe)
        {
            RGBA out(probe.GetData().size());
            const int w = probe.GetTexels().x;
            const int h = probe.GetTexels().y;
            for (int row = 0; row < h; ++row)
            {
                for (int x = 0; x < w; ++x)
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        const float c = probe.GetData()[(size_t(h - 1 - row) * w + x) * 4 + k];
                        out[(size_t(row) * w + x) * 4 + k] =
                            static_cast<unsigned char>(std::lround(std::min(std::max(c, 0.0f), 1.0f) * 255.0f));
                    }
                }
            }
            return out;
        }

        /// How a run is held to `forced`.
        typedef enum class Bound
        {
            EXACT,  ///< Byte for byte, the frame and every buffer texel.
            NORMAL, ///< NORMAL_TOLERANCE, INTENSITY_TOLERANCE where the intensity moved.
        } Bound;

        const int PASS_KIND_SLOTS = 16;

        /// One effect of the comparison.
        typedef struct Run
        {
            std::string name;
            uint32_t bypass = 0;
            Bound bound = Bound::EXACT;
            std::unique_ptr<EdgeLightingEffect> effect;
            std::shared_ptr<BufferProbe> probe;
            RGBA frame;
            uint64_t digest = FNV_OFFSET; ///< --digest: this sequence's frames and shared buffers.
            uint64_t totalDigest = FNV_OFFSET; ///< --digest: every sequence's.
            // Over the whole check.
            int worstFrame = 0;
            int worstBuffer = 0;
            int worstStillFrame = 0; ///< worstFrame over the frames whose intensity held.
            int failures = 0;
            /// The run this one is held to: 0 (forced) for all but `field-rebake`,
            /// which is held to `normal` (see FIELD_REBAKE below).
            size_t against = 0;
            /// Frames whose intensity moved are not compared (the reused field's
            /// gain I / I0 is not a fresh bake's, by design).
            bool skipIntensityMoved = false;
            /// Takes the scripted `Step::shortcutBypass` on top of its own bypass.
            bool takesShortcuts = false;
            /// Draws are recorded and counted (PassRecorder) for the skip checks.
            bool record = false;
            int passCounts[PASS_KIND_SLOTS] = {};  ///< This frame's draws by PassKind.
            long zeroChecked = 0;                   ///< Frames held to "nothing offscreen".
            long coverChecked = 0;                  ///< Frames held to "no coverage bake".
            long hueCoverChecked = 0;               ///< ... of them with a hue rotating.
            long changedWithDraws = 0;              ///< Changed frames that drew something: the counter sees draws.
            int skipFailures = 0;
        } Run;

        /// Folds the run's frame and its shared buffer (ready flag, size, every
        /// float's bits) into the run's digest.
        void HashRunFrame(Run &run)
        {
            HashBytes(run.digest, run.frame.data(), run.frame.size());
            const unsigned char ready = run.probe->IsReady() ? 1 : 0;
            HashBytes(run.digest, &ready, 1);
            if (ready)
            {
                const glm::ivec2 texels = run.probe->GetTexels();
                HashBytes(run.digest, &texels, sizeof(texels));
                HashBytes(run.digest, run.probe->GetData().data(), run.probe->GetData().size() * sizeof(float));
            }
        }

        void CreateRun(Run &run)
        {
            run.effect.reset(new EdgeLightingEffect());
            CreateEffect(*run.effect);
            SetNeonBypass(*run.effect, run.bypass);
            run.probe = std::make_shared<BufferProbe>();
            run.effect->AddRenderer(run.probe);
        }

        /// The shared buffers against each other, in 8-bit levels rounded
        /// up, so any texel that differs at all reads at least 1. -1 when one
        /// is ready and the other not, or their sizes differ.
        int BufferDifference(const BufferProbe &a, const BufferProbe &b, long &differing)
        {
            differing = 0;
            if (a.IsReady() != b.IsReady() || a.GetTexels() != b.GetTexels())
            {
                return -1;
            }
            int worst = 0;
            for (size_t i = 0; i < a.GetData().size(); i += 4)
            {
                float d = 0.0f;
                for (size_t k = 0; k < 4; ++k)
                {
                    d = std::max(d, std::fabs(a.GetData()[i + k] - b.GetData()[i + k]));
                }
                worst = std::max(worst, int(std::ceil(d * 255.0f)));
                differing += d != 0.0f;
            }
            return worst;
        }

        std::string BypassName(uint32_t bit)
        {
            static const struct
            {
                NeonBypass bit;
                const char *name;
            } NAMES[] = {
                {NeonBypass::EMISSION, "emission"},
                {NeonBypass::GLOW_COVER, "glow-cover"},
                {NeonBypass::OFFSCREEN, "offscreen"},
                {NeonBypass::CLEAR, "clear"},
                {NeonBypass::REBUILD, "rebuild"},
                {NeonBypass::COMBINE, "combine"},
                {NeonBypass::GATHER, "gather"},
                {NeonBypass::GLOW_FIELD, "glow-field"},
                {NeonBypass::RING_FIELD, "ring-field"},
                {NeonBypass::TILE_REUSE, "tile-reuse"},
                {NeonBypass::RESOLVE_WINDOWS, "resolve-windows"},
                {NeonBypass::FIELD_REBAKE, "field-rebake"},
            };
            for (const auto &entry : NAMES)
            {
                if (uint32_t(entry.bit) == bit)
                {
                    return entry.name;
                }
            }
            return "?";
        }

        int ExtraCount(const Config &config)
        {
            return int(config.neon.rects.size()) - 1;
        }

        using NeonTools::PassKind;

        /// One frame of @p effect with every draw recorded (readback off), as
        /// RenderOnce draws it; @p counts gets the draws by PassKind.
        RGBA RenderOnceCounted(EdgeLightingEffect &effect, int width, int height, int (&counts)[PASS_KIND_SLOTS])
        {
            OffscreenCapture capture;
            capture.Begin(width, height);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            NeonTools::PassRecorder::Begin();
            effect.Render(width, height);
            NeonTools::PassRecorder::End();
            for (int &c : counts)
            {
                c = 0;
            }
            for (const NeonTools::DrawRecord &d : NeonTools::PassRecorder::GetDraws())
            {
                const int slot = int(d.kind);
                if (slot >= 0 && slot < PASS_KIND_SLOTS)
                {
                    ++counts[slot];
                }
            }
            CaptureUtil::Image image;
            capture.Read(image);
            capture.End();
            CheckFootprint("RenderOnceCounted");
            return image.pixels;
        }

        int Count(const int (&counts)[PASS_KIND_SLOTS], PassKind kind)
        {
            return counts[int(kind)];
        }

        /// The offscreen draws of a frame: every pass that writes a buffer of
        /// the neon's own, the crossing tiles included. @p withGather false leaves the gather out (the
        /// `exact` run bypasses the gather's reuse, by design).
        int OffscreenTotal(const int (&counts)[PASS_KIND_SLOTS], bool withGather)
        {
            int n = 0;
            for (const PassKind kind : {PassKind::P0, PassKind::P0B, PassKind::P0S, PassKind::P0F, PassKind::P1B,
                                        PassKind::P1F, PassKind::P1C, PassKind::PCOMBINE, PassKind::PRESOLVE, PassKind::PTILE})
            {
                n += Count(counts, kind);
            }
            return n + (withGather ? Count(counts, PassKind::P1A) : 0);
        }

        int CoverBakes(const int (&counts)[PASS_KIND_SLOTS])
        {
            return Count(counts, PassKind::P0B) + Count(counts, PassKind::P0S) + Count(counts, PassKind::P0F);
        }

        std::string DescribeCounts(const int (&counts)[PASS_KIND_SLOTS])
        {
            std::string out;
            for (int k = 0; k < PASS_KIND_SLOTS; ++k)
            {
                if (counts[k] > 0)
                {
                    out += std::string(out.empty() ? "" : " ") + NeonTools::PassKindName(PassKind(k)) + "x" +
                           std::to_string(counts[k]);
                }
            }
            return out.empty() ? "none" : out;
        }

        /// Whether rect @p rect draws at all: the layer, the rect and (E1) the
        /// shape it is drawn on all enabled, and the neon not in opaque-only.
        bool RectDrawn(const Config &config, const NeonRectConfig &rect)
        {
            if (!config.neon.enable || config.debug.opaqueOnly || !rect.enable)
            {
                return false;
            }
            return config.GetShapeOf(rect).enable;
        }

        bool AnyRect(const Config &config, bool (*test)(const NeonRectConfig &))
        {
            for (const NeonRectConfig &rect : config.neon.rects)
            {
                if (RectDrawn(config, rect) && test(rect))
                {
                    return true;
                }
            }
            return false;
        }

        bool NeonDrawn(const Config &config)
        {
            return AnyRect(config, [](const NeonRectConfig &) { return true; });
        }

        bool HueRotating(const Config &config)
        {
            return AnyRect(config, [](const NeonRectConfig &r) { return r.hueRotationRate != 0.0f; });
        }

        /// The longest colour cross-fade @p config can START, seconds (0: none).
        /// A fade re-bakes the gradient ring on every frame it runs, on a config
        /// that holds - and it outlives the config that began it (a duration set
        /// back to 0 does not end a fade in flight), so a held frame is free of
        /// the fade only that long after the last config that could start one.
        float LongestFade(const Config &config)
        {
            float longest = 0.0f;
            for (const NeonRectConfig &rect : config.neon.rects)
            {
                longest = std::max(longest, rect.colorTransitionDuration);
            }
            return longest;
        }

        bool SameFrame(const Step &a, const Step &b)
        {
            return a.viewport == b.viewport && a.shortcutBypass == b.shortcutBypass && a.config == b.config;
        }

        /// The config's state in one line, for a failure report.
        std::string Describe(const Step &s)
        {
            const NeonRectConfig &n = s.config.neon.rects[0];
            const RectGeometry &g = s.config.shapes[0].geometry;
            char line[512];
            std::snprintf(line, sizeof(line),
                          "%dx%d rect %.1fx%.1f@(%.1f,%.1f) r%.1f scale %.3f hue %.2f int %.3f bloom %.3f glow %.2f "
                          "line %.2f side %d cut %d/%d opaque %d arcs %zu segs %zu%s%s extras %d",
                          s.viewport.x, s.viewport.y, g.width, g.height, g.position.x, g.position.y, g.cornerRadius,
                          s.config.neon.resolutionScale, n.hueRotationRate, n.intensity, n.bloomStrength, n.glowRadius,
                          n.lineWidth, int(s.config.shapes[0].glowSide), int(n.insideCutoff.enable), int(n.outsideCutoff.enable),
                          int(n.opaqueMode), n.arcs.size(), n.segmentBoosts.size(),
                          n.enable ? "" : " DISABLED", s.config.debug.opaqueOnly ? " opaqueOnly" : "",
                          ExtraCount(s.config));
            return line;
        }

        typedef struct Options
        {
            int sequences = 16;
            int frames = 90;
            uint32_t seed = 1;
            int only = -1;
            // Three, not the cap: the recorded digests are of up to four rects, and
            // --extras raises it to the cap.
            int extras = std::min(3, MAX_NEON_RECTS - 1);
            bool isolate = false;
            bool digest = false;
            bool scripted = false;
            std::string dumpDir;
        } Options;

        Options ParseOptions(int argc, char **argv)
        {
            Options o;
            for (int i = 2; i < argc; ++i)
            {
                if (std::strcmp(argv[i], "--sequences") == 0 && i + 1 < argc)
                {
                    o.sequences = std::max(1, std::atoi(argv[++i]));
                }
                else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
                {
                    o.frames = std::max(1, std::atoi(argv[++i]));
                }
                else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc)
                {
                    o.seed = uint32_t(std::strtoul(argv[++i], nullptr, 10));
                }
                else if (std::strcmp(argv[i], "--only") == 0 && i + 1 < argc)
                {
                    o.only = std::atoi(argv[++i]);
                }
                else if (std::strcmp(argv[i], "--extras") == 0 && i + 1 < argc)
                {
                    o.extras = std::min(std::max(std::atoi(argv[++i]), 0), MAX_NEON_RECTS - 1);
                }
                else if (std::strcmp(argv[i], "--digest") == 0)
                {
                    o.digest = true;
                }
                else if (std::strcmp(argv[i], "--scripted") == 0)
                {
                    o.scripted = true;
                }
                else if (std::strcmp(argv[i], "--isolate") == 0)
                {
                    o.isolate = true;
                }
                else if (std::strcmp(argv[i], "--dump") == 0 && i + 1 < argc)
                {
                    o.dumpDir = argv[++i];
                }
            }
            return o;
        }

        /// Where the runs every check indexes sit in the list BuildRuns returns.
        const size_t EXACT_RUN = 1;
        const size_t NORMAL_RUN = 2;
        const size_t FIRST_ISOLATING_RUN = 4;

        void AddRun(std::vector<Run> &runs, const std::string &name, uint32_t bypass, Bound bound)
        {
            Run run;
            run.name = name;
            run.bypass = bypass;
            run.bound = bound;
            runs.push_back(std::move(run));
        }

        /// The effects compared. `forced` is first: every other run is held to it,
        /// except `field-rebake`.
        std::vector<Run> BuildRuns(bool isolate)
        {
            std::vector<Run> runs;
            AddRun(runs, "forced", uint32_t(NeonBypass::ALL), Bound::EXACT);
            AddRun(runs, "exact", uint32_t(NeonBypass::APPROXIMATE), Bound::EXACT);
            AddRun(runs, "normal", uint32_t(NeonBypass::NONE), Bound::NORMAL);
            // `field-rebake`: the shipped renderer with every reused field baked
            // afresh before its composite (NeonBypass::FIELD_REBAKE, in none of the
            // bypass groups, so the other runs and their digests are untouched).
            // Held to `normal` BYTE FOR BYTE, not to `forced` within 2 levels: a
            // field key missing an input is a stale field, and that is exactly a
            // frame where the reused bake and a fresh one differ. Frames whose
            // intensity moved are skipped - the reused field is composited with
            // gain I / I0 there (I56), which a fresh bake at I does not equal by
            // design; every other frame of the reused field has gain 1.
            AddRun(runs, "field-rebake", uint32_t(NeonBypass::FIELD_REBAKE), Bound::EXACT);
            runs.back().against = NORMAL_RUN;
            runs.back().skipIntensityMoved = true;
            runs.back().takesShortcuts = true;
            runs[EXACT_RUN].record = true; // `exact`: the exact skips active
            runs[NORMAL_RUN].record = true; // `normal`: as shipped
            runs[NORMAL_RUN].takesShortcuts = true;
            // The isolating runs: `normal` and `exact` each with ONE more skip
            // bypassed. A failure of either main run that one of these does not
            // share names its skip. Not "only that skip active": the skips depend
            // on each other - the gather's key holds the emission table's
            // version, and the offscreen reuse needs that table current - so a
            // skip alone among bypassed ones is never reached.
            if (isolate)
            {
                for (uint32_t bit = 1; bit <= uint32_t(NeonBypass::ALL); bit <<= 1)
                {
                    // ALL has gaps: the bits between are not skips.
                    if ((bit & uint32_t(NeonBypass::ALL)) != 0)
                    {
                        AddRun(runs, "normal-no-" + BypassName(bit), bit, Bound::NORMAL);
                    }
                }
                for (uint32_t bit = 1; bit <= uint32_t(NeonBypass::ALL); bit <<= 1)
                {
                    if ((bit & uint32_t(NeonBypass::EXACT)) == 0)
                    {
                        continue;
                    }
                    AddRun(runs, "exact-no-" + BypassName(bit), uint32_t(NeonBypass::APPROXIMATE) | bit, Bound::EXACT);
                }
            }
            return runs;
        }

        void PrintRuns(const Options &o, const std::vector<Run> &runs)
        {
            std::printf("%d sequence(s) of %d frames, seed %u; runs:", o.only >= 0 ? 1 : o.sequences, o.frames, o.seed);
            if (o.extras > 0)
            {
                std::printf(" [up to %d extra rect(s)]", o.extras);
            }
            for (const Run &run : runs)
            {
                std::printf(" %s (bypass 0x%03x)", run.name.c_str(), run.bypass);
            }
            std::printf("\n");
        }

        /// The skip checks (I126): a key that always misses draws a correct
        /// frame, so no pixel comparison sees it. Asserted from the draws of
        /// `exact` and `normal` (PassRecorder, readback off):
        ///  - NOTHING MOVED: the config, the viewport and the shortcut bypass are
        ///    those of the two frames before (held >= 2), no drawn rect rotates
        ///    its hue or can run a colour fade (the two time inputs) - then the
        ///    frame draws NO offscreen pass. The allowance is exactly one frame:
        ///    the frame after a change is the LazyBake settle frame (the
        ///    schedule's `settled` is set by that frame's Decide, so the ring's
        ///    field is baked - P1F, and composited, P2r - on the NEXT frame,
        ///    held == 1), which is why held >= 2 and not 1. `exact` leaves the
        ///    gather out of the count: its GATHER skip is bypassed by design.
        ///    A colour cross-fade is a time input too (it re-bakes the gradient
        ///    ring, and with it the emission table, every frame it runs, and
        ///    outlives the config that began it): frames up to the longest
        ///    duration after any config that could start one are not counted.
        ///    (The first version of this check read the config's own duration
        ///    alone and tripped on a fade left running after the duration was
        ///    set back to 0.)
        ///  - COVERAGE: on any held frame (held >= 1), hue or not, the three
        ///    coverage bakes (P0b, P0s, P0f) draw nothing: the table is a
        ///    function of the arcs, segments and shape, never of time. The frames
        ///    under a rotating hue are counted apart (the emission table and the
        ///    gather may redraw there).
        /// Control: frames where the config CHANGED must draw something, or the
        /// counter would be blind. All three counts are required above 0.
        void CheckSkips(std::vector<Run> &runs, int sequenceIndex, int frameIndex, int heldFrames, bool fading,
                        const Step &step)
        {
            if (!NeonDrawn(step.config))
            {
                return;
            }
            const bool hue = HueRotating(step.config);
            for (size_t r = EXACT_RUN; r <= NORMAL_RUN; ++r)
            {
                Run &run = runs[r];
                const bool shipped = r == NORMAL_RUN;
                auto fail = [&](const char *what, int total)
                {
                    ++run.skipFailures;
                    if (run.skipFailures <= REPORT_LIMIT)
                    {
                        std::printf("  %-18s seq %d frame %3d: %s (%d); held %d frame(s); draws: %s\n      events: %s\n"
                                    "      config: %s\n",
                                    run.name.c_str(), sequenceIndex, frameIndex, what, total, heldFrames,
                                    DescribeCounts(run.passCounts).c_str(), step.events.c_str(),
                                    Describe(step).c_str());
                    }
                };
                if (heldFrames == 0)
                {
                    run.changedWithDraws += OffscreenTotal(run.passCounts, true) > 0;
                    continue;
                }
                ++run.coverChecked;
                run.hueCoverChecked += hue;
                if (CoverBakes(run.passCounts) > 0)
                {
                    fail("a held frame re-baked the glow coverage table", CoverBakes(run.passCounts));
                }
                if (heldFrames >= 2 && !hue && !fading)
                {
                    ++run.zeroChecked;
                    const int total = OffscreenTotal(run.passCounts, shipped);
                    if (total > 0)
                    {
                        fail("a frame where nothing moved drew offscreen passes", total);
                    }
                }
            }
        }

        /// Draws @p step through every run.
        void DrawStep(std::vector<Run> &runs, const Step &step, const Options &o)
        {
            for (Run &run : runs)
            {
                if (o.scripted && run.takesShortcuts)
                {
                    SetNeonBypass(*run.effect, step.shortcutBypass | run.bypass);
                }
                run.effect->SetConfig(step.config);
                run.effect->Update(SEQUENCE_DT);
                run.frame = run.record
                                ? RenderOnceCounted(*run.effect, step.viewport.x, step.viewport.y, run.passCounts)
                                : RenderOnce(*run.effect, step.viewport.x, step.viewport.y);
                if (o.digest)
                {
                    HashRunFrame(run);
                }
            }
        }

        /// @p run's frame and shared buffer as PNGs named after it.
        void DumpRun(const std::string &prefix, const Run &run, const glm::ivec2 &viewport)
        {
            WritePNG4(prefix + run.name + ".png", run.frame, viewport.x, viewport.y);
            if (run.probe->IsReady())
            {
                WritePNG4(prefix + run.name + "_buffer.png", BufferPixels(*run.probe), run.probe->GetTexels().x,
                          run.probe->GetTexels().y);
            }
        }

        /// Holds @p run to @p reference on the frame just drawn; false when it is out
        /// of bounds, which it then reports and dumps.
        bool CompareRun(Run &run, const Run &reference, int sequenceIndex, int frameIndex, const Step &step,
                        const Options &o)
        {
            if (run.skipIntensityMoved && step.intensityMoved)
            {
                return true;
            }
            long framePixels = 0;
            long bufferTexels = 0;
            const int frameDiff = FrameDifference(run.frame, reference.frame, framePixels);
            const int bufferDiff = BufferDifference(*run.probe, *reference.probe, bufferTexels);
            run.worstFrame = std::max(run.worstFrame, frameDiff);
            run.worstBuffer = std::max(run.worstBuffer, bufferDiff);
            if (!step.intensityMoved)
            {
                run.worstStillFrame = std::max(run.worstStillFrame, frameDiff);
            }
            int tolerance = 0;
            if (run.bound == Bound::NORMAL)
            {
                tolerance = step.intensityMoved ? INTENSITY_TOLERANCE : NORMAL_TOLERANCE;
            }
            if (frameDiff <= tolerance && bufferDiff <= tolerance && bufferDiff >= 0)
            {
                return true;
            }
            ++run.failures;
            if (run.failures > REPORT_LIMIT)
            {
                return false;
            }
            std::printf("  %-18s seq %d frame %3d: frame max %d (%ld px), buffer %s%d (%ld texels), "
                        "bound %d\n      events: %s\n      config: %s\n",
                        run.name.c_str(), sequenceIndex, frameIndex, frameDiff, framePixels,
                        bufferDiff < 0 ? "READY/SIZE MISMATCH " : "", bufferDiff, bufferTexels, tolerance,
                        step.events.c_str(), Describe(step).c_str());
            if (!o.dumpDir.empty())
            {
                char name[256];
                std::snprintf(name, sizeof(name), "%s/seq%02d_f%03d_", o.dumpDir.c_str(), sequenceIndex, frameIndex);
                DumpRun(name, run, step.viewport);
                DumpRun(name, reference, step.viewport);
            }
            return false;
        }

        /// Attribution: the isolating runs of a failed main run's class that this
        /// frame passes - bypassing that skip cleared it.
        void PrintClearedBy(const std::vector<Run> &runs, const std::vector<bool> &failed)
        {
            const bool exactFailed = failed[EXACT_RUN];
            const bool normalFailed = failed[NORMAL_RUN];
            if (!(exactFailed && runs[EXACT_RUN].failures <= REPORT_LIMIT) &&
                !(normalFailed && runs[NORMAL_RUN].failures <= REPORT_LIMIT))
            {
                return;
            }
            std::string cleared;
            for (size_t r = FIRST_ISOLATING_RUN; r < runs.size(); ++r)
            {
                const bool classFailed = runs[r].bound == Bound::EXACT ? exactFailed : normalFailed;
                if (!failed[r] && classFailed)
                {
                    cleared += " " + runs[r].name;
                }
            }
            std::printf("      cleared by:%s\n", cleared.empty() ? " (none - more than one skip)" : cleared.c_str());
        }

        /// What the sequences drew, for the summary.
        typedef struct Totals
        {
            long frames = 0;
            long intensityFrames = 0;
            long extraFrames = 0;
            int mostRects = 1;
        } Totals;

        /// Draws and judges sequence @p index: @p steps through every run, each a
        /// fresh effect, as a host's renderer starts with nothing drawn.
        void RunSequence(std::vector<Run> &runs, int index, const std::vector<Step> &steps, const Options &o,
                         Totals &totals)
        {
            for (Run &run : runs)
            {
                CreateRun(run);
                run.digest = FNV_OFFSET;
            }
            int held = 0;       ///< Frames immediately before this one that drew this very config.
            int fadeUntil = -1; ///< The last frame a colour fade started so far can still run on.
            for (int f = 0; f < int(steps.size()); ++f)
            {
                const Step &step = steps[size_t(f)];
                held = f > 0 && SameFrame(step, steps[size_t(f) - 1]) ? held + 1 : 0;
                // A fade begun on this frame can run for its duration (and the
                // frame it lands on): no held frame up to then is "nothing moved".
                if (LongestFade(step.config) > 0.0f)
                {
                    fadeUntil = std::max(fadeUntil, f + int(std::ceil(LongestFade(step.config) / SEQUENCE_DT)) + 2);
                }
                ++totals.frames;
                totals.intensityFrames += step.intensityMoved;
                totals.extraFrames += ExtraCount(step.config) > 0;
                totals.mostRects = std::max(totals.mostRects, ExtraCount(step.config) + 1);

                DrawStep(runs, step, o);
                CheckSkips(runs, index, f, held, f <= fadeUntil, step);
                std::vector<bool> failed(runs.size(), false);
                for (size_t r = 1; r < runs.size(); ++r)
                {
                    failed[r] = !CompareRun(runs[r], runs[runs[r].against], index, f, step, o);
                }
                if (o.isolate)
                {
                    PrintClearedBy(runs, failed);
                }
            }
            if (o.digest)
            {
                // One line per run, so two builds' outputs compare with grep + diff.
                for (Run &run : runs)
                {
                    std::printf("DIGEST seq %d %s %016llx\n", index, run.name.c_str(),
                                static_cast<unsigned long long>(run.digest));
                    HashBytes(run.totalDigest, &run.digest, sizeof(run.digest));
                }
            }
            std::printf("sequence %2d done\n", index);
            std::fflush(stdout);
        }

        /// The table of runs. Returns the failures of the main ones: the isolating
        /// runs say which skip a failure comes from and do not decide the exit code.
        int PrintSummary(const std::vector<Run> &runs, const Totals &totals, bool digest)
        {
            std::printf("\n%ld frames, %ld with the intensity moving, %ld with extra rects (most rects at once: %d)\n",
                        totals.frames, totals.intensityFrames, totals.extraFrames, totals.mostRects);
            std::printf("%-20s %8s %10s %10s %8s %s\n", "run", "bound", "frame max", "(int held)", "buffer", "failures");
            if (digest)
            {
                for (const Run &run : runs)
                {
                    std::printf("DIGEST total %s %016llx\n", run.name.c_str(),
                                static_cast<unsigned long long>(run.totalDigest));
                }
            }
            int failures = 0;
            for (size_t r = 1; r < runs.size(); ++r)
            {
                const Run &run = runs[r];
                std::printf("%-20s %8s %10d %10d %8d %d%s\n", run.name.c_str(),
                            run.bound == Bound::EXACT ? "exact" : "2 / 6", run.worstFrame, run.worstStillFrame,
                            run.worstBuffer, run.failures, run.failures ? "!" : "");
                if (r < FIRST_ISOLATING_RUN)
                {
                    failures += run.failures;
                }
            }
            return failures;
        }

        /// The skip checks' account. Vacuity: with a whole run to judge (not a
        /// replay of a few frames) each count must be above 0. Returns the failures.
        int PrintSkipSummary(const std::vector<Run> &runs, long framesDrawn)
        {
            int failures = 0;
            for (size_t r = EXACT_RUN; r <= NORMAL_RUN; ++r)
            {
                const Run &run = runs[r];
                std::printf("skip checks, %-6s: %ld frame(s) with nothing moved checked for offscreen draws, %ld held frame(s) "
                            "(%ld under a rotating hue) checked for coverage bakes, %ld changed frame(s) drew passes (the "
                            "counter's control); %d failure(s)\n",
                            run.name.c_str(), run.zeroChecked, run.coverChecked, run.hueCoverChecked, run.changedWithDraws,
                            run.skipFailures);
                failures += run.skipFailures;
                if (framesDrawn >= 50 && (run.zeroChecked == 0 || run.coverChecked == 0 || run.hueCoverChecked == 0 ||
                                           run.changedWithDraws == 0))
                {
                    std::printf("  %s: a skip check judged nothing - the assertion would pass vacuously\n", run.name.c_str());
                    ++failures;
                }
            }
            return failures;
        }
    }

    /// `neon-scale-check sequence [--sequences N] [--frames F] [--seed S]
    /// [--only K] [--isolate] [--dump DIR]`: a differential check of the
    /// neon's skips and reuses. Seeded random config SEQUENCES - arcs and
    /// segments moving, intensity, bloom and glow animations, the hue on and
    /// off, scale changes, viewport resizes, a moving and resizing rect, the
    /// layer and opaqueOnly toggled, the one-sided cut, cutoffs, fills,
    /// colours and shape changed, with held stretches between - are driven
    /// through effects that differ ONLY in NeonRenderer::SetBypass:
    ///   - `forced` (NeonBypass::ALL), the reference: every pass redone,
    ///     every frame, every rebuild ungated, no field;
    ///   - `exact` (only the skips documented exact active): every frame and
    ///     every shared buffer texel byte-identical to `forced`;
    ///   - `normal` (the renderer as shipped): within NORMAL_TOLERANCE of
    ///     `forced`, INTENSITY_TOLERANCE on a frame whose intensity moved
    ///     (the fields' gain, I56).
    /// With --isolate, `normal` and `exact` each with one more skip bypassed
    /// join them, one effect per bit, and every failing frame lists the ones
    /// it passes: the skips whose bypass clears it. Each sequence
    /// is seeded by S + its index, so --only K replays sequence K alone.
    /// --scripted runs the hand-written cases (107) instead of the random ones: an
    /// input moved by a path with no config change (a colour fade, a hue that
    /// stops, another layer moving), a rect removed and added back, the layer
    /// switched off and on, a viewport change and back, an intensity move that
    /// stops, a resolution scale change - the shapes a pass's reuse key has to
    /// see, each judged like a random sequence.
    /// --dump writes each failing frame of each run and of `forced` as PNG.
    /// Returns the process exit code.
    int SequenceCheck(int argc, char **argv)
    {
        Options o = ParseOptions(argc, argv);
        const GLSession gl;
        std::printf("%s\n", RendererName().c_str());
        NeonTools::PassRecorder::Install();
        NeonTools::PassRecorder::SetReadback(false);

        // --scripted: the hand-written cases in place of the random ones.
        std::vector<ScriptedCase> scriptedCases;
        if (o.scripted)
        {
            scriptedCases = BuildScriptedCases();
            o.sequences = int(scriptedCases.size());
        }
        std::vector<Run> runs = BuildRuns(o.isolate);
        PrintRuns(o, runs);

        Totals totals;
        for (int k = 0; k < o.sequences; ++k)
        {
            if (o.only >= 0 && k != o.only)
            {
                continue;
            }
            if (o.scripted)
            {
                std::printf("case %2d: %s\n", k, scriptedCases[size_t(k)].name.c_str());
                RunSequence(runs, k, scriptedCases[size_t(k)].steps, o, totals);
                continue;
            }
            RunSequence(runs, k, BuildRandomSequence(o.seed + uint32_t(k), o.extras, k % (o.extras + 1), o.frames), o,
                        totals);
        }

        int failures = PrintSummary(runs, totals, o.digest);
        failures += PrintSkipSummary(runs, totals.frames);
        NeonTools::PassRecorder::Release();
        if (o.only < 0)
        {
            failures += RectIsolationCheck();
            failures += TileIsolationCheck();
        }
        if (failures)
        {
            std::printf("FAIL: %d frame(s) out of bounds. Replay one with --only K (add --isolate to name the skip). "
                        "See tools/neon-scale-check/README.md.\n",
                        failures);
            return 1;
        }
        std::printf("PASS\n");
        return 0;
    }
}
