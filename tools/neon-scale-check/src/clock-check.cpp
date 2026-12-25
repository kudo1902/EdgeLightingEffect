#include "modes.h"

#include "harness.h"
#include "scenes.h"

#include "animation/clock.h"
#include "renderer/droplets/droplets-tuning.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        /// The start time: 85 * 10240 s, about 10.07 days - past 2^19 s, where
        /// a float clock stepped by 1/60 s froze. A whole number of cycles of
        /// every phase the frame reads, so a run starting here is owed the
        /// frames of a run starting at 0: the hue at HUE_RATE (435200 turns),
        /// the rays at FLARE_RATE (217600) and the droplets' wrapped time at
        /// speed 1 (time * 0.2 / 2048 = 85 periods of DROPLET_TIME_PERIOD).
        const double CLOCK_START_SECONDS = 870400.0;
        const float HUE_RATE = 0.5f;
        const float FLARE_RATE = 0.25f;
        const float FRAME_STEP = 1.0f / 60.0f;
        /// Frames the CPU half steps the clock by: 10 s at 60 fps.
        const int CPU_FRAMES = 600;
        /// A layer whose phase moves changes some pixel by more than this between its first and last frame. A frozen phase changes none.
        const int MIN_MOVE_LEVELS = 1;

        /// The neon with a two-colour ring so its rotation shows, the droplets,
        /// the lens flare with its rays spinning and the debug layer's
        /// gradient strip: every layer whose shader reads a phase of time.
        Config ClockConfig()
        {
            Config c = BaseConfig();
            c.neon.rects[0].colorStops = {Stop(0.0f, 0.2f, 0.9f, 1.0f), Stop(0.5f, 1.0f, 0.3f, 0.9f)};
            c.neon.rects[0].hueRotationRate = HUE_RATE;
            c.droplets.enable = true;
            c.droplets.speed = 1.0f;
            c.lensFlare.enable = true;
            c.lensFlare.rotationRate = FLARE_RATE;
            c.debug.showGradientLUT = true;
            return c;
        }

        /// Seconds the ring's cross-fade takes in the `fade` case.
        const float FADE_SECONDS = 1.0f;
        /// Frames of the fade case: before the pause, paused (the host keeps
        /// calling Update with a real step), and after it, long enough to land.
        const int FADE_BEFORE = 20;
        const int FADE_PAUSED = 30;
        const int FADE_AFTER = 70;

        /// The neon and the debug strip's gradient ring, with nothing else
        /// moving (hue rate 0, no droplets, no flare): only the cross-fade can
        /// change a frame, so a frame that changes while the clock is paused
        /// is the fade running without the clock.
        Config FadeConfig(float red)
        {
            Config c = BaseConfig();
            c.neon.rects[0].colorStops = {Stop(0.0f, red, 0.2f, 0.1f), Stop(0.5f, 0.1f, 0.4f, 1.0f)};
            c.neon.rects[0].hueRotationRate = 0.0f;
            c.neon.rects[0].colorTransitionDuration = FADE_SECONDS;
            c.debug.showGradientLUT = true;
            return c;
        }

        /// One fade run on a fresh effect whose clock starts at @p start: ring A
        /// settled, then ring B set, then FADE_BEFORE frames playing, FADE_PAUSED
        /// frames with the clock paused when @p pause (else playing on), and
        /// FADE_AFTER frames playing. @p settledA gets the frame of ring A.
        std::vector<RGBA> RenderFadeRun(double start, bool pause, RGBA &settledA)
        {
            EdgeLightingEffect effect;
            CreateEffect(effect);
            effect.AddRenderer(RendererLayer::DEBUG);
            effect.GetClock().SetTime(start);
            effect.SetConfig(FadeConfig(1.0f));
            for (int i = 0; i < 2; ++i)
            {
                effect.Update(FRAME_STEP);
            }
            settledA = RenderOnce(effect, FRAME_WIDTH, FRAME_HEIGHT);
            effect.SetConfig(FadeConfig(0.2f));

            std::vector<RGBA> out;
            const int total = FADE_BEFORE + FADE_PAUSED + FADE_AFTER;
            for (int i = 0; i < total; ++i)
            {
                if (pause && i == FADE_BEFORE)
                {
                    effect.GetClock().Pause();
                }
                if (pause && i == FADE_BEFORE + FADE_PAUSED)
                {
                    effect.GetClock().Play();
                }
                effect.Update(FRAME_STEP);
                out.push_back(RenderOnce(effect, FRAME_WIDTH, FRAME_HEIGHT));
            }
            return out;
        }

        /// The `fade` case at one start time. A cross-fade is a function of the
        /// clock: while it is paused the frame stands still although the host
        /// keeps stepping, and a run that paused matches one that did not,
        /// offset by the pause. Returns whether both held.
        bool CheckFade(double start)
        {
            RGBA settledA;
            RGBA unusedA;
            const std::vector<RGBA> paused = RenderFadeRun(start, true, settledA);
            // Frame i of this run is i + 1 clock frames into the fade; frame
            // FADE_BEFORE + FADE_PAUSED + k of the paused run is the same
            // clock time as frame FADE_BEFORE + k of this one.
            const std::vector<RGBA> straight = RenderFadeRun(start, false, unusedA);

            bool ok = true;
            long pixels = 0;

            // 1. The frames across the pause are one frame.
            int frozen = 0;
            for (int i = FADE_BEFORE; i < FADE_BEFORE + FADE_PAUSED; ++i)
            {
                frozen = std::max(frozen, FrameDifference(paused[FADE_BEFORE - 1], paused[i], pixels));
            }
            // Within a level, not exact: the neon's ring field takes over from direct
            // shading once a frame has held, and the two agree to 1/255.
            const bool frozenOk = frozen <= 1;
            std::printf("fade: from %.0f s, %d paused frames against the frame before the pause: max %d level(s) - %s\n",
                        start, FADE_PAUSED, frozen, frozenOk ? "ok" : "FAIL (the fade ran with the clock paused)");
            ok = ok && frozenOk;

            // 2. Resumed, the run is the unpaused one, offset by the pause.
            int resumed = 0;
            for (int k = 0; k < FADE_AFTER; ++k)
            {
                resumed = std::max(resumed, FrameDifference(paused[FADE_BEFORE + FADE_PAUSED + k],
                                                              straight[FADE_BEFORE + k], pixels));
            }
            const bool resumedOk = resumed <= 1;
            std::printf("fade: %d frames after the pause against the unpaused run: max %d level(s) - %s\n", FADE_AFTER,
                        resumed, resumedOk ? "ok" : "FAIL");
            ok = ok && resumedOk;

            // 3. The fade really was mid-way when it paused, so 1 is not vacuous.
            const int fromA = FrameDifference(paused[FADE_BEFORE - 1], settledA, pixels);
            const int fromB = FrameDifference(paused[FADE_BEFORE - 1], straight.back(), pixels);
            const bool midOk = fromA > 1 && fromB > 1;
            std::printf("fade: the frame it paused on is %d level(s) from ring A and %d from ring B - %s\n", fromA,
                        fromB, midOk ? "ok" : "FAIL (not in flight)");
            ok = ok && midOk;
            return ok;
        }

        /// The CPU half: the clock itself, and the phase helper, at the start
        /// time. Returns whether both held.
        bool CheckClock()
        {
            bool ok = true;

            Clock clock;
            clock.SetTime(CLOCK_START_SECONDS);
            double expected = 0.0;
            for (int i = 0; i < CPU_FRAMES; ++i)
            {
                expected += static_cast<double>(clock.Update(FRAME_STEP));
            }
            const double advanced = static_cast<double>(clock.GetTime()) - CLOCK_START_SECONDS;
            const bool clockOk = std::fabs(advanced - expected) < 1e-6;
            std::printf("clock: %d frames of 1/60 s from %.0f s advanced %.9f s (expected %.9f) - %s\n", CPU_FRAMES,
                        CLOCK_START_SECONDS, advanced, expected, clockOk ? "ok" : "FAIL");
            ok = ok && clockOk;

            // For the record: what the float accumulator the clock used to be
            // makes of the same frames.
            float legacy = static_cast<float>(CLOCK_START_SECONDS);
            for (int i = 0; i < CPU_FRAMES; ++i)
            {
                legacy += FRAME_STEP;
            }
            std::printf("clock: a float accumulator advances %.6f s over the same frames\n",
                        static_cast<double>(legacy) - CLOCK_START_SECONDS);

            // The phase a shader is handed, stepped frame by frame from the
            // start time: every step rate / 60 of a cycle, mod 1.
            double worst = 0.0;
            float previous = GetCyclePhase(CLOCK_START_SECONDS, HUE_RATE);
            double time = CLOCK_START_SECONDS;
            for (int i = 0; i < CPU_FRAMES; ++i)
            {
                time += static_cast<double>(FRAME_STEP);
                const float phase = GetCyclePhase(time, HUE_RATE);
                double step = static_cast<double>(phase) - static_cast<double>(previous);
                step -= std::floor(step);
                worst = std::max(worst, std::fabs(step - static_cast<double>(HUE_RATE * FRAME_STEP)));
                previous = phase;
            }
            const bool phaseOk = worst < 1e-6;
            std::printf("phase: hue phase steps off rate / 60 by at most %.3g of a cycle - %s\n", worst,
                        phaseOk ? "ok" : "FAIL");
            ok = ok && phaseOk;
            return ok;
        }

        /// One layer that reads time, run on its own: which renderers to add
        /// beside the neon, the config that leaves only that layer's phase
        /// moving, and the part of the frame only that layer draws (a crop in
        /// px, top row first; the whole frame when width is 0).
        typedef struct LayerCase
        {
            const char *name;
            std::vector<RendererLayer> layers;
            Config config;
            int x, y, w, h;
        } LayerCase;

        /// The cases `clock` runs: the composite, and then each layer whose
        /// shader reads a phase of time ALONE - with the neon's hue the only
        /// thing moving in the composite, a frozen phase in another layer would
        /// pass the aggregate check (I128).
        std::vector<LayerCase> LayerCases()
        {
            std::vector<LayerCase> cases;
            cases.push_back({"all layers",
                             {RendererLayer::DROPLETS, RendererLayer::LENS_FLARE, RendererLayer::DEBUG},
                             ClockConfig(),
                             0, 0, 0, 0});

            // The neon alone: its hue (uHuePhase).
            Config neon = ClockConfig();
            neon.droplets.enable = false;
            neon.lensFlare.enable = false;
            neon.debug.showGradientLUT = false;
            cases.push_back({"neon hue", {}, neon, 0, 0, 0, 0});

            // The droplets alone (uDropTime): the neon is off, so nothing else
            // can move the frame.
            Config drops = ClockConfig();
            drops.neon.enable = false;
            drops.lensFlare.enable = false;
            drops.debug.showGradientLUT = false;
            cases.push_back({"droplets time", {RendererLayer::DROPLETS}, drops, 0, 0, 0, 0});

            // The flare alone (uRotation).
            Config flare = ClockConfig();
            flare.neon.enable = false;
            flare.droplets.enable = false;
            flare.debug.showGradientLUT = false;
            cases.push_back({"flare rotation", {RendererLayer::LENS_FLARE}, flare, 0, 0, 0, 0});

            // The debug strip's hue (its own phase accumulator). The strip
            // needs the neon on, and the neon's hue moves too, so only the
            // strip's own rows are compared: it sits at the rect's centre
            // (640, 360), 60% of the half width (192 px) wide and at most
            // 20 px high each way, where the neon draws nothing.
            Config strip = ClockConfig();
            strip.droplets.enable = false;
            strip.lensFlare.enable = false;
            cases.push_back({"debug strip hue", {RendererLayer::DEBUG}, strip, 640 - 150, 360 - 14, 300, 28});
            return cases;
        }

        /// The RGBA pixels of @p frame inside the case's crop.
        RGBA Crop(const RGBA &frame, const LayerCase &layer)
        {
            if (layer.w <= 0)
            {
                return frame;
            }
            RGBA out;
            out.reserve(static_cast<size_t>(layer.w) * layer.h * 4);
            for (int row = layer.y; row < layer.y + layer.h; ++row)
            {
                const size_t from = (static_cast<size_t>(row) * FRAME_WIDTH + layer.x) * 4;
                out.insert(out.end(), frame.begin() + from, frame.begin() + from + static_cast<size_t>(layer.w) * 4);
            }
            return out;
        }

        /// @p frames frames from a fresh effect running @p layer, its clock
        /// started at @p start, each after one Update(1/60), cropped.
        std::vector<RGBA> RenderRun(const LayerCase &layer, double start, int frames)
        {
            EdgeLightingEffect effect;
            CreateEffect(effect);
            for (RendererLayer id : layer.layers)
            {
                effect.AddRenderer(id);
            }
            effect.SetConfig(layer.config);
            effect.GetClock().SetTime(start);
            std::vector<RGBA> out;
            for (int i = 0; i < frames; ++i)
            {
                effect.Update(FRAME_STEP);
                out.push_back(Crop(RenderOnce(effect, FRAME_WIDTH, FRAME_HEIGHT), layer));
            }
            return out;
        }

        /// The droplets layer alone at one clock time, one frame: a fresh
        /// effect whose clock is set to @p clock and stepped by 0.
        RGBA RenderDropletsAt(double clock, float speed)
        {
            LayerCase layer = LayerCases()[2];
            layer.config.droplets.speed = speed;
            EdgeLightingEffect effect;
            CreateEffect(effect);
            effect.AddRenderer(RendererLayer::DROPLETS);
            effect.SetConfig(layer.config);
            effect.GetClock().SetTime(clock);
            effect.Update(0.0f);
            return RenderOnce(effect, FRAME_WIDTH, FRAME_HEIGHT);
        }

        /// Drop time, in uDropTime units either side of the wrap (and of the
        /// reference point), for the seam check: the frames compared are 2 *
        /// DROP_EPSILON apart in the field's own time.
        const double DROP_EPSILON = 0.0005;
        /// How much worse than an ordinary step the seam may be. Measured 0
        /// extra levels and 0 extra pixels on a seamless wrap, against 100+
        /// levels over thousands of pixels when the scroll is not a whole
        /// number of rows per period.
        const int SEAM_EXTRA_LEVELS = 2;
        const double SEAM_PIXEL_RATIO = 1.5;
        const long SEAM_PIXEL_SLACK = 64;

        /// DROPLET_TIME_PERIOD claims the wrap of uDropTime is seamless: the
        /// frame just before it wraps and the frame just after must differ by
        /// no more than two frames that far apart anywhere else do. Run at
        /// speeds 1 and 2.5 (the wrap comes sooner at 2.5).
        bool CheckDropletWrap()
        {
            bool ok = true;
            for (float speed : {1.0f, 2.5f})
            {
                const double rate = DROPLET_TIME_SCALE * static_cast<double>(speed);
                const double wrapAt = DROPLET_TIME_PERIOD / rate;
                const double step = DROP_EPSILON / rate;
                // Across the wrap: drop time P - eps, then eps.
                const RGBA before = RenderDropletsAt(wrapAt - step, speed);
                const RGBA after = RenderDropletsAt(wrapAt + step, speed);
                // The same 2 * eps of drop time elsewhere in the period.
                const double mid = 0.37 * wrapAt;
                const RGBA a = RenderDropletsAt(mid - step, speed);
                const RGBA b = RenderDropletsAt(mid + step, speed);

                long seamPixels = 0;
                long refPixels = 0;
                const int seam = FrameDifference(before, after, seamPixels);
                const int ref = FrameDifference(a, b, refPixels);
                const bool seamOk =
                    seam <= ref + SEAM_EXTRA_LEVELS &&
                    static_cast<double>(seamPixels) <= SEAM_PIXEL_RATIO * static_cast<double>(refPixels) + SEAM_PIXEL_SLACK;
                std::printf("droplet wrap [speed %.1f]: across it %d level(s), %ld px differ; an ordinary %.4f step %d, %ld px - %s\n",
                            static_cast<double>(speed), seam, seamPixels, 2.0 * DROP_EPSILON, ref, refPixels,
                            seamOk ? "ok" : "FAIL (seam)");
                // Not vacuous: the ordinary step moves the picture.
                const bool movesOk = refPixels > 0;
                if (!movesOk)
                {
                    std::printf("droplet wrap [speed %.1f]: the reference step changed no pixel - FAIL (nothing drawn)\n",
                                static_cast<double>(speed));
                }
                ok = ok && seamOk && movesOk;
            }
            return ok;
        }

    }

    /// `neon-scale-check clock [--frames K] [--dump DIR]`: the effect's clock
    /// and the phases its shaders are handed, at a start time of about ten
    /// days - the
    /// uptime an edge device running the effect continuously reaches, and
    /// past 2^19 s (~6.07 days), where a float clock stepped by 1/60 s stopped
    /// moving at all. Fails if:
    ///   - EdgeLighting::Clock, set to the start time, does not advance by the
    ///     sum of 600 frame deltas of 1/60 s to within a microsecond;
    ///   - GetCyclePhase, stepped by 1/60 s there, does not step by
    ///     rate / 60 to within 1e-6 of a cycle every frame;
    ///   - K frames of the neon (hue rotating), the droplets, the lens flare
    ///     (rays spinning) and the debug layer's gradient strip, drawn by an
    ///     effect whose clock starts at that time, differ by more than one
    ///     level from the same K frames drawn by an effect starting at 0. The
    ///     start time, CLOCK_START_SECONDS, is a whole number of cycles of
    ///     every phase involved (the hue's, the flare's and the droplets'
    ///     DROPLET_TIME_PERIOD), so the two runs are owed the same frames;
    ///   - the last of those frames equals the first: the effect stood still.
    /// Prints, for the record, how far a float accumulator would have moved
    /// over the same 600 frames. With --dump DIR, writes the run from 0 as
    /// DIR/clock_NNN.png (RGBA), for `diff` against another build's - how the
    /// change moves frames at an ordinary uptime. Returns the process exit
    /// code.
    int ClockCheck(int argc, char **argv)
    {
        int frames = 30;
        std::string dump;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
            {
                frames = std::max(2, std::atoi(argv[++i]));
            }
            else if (std::strcmp(argv[i], "--dump") == 0 && i + 1 < argc)
            {
                dump = argv[++i];
            }
        }

        bool ok = CheckClock();

        GLSession gl;
        bool firstCase = true;
        for (const LayerCase &layer : LayerCases())
        {
            const std::vector<RGBA> early = RenderRun(layer, 0.0, frames);
            const std::vector<RGBA> late = RenderRun(layer, CLOCK_START_SECONDS, frames);
            if (!dump.empty() && firstCase)
            {
                // The run from 0, for `diff` against another build's: what the
                // change does to frames at an ordinary uptime.
                for (int i = 0; i < frames; ++i)
                {
                    char name[32];
                    std::snprintf(name, sizeof(name), "/clock_%03d.png", i);
                    WritePNG4(dump + name, early[i], FRAME_WIDTH, FRAME_HEIGHT);
                }
            }
            firstCase = false;
            int worst = 0;
            long worstPixels = 0;
            for (int i = 0; i < frames; ++i)
            {
                long pixels = 0;
                const int d = FrameDifference(early[i], late[i], pixels);
                if (d > worst || (d == worst && pixels > worstPixels))
                {
                    worst = d;
                    worstPixels = pixels;
                }
            }
            const bool sameOk = worst <= 1;
            std::printf("render [%s]: %d frames from %.0f s against the same from 0 s: max %d level(s), %ld px differ - %s\n",
                        layer.name, frames, CLOCK_START_SECONDS, worst, worstPixels, sameOk ? "ok" : "FAIL");
            ok = ok && sameOk;

            long movedPixels = 0;
            const int moved = FrameDifference(late.front(), late.back(), movedPixels);
            const bool movedOk = moved > MIN_MOVE_LEVELS;
            std::printf("render [%s]: frame 1 against frame %d from %.0f s: max %d levels, %ld px differ - %s\n",
                        layer.name, frames, CLOCK_START_SECONDS, moved, movedPixels,
                        movedOk ? "ok" : "FAIL (frozen)");
            ok = ok && movedOk;
        }

        // The droplets' wrap of uDropTime is seamless.
        ok = CheckDropletWrap() && ok;

        // The colour cross-fade, at an ordinary uptime and past 2^19 s.
        // Both run (no short circuit): each prints its own failures.
        const bool fadeAtZero = CheckFade(0.0);
        const bool fadeAtStart = CheckFade(CLOCK_START_SECONDS);
        const bool fadeOk = fadeAtZero && fadeAtStart;
        ok = ok && fadeOk;

        std::printf("%s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
}
