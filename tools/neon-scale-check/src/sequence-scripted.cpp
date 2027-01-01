#include "sequence-steps.h"

#include "config-shapes.h"
#include "scenes.h"
#include "renderer/neon/neon-rect-types.h"

#include <functional>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        /// Appends @p count frames of @p config to @p steps, the first one
        /// carrying @p event. Frames after the first are `hold`s.
        void Push(std::vector<Step> &steps, const Config &config, const glm::ivec2 &viewport, int count,
                  const char *event, uint32_t shortcutBypass = 0)
        {
            for (int i = 0; i < count; ++i)
            {
                Step step;
                step.config = config;
                step.viewport = viewport;
                step.events = i == 0 ? event : "hold";
                step.shortcutBypass = shortcutBypass;
                // The generator's rule: the frame on which rect 0's intensity
                // changed is judged against the wider bound.
                step.intensityMoved = !steps.empty() && !config.neon.rects.empty() &&
                                      !steps.back().config.neon.rects.empty() &&
                                      steps.back().config.neon.rects[0].intensity != config.neon.rects[0].intensity;
                steps.push_back(step);
            }
        }

        /// Scripted cases for inputs no random sequence drives: the shape inputs, which
        /// only a config with several shapes reaches, and the glow coverage table's
        /// idle release, which needs 300 frames of frame time
        /// (GLOW_COVER_RELEASE_SECONDS, 5 s, at the harness's 1/60 step). Appended
        /// AFTER every other scripted case, and only under --scripted, so the random
        /// sequences and their digests are unchanged.
        void AppendE1AndReleaseCases(std::vector<ScriptedCase> &cases, const std::function<Config(int, float)> &scene,
                                     const glm::ivec2 &VP)
        {
            for (const float scale : {0.5f, 1.0f})
            {
                const std::string tag = std::string("@") + (scale == 1.0f ? "1.0" : "0.5");
                // The arcs scene (partly lit ring, tables, gather, field all in play).
                // Under a rotating hue for the second half, so the fields serve it.
                // (a) Shape::enable off and on under a held rect: the rect, its
                // shape and the layer must each decide the drawn count.
                {
                    ScriptedCase c;
                    c.name = "shape-enable-toggle" + tag;
                    Config a = scene(9, scale);
                    Push(c.steps, a, VP, 6, "held");
                    Config off = a;
                    off.shapes[0].enable = false;
                    Push(c.steps, off, VP, 6, "shape disabled");
                    Push(c.steps, a, VP, 6, "shape enabled again, same config");
                    Config hue = a;
                    hue.neon.rects[0].hueRotationRate = 0.5f;
                    Push(c.steps, hue, VP, 8, "hue rotating");
                    Config hueOff = hue;
                    hueOff.shapes[0].enable = false;
                    Push(c.steps, hueOff, VP, 6, "shape disabled under a rotating hue");
                    Push(c.steps, hue, VP, 8, "shape enabled again");
                    cases.push_back(std::move(c));
                }
                // (b) A rect's shapeId rebound to another shape and back.
                {
                    ScriptedCase c;
                    c.name = "shape-rebind" + tag;
                    Config a = scene(9, scale);
                    Shape other = a.shapes[0];
                    other.id = a.shapes[0].id + 1;
                    other.geometry.position = glm::vec2(520.0f, 260.0f);
                    other.geometry.width = 520.0f;
                    other.geometry.height = 280.0f;
                    other.geometry.cornerRadius = 40.0f;
                    other.glowSide = GlowSide::OUTSIDE;
                    a.shapes.push_back(other);
                    Push(c.steps, a, VP, 6, "rect on shape 1, shape 2 unused");
                    Config b = a;
                    b.neon.rects[0].shapeId = other.id;
                    Push(c.steps, b, VP, 6, "rect rebound to shape 2");
                    Push(c.steps, a, VP, 6, "rebound to shape 1");
                    Config moved = a;
                    moved.shapes[1].geometry.position += glm::vec2(80.0f, 40.0f);
                    Push(c.steps, moved, VP, 6, "the unused shape moved: nothing drawn changes");
                    cases.push_back(std::move(c));
                }
                // (c) A dangling shapeId (and 0): both resolve to the first shape.
                {
                    ScriptedCase c;
                    c.name = "shape-dangling" + tag;
                    Config a = scene(9, scale);
                    Push(c.steps, a, VP, 6, "shape id 1");
                    Config dangling = a;
                    dangling.neon.rects[0].shapeId = 4242;
                    Push(c.steps, dangling, VP, 6, "dangling shape id");
                    Config zero = a;
                    zero.neon.rects[0].shapeId = 0;
                    Push(c.steps, zero, VP, 6, "shape id 0");
                    Push(c.steps, a, VP, 6, "shape id 1 again");
                    cases.push_back(std::move(c));
                }
                // (d) Two rects on ONE shape, moved together: both instances see
                // the same outline change on the same frame.
                {
                    ScriptedCase c;
                    c.name = "two-rects-one-shape" + tag;
                    Config a = scene(9, scale);
                    NeonRectConfig second = scene(10, scale).neon.rects[0];
                    second.shapeId = a.shapes[0].id;
                    a.neon.rects.push_back(second);
                    Push(c.steps, a, VP, 6, "two rects, one shape");
                    Config m = a;
                    for (int f = 0; f < 8; ++f)
                    {
                        m.shapes[0].geometry.position += glm::vec2(6.0f, 3.5f);
                        Push(c.steps, m, VP, 1, "the shared shape moves");
                    }
                    Push(c.steps, m, VP, 6, "held after the move");
                    Config disabled = m;
                    disabled.shapes[0].enable = false;
                    Push(c.steps, disabled, VP, 4, "the shared shape disabled: both rects hidden");
                    Push(c.steps, m, VP, 6, "enabled again");
                    cases.push_back(std::move(c));
                }
            }
            // The coverage table's idle release. A partly lit ring bakes the
            // table; a uniformly lit one (one full arc, no segments) never reads
            // it, so 320 held frames (5.33 s) pass GLOW_COVER_RELEASE_SECONDS and
            // release it; a partly lit ring then reallocates it and re-bakes
            // every piece. Under a rotating hue during the uniform stretch the
            // field and emission run as well.
            {
                ScriptedCase c;
                c.name = "coverage-release-320";
                Config partial = scene(9, 0.5f);
                partial.neon.rects[0].segmentBoosts.clear();
                partial.neon.rects[0].arcs.assign(1, Arc{});
                partial.neon.rects[0].arcs[0].start = 0.1f;
                partial.neon.rects[0].arcs[0].length = 0.35f;
                Push(c.steps, partial, VP, 4, "partly lit ring: the table is baked");
                Config uniform = partial;
                uniform.neon.rects[0].arcs[0].start = 0.0f;
                uniform.neon.rects[0].arcs[0].length = 1.0f;
                Push(c.steps, uniform, VP, 320, "uniformly lit ring, held past the idle release");
                Config again = partial;
                again.neon.rects[0].arcs[0].start = 0.55f;
                Push(c.steps, again, VP, 8, "partly lit again: the table is reallocated and re-baked");
                Config hue = again;
                hue.neon.rects[0].hueRotationRate = 0.5f;
                Push(c.steps, hue, VP, 6, "hue rotating over the new table");
                cases.push_back(std::move(c));
            }
        }
    }

    std::vector<ScriptedCase> BuildScriptedCases()
    {
        std::vector<ScriptedCase> cases;
        const glm::ivec2 VP(1280, 720);
        const glm::ivec2 VP_SMALL(960, 540);
        auto scene = [](int index, float scale)
        {
            Config c = BaseConfig();
            SCENES[index].apply(c);
            c.neon.resolutionScale = scale;
            return c;
        };
        for (const float scale : {0.5f, 1.0f})
        {
            for (const int sceneIndex : {0, 9, 10})
            {
                const std::string tag = std::string(SCENES[sceneIndex].id) + "@" + (scale == 1.0f ? "1.0" : "0.5");
                // (a) An input changed by a path with no config change: the
                // colour cross-fade re-bakes the gradient LUT every frame
                // of the fade, and a rotating hue moves the phase, while
                // the config holds still.
                {
                    ScriptedCase c;
                    c.name = "transition-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.neon.rects[0].colorTransitionDuration = 0.4f;
                    Push(c.steps, a, VP, 6, "start");
                    Config b = a;
                    b.neon.rects[0].colorStops = {Stop(0.0f, 1.0f, 0.2f, 0.2f), Stop(0.5f, 0.2f, 1.0f, 0.3f)};
                    Push(c.steps, b, VP, 40, "stops changed, then the fade runs on a held config");
                    cases.push_back(std::move(c));
                }
                // The stops edited every frame, opaque (the fields stay), then
                // held, then to and from a stop below full alpha (they go).
                {
                    ScriptedCase c;
                    c.name = "stops-every-frame-" + tag;
                    Config a = scene(sceneIndex, scale);
                    Push(c.steps, a, VP, 6, "start");
                    for (int f = 0; f < 24; ++f)
                    {
                        a.neon.rects[0].colorStops = {Stop(0.0f, 0.04f * float(f), 0.3f, 0.9f),
                                                      Stop(0.5f, 0.9f, 0.5f, 0.1f)};
                        Push(c.steps, a, VP, 1, "opaque stops moving");
                    }
                    Push(c.steps, a, VP, 6, "stops held");
                    a.neon.rects[0].colorStops[0].color.a = 0.4f;
                    Push(c.steps, a, VP, 6, "a translucent stop");
                    a.neon.rects[0].colorStops[0].color.a = 1.0f;
                    Push(c.steps, a, VP, 6, "opaque again");
                    cases.push_back(std::move(c));
                }
                {
                    ScriptedCase c;
                    c.name = "hue-then-stop-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.neon.rects[0].hueRotationRate = 0.5f;
                    Push(c.steps, a, VP, 14, "hue rotating");
                    a.neon.rects[0].hueRotationRate = 0.0f;
                    Push(c.steps, a, VP, 14, "hue stopped");
                    Config moved = a;
                    moved.neon.rects[0].bloomStrength = 0.9f;
                    Push(c.steps, moved, VP, 6, "bloom after the stop");
                    cases.push_back(std::move(c));
                }
                // An unrelated layer moving on every frame under a held neon.
                {
                    ScriptedCase c;
                    c.name = "flare-under-held-neon-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.lensFlare.enable = true;
                    for (int f = 0; f < 24; ++f)
                    {
                        a.lensFlare.perimeterPosition = 0.02f * float(f);
                        Push(c.steps, a, VP, 1, "flare moves");
                    }
                    a.neon.rects[0].lineWidth += 2.0f;
                    Push(c.steps, a, VP, 4, "line width");
                    cases.push_back(std::move(c));
                }
                // (b) A rect removed and added back, and the layer switched
                // off and on (which releases the reduced buffer).
                {
                    ScriptedCase c;
                    c.name = "rect-readd-" + tag;
                    Config a = scene(sceneIndex, scale);
                    Push(c.steps, a, VP, 5, "one rect");
                    Config two = a;
                    ToolShapes::AddRectOnShape(two, a.neon.rects[0], a.shapes[0]);
                    two.shapes[1].geometry.position = glm::vec2(640.0f, 300.0f);
                    two.shapes[1].geometry.width = 400.0f;
                    two.shapes[1].geometry.height = 240.0f;
                    Push(c.steps, two, VP, 5, "rect 1 added");
                    Push(c.steps, a, VP, 5, "rect 1 removed");
                    Push(c.steps, two, VP, 5, "rect 1 added back, same config");
                    Config first = two;
                    first.neon.rects.erase(first.neon.rects.begin());
                    Push(c.steps, first, VP, 5, "rect 0 removed");
                    Push(c.steps, two, VP, 5, "rect 0 added back");
                    cases.push_back(std::move(c));
                }
                {
                    ScriptedCase c;
                    c.name = "layer-off-on-" + tag;
                    Config a = scene(sceneIndex, scale);
                    Push(c.steps, a, VP, 6, "on");
                    Config off = a;
                    off.neon.enable = false;
                    Push(c.steps, off, VP, 4, "layer off");
                    Push(c.steps, a, VP, 6, "layer on, same config");
                    Config oo = a;
                    oo.debug.opaqueOnly = true;
                    Push(c.steps, oo, VP, 3, "opaque only");
                    Push(c.steps, a, VP, 6, "opaque only off");
                    cases.push_back(std::move(c));
                }
                // (c) A viewport change and back.
                {
                    ScriptedCase c;
                    c.name = "viewport-there-and-back-" + tag;
                    Config a = scene(sceneIndex, scale);
                    Push(c.steps, a, VP, 6, "1280x720");
                    Push(c.steps, a, VP_SMALL, 6, "960x540");
                    Push(c.steps, a, VP, 6, "back to 1280x720");
                    cases.push_back(std::move(c));
                }
                // Inputs only one key names: the rect moved with nothing
                // else (the gather's centre, the shading's transform), a
                // feather changed alone (no mesh moves), the sample count,
                // a segment added and removed (the gather's attachments).
                {
                    ScriptedCase c;
                    c.name = "rect-move-" + tag;
                    Config a = scene(sceneIndex, scale);
                    Push(c.steps, a, VP, 6, "still");
                    Config b = a;
                    b.shapes[0].geometry.position += glm::vec2(97.0f, 61.0f);
                    Push(c.steps, b, VP, 6, "rect moved");
                    Push(c.steps, a, VP, 6, "rect moved back");
                    cases.push_back(std::move(c));
                }
                {
                    ScriptedCase c;
                    c.name = "feather-only-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.shapes[0].glowSide = GlowSide::OUTSIDE;
                    Push(c.steps, a, VP, 6, "one-sided glow");
                    Config b = a;
                    b.shapes[0].glowSideSoftness = 9.0f;
                    Push(c.steps, b, VP, 6, "side softness");
                    Config d = b;
                    d.neon.rects[0].outsideCutoff.softness = 7.0f;
                    d.neon.rects[0].outsideCutoff.size = 60.0f;
                    Push(c.steps, d, VP, 6, "outside cutoff");
                    Config e = d;
                    e.neon.rects[0].outsideCutoff.softness = 2.0f;
                    Push(c.steps, e, VP, 6, "outside cutoff softness alone");
                    Push(c.steps, a, VP, 6, "back");
                    cases.push_back(std::move(c));
                }
                {
                    ScriptedCase c;
                    c.name = "samples-and-segment-" + tag;
                    Config a = scene(sceneIndex, scale);
                    Push(c.steps, a, VP, 6, "still");
                    Config b = a;
                    b.neon.rects[0].numSamples = 256;
                    Push(c.steps, b, VP, 6, "numSamples 256");
                    Config d = a;
                    SegmentBoost seg;
                    seg.position = 0.3f;
                    seg.length = 0.12f;
                    seg.boost = 1.5f;
                    d.neon.rects[0].segmentBoosts.push_back(seg);
                    Push(c.steps, d, VP, 6, "segment added");
                    Push(c.steps, a, VP, 6, "segment removed");
                    cases.push_back(std::move(c));
                }
                // The fields' schedule under a rotating hue: a config the
                // field reads changes (bloom) and must make the next bake
                // wait; one it does not read (the opaque fill) must not.
                {
                    ScriptedCase c;
                    c.name = "field-schedule-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.neon.rects[0].hueRotationRate = 0.5f;
                    Push(c.steps, a, VP, 12, "hue rotating, field settled");
                    Config b = a;
                    b.neon.rects[0].bloomStrength = 0.8f;
                    Push(c.steps, b, VP, 12, "bloom changed");
                    Config d = b;
                    d.neon.rects[0].opaqueMode = OpaqueMode::INSIDE;
                    d.neon.rects[0].opaqueColor = glm::vec4(0.1f, 0.1f, 0.2f, 1.0f);
                    Push(c.steps, d, VP, 12, "opaque fill switched on");
                    Config e = d;
                    e.neon.rects[0].colorStops = {Stop(0.0f, 0.9f, 0.3f, 0.2f), Stop(0.5f, 0.2f, 0.4f, 1.0f)};
                    Push(c.steps, e, VP, 12, "stops changed");
                    cases.push_back(std::move(c));
                }
                // The sample count alone, under a rotating hue with the field
                // settled: the gather's walk depends on it, so the field's
                // key has to see it. Then back, and the sample block's
                // contents (not the count) moved by the segment's length.
                {
                    ScriptedCase c;
                    c.name = "num-samples-hue-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.neon.rects[0].hueRotationRate = 0.5f;
                    // A partial arc: with the default full ring every sample
                    // is lit and the count changes nothing the field holds.
                    a.neon.rects[0].arcs.assign(1, DefaultArc());
                    a.neon.rects[0].arcs[0].start = 0.1f;
                    a.neon.rects[0].arcs[0].length = 0.12f;
                    SegmentBoost seg;
                    seg.position = 0.6f;
                    seg.length = 0.03f;
                    seg.boost = 6.0f;
                    seg.id = 1;
                    a.neon.rects[0].segmentBoosts.assign(1, seg);
                    Push(c.steps, a, VP, 12, "hue rotating, field settled");
                    Config b = a;
                    b.neon.rects[0].numSamples = 1;
                    Push(c.steps, b, VP, 12, "numSamples only");
                    Config d = b;
                    d.neon.rects[0].numSamples = 2;
                    Push(c.steps, d, VP, 12, "numSamples again");
                    cases.push_back(std::move(c));
                }
                // Inputs that only the glow quad's mesh stamp shadows in pass
                // 1b's key (makeShadeKey): the cutoffs' softness one at a
                // time, and the filament's falloff under a wide glow. Held
                // (no hue), so pass 1b is skipped unless the key sees them.
                {
                    ScriptedCase c;
                    c.name = "cutoff-softness-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.neon.rects[0].insideCutoff.enable = true;
                    a.neon.rects[0].insideCutoff.size = 40.0f;
                    a.neon.rects[0].outsideCutoff.enable = true;
                    a.neon.rects[0].outsideCutoff.size = 40.0f;
                    Push(c.steps, a, VP, 8, "cutoffs on, held");
                    Config b = a;
                    b.neon.rects[0].insideCutoff.softness = 20.0f;
                    Push(c.steps, b, VP, 8, "inside softness only");
                    Config d = b;
                    d.neon.rects[0].outsideCutoff.softness = 24.0f;
                    Push(c.steps, d, VP, 8, "outside softness only");
                    cases.push_back(std::move(c));
                }
                {
                    ScriptedCase c;
                    c.name = "falloff-wide-glow-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.neon.rects[0].glowRadius = 60.0f;
                    Push(c.steps, a, VP, 8, "wide glow, held");
                    Config b = a;
                    b.neon.rects[0].filamentFalloff = 3.0f;
                    Push(c.steps, b, VP, 8, "filament falloff only");
                    Config d = b;
                    d.neon.rects[0].filamentFalloff = 0.5f;
                    Push(c.steps, d, VP, 8, "filament falloff again");
                    cases.push_back(std::move(c));
                }
                // The shortcut bypasses switched on and off mid-sequence, on
                // frames with and without a config change (NeonBypass says a
                // geometry rebuild is what applies one), under a held neon.
                {
                    ScriptedCase c;
                    c.name = "shortcut-toggle-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.neon.rects[0].glowRadius = 3.0f;
                    const uint32_t hole = static_cast<uint32_t>(NeonBypass::GLOW_HOLE);
                    const uint32_t corner = static_cast<uint32_t>(NeonBypass::CORNER_SKIP);
                    Push(c.steps, a, VP, 6, "held, shortcuts on", 0);
                    Push(c.steps, a, VP, 6, "hole bypassed, no config change", hole);
                    Config b = a;
                    b.neon.rects[0].bloomStrength = 0.7f;
                    Push(c.steps, b, VP, 6, "bloom changed under the bypass", hole);
                    Push(c.steps, b, VP, 6, "hole and corner skip bypassed, no change", hole | corner);
                    Config d = b;
                    d.neon.rects[0].bloomStrength = 0.9f;
                    Push(c.steps, d, VP, 6, "bloom changed, bypasses on", hole | corner);
                    Push(c.steps, d, VP, 6, "bypasses off, no change", 0);
                    Config e = d;
                    e.neon.rects[0].bloomStrength = 1.1f;
                    Push(c.steps, e, VP, 6, "bloom changed, bypasses off", 0);
                    cases.push_back(std::move(c));
                }
                // A width-only viewport change under a rect that straddles
                // the right edge: the gather's buffer is clipped to the
                // viewport, so a held gather may not serve a wider one.
                {
                    ScriptedCase c;
                    c.name = "viewport-width-straddle-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.shapes[0].geometry.position.x = 700.0f;
                    a.shapes[0].geometry.width = 600.0f;
                    Push(c.steps, a, glm::ivec2(1000, 720), 8, "narrow viewport, rect past its right edge");
                    Push(c.steps, a, glm::ivec2(1280, 720), 8, "viewport widened, config held");
                    Push(c.steps, a, glm::ivec2(1000, 720), 6, "narrowed again");
                    Push(c.steps, a, glm::ivec2(1500, 720), 6, "widened further");
                    cases.push_back(std::move(c));
                }
                // (d) An intensity-only move, then a stop, then a change.
                {
                    ScriptedCase c;
                    c.name = "intensity-then-stop-" + tag;
                    Config a = scene(sceneIndex, scale);
                    a.neon.rects[0].hueRotationRate = 0.5f;
                    Push(c.steps, a, VP, 6, "hue rotating, settled");
                    for (int f = 0; f < 10; ++f)
                    {
                        a.neon.rects[0].intensity = 1.0f + 0.04f * float(f);
                        Push(c.steps, a, VP, 1, "intensity moves");
                    }
                    Push(c.steps, a, VP, 6, "intensity stopped");
                    Config moved = a;
                    moved.neon.rects[0].glowRadius += 6.0f;
                    Push(c.steps, moved, VP, 6, "glow radius after the stop");
                    Config still = moved;
                    still.neon.rects[0].hueRotationRate = 0.0f;
                    Push(c.steps, still, VP, 6, "hue stopped");
                    for (int f = 0; f < 6; ++f)
                    {
                        still.neon.rects[0].intensity -= 0.05f;
                        Push(c.steps, still, VP, 1, "intensity moves on a still hue");
                    }
                    Push(c.steps, still, VP, 6, "stop");
                    Push(c.steps, scene(sceneIndex, scale), VP, 4, "back to the scene");
                    cases.push_back(std::move(c));
                }
            }
            // (e) A resolution scale change and back.
            {
                ScriptedCase c;
                c.name = std::string("scale-change-from-") + (scale == 1.0f ? "1.0" : "0.5");
                Config a = scene(9, scale);
                Push(c.steps, a, VP, 6, "scale");
                Config other = a;
                other.neon.resolutionScale = scale == 1.0f ? 0.5f : 1.0f;
                Push(c.steps, other, VP, 6, "other scale");
                Push(c.steps, a, VP, 6, "back");
                other.neon.resolutionScale = 0.35f;
                Push(c.steps, other, VP, 6, "0.35");
                cases.push_back(std::move(c));
            }
        }
        AppendE1AndReleaseCases(cases, scene, VP);
        return cases;
    }
}
