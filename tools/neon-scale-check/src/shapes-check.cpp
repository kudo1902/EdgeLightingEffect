#include "modes.h"

#include "config-shapes.h"
#include "harness.h"
#include "scenes.h"

#include "renderer/renderer-id.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        bool gVerbose = false;
        int gFailures = 0;

        const std::vector<RendererLayer> ALL_LAYERS = {RendererLayer::NEON, RendererLayer::DROPLETS,
                                                       RendererLayer::LENS_FLARE, RendererLayer::SPOTLIGHT,
                                                       RendererLayer::DEBUG};

        /// One frame of @p config in a fresh effect.
        RGB Fresh(const Config &config)
        {
            EdgeLightingEffect effect;
            CreateEffect(effect, ALL_LAYERS);
            return Render(effect, config);
        }

        void Expect(bool ok, const std::string &what)
        {
            if (!ok)
            {
                ++gFailures;
            }
            if (!ok || gVerbose)
            {
                std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
            }
        }

        /// The two frames must match byte for byte.
        void Same(const std::string &name, const RGB &a, const RGB &b)
        {
            const int worst = MaxDifference(a, b);
            Expect(worst == 0, name + " (max difference " + std::to_string(worst) + ")");
        }

        /// The two frames must differ: a guard that a comparison is not vacuous.
        void Differ(const std::string &name, const RGB &a, const RGB &b)
        {
            Expect(MaxDifference(a, b) > 0, name + " (the frames differ)");
        }

        /// Shape 2 (id 2): a rect no neon rect uses, away from shape 1's place.
        Shape SecondShape()
        {
            Shape shape;
            shape.id = 2;
            shape.geometry.width = 420.0f;
            shape.geometry.height = 240.0f;
            shape.geometry.position = glm::vec2(700.0f, 330.0f);
            shape.geometry.cornerRadius = 40.0f;
            shape.glowSide = GlowSide::OUTSIDE;
            return shape;
        }

        /// Neon, droplets, flare and a clipped spotlight over a dark frame.
        Config LayersConfig()
        {
            Config c = BaseConfig();
            c.neon.resolutionScale = 1.0f;
            c.neon.rects[0].glowRadius = 20.0f;
            c.droplets.enable = true;
            c.droplets.bandWidth = 60.0f;
            c.lensFlare.enable = true;
            c.lensFlare.resolutionScale = 1.0f;
            c.lensFlare.perimeterPosition = 0.2f;
            c.spotlight.enable = true;
            c.spotlight.lamps.clear();
            SpotLight lamp;
            lamp.position = glm::vec2(640.0f, 20.0f);
            lamp.angle = 90.0f;
            lamp.throwLength = 900.0f;
            lamp.clipped = true;
            c.spotlight.lamps.push_back(lamp);
            c.spotlight.clipArea.mode = ClipMode::KEEP_INSIDE;
            c.spotlight.clipArea.width = 500.0f;
            c.spotlight.clipArea.height = 300.0f;
            c.spotlight.clipArea.position = glm::vec2(100.0f, 100.0f);
            c.shapes.push_back(SecondShape());
            return c;
        }

        void Dangling()
        {
            std::printf("dangling ids resolve to the first shape\n");
            Config first = LayersConfig();
            Config dangling = first;
            dangling.neon.rects[0].shapeId = 99;
            dangling.droplets.followShape = 99;
            dangling.lensFlare.followShape = 99;
            dangling.debug.shape = 99;
            dangling.debug.showWireframe = true;
            first.debug.showWireframe = true;
            dangling.spotlight.clipFollowsShape = true;
            dangling.spotlight.clipShape = 99;
            first.spotlight.clipFollowsShape = true;
            first.spotlight.clipShape = 0;
            const RGB frameFirst = Fresh(first);
            Same("every follower's dangling id draws the first shape", Fresh(dangling), frameFirst);
            Config other = first;
            other.neon.rects[0].shapeId = 2;
            other.droplets.followShape = 2;
            other.lensFlare.followShape = 2;
            other.debug.shape = 2;
            other.spotlight.clipShape = 2;
            Differ("following shape 2 is not following shape 1", Fresh(other), frameFirst);
        }

        void RectLessShape()
        {
            std::printf("droplets and flare follow a shape no rect uses\n");
            Config follow = LayersConfig();
            follow.droplets.followShape = 2;
            follow.lensFlare.followShape = 2;
            follow.neon.enable = false;
            follow.spotlight.enable = false;
            // The same geometry and side on the first shape, followed by default.
            Config moved = follow;
            moved.droplets.followShape = 0;
            moved.lensFlare.followShape = 0;
            moved.shapes[0] = SecondShape();
            moved.shapes[0].id = 1;
            Same("shape 2 followed == its geometry on shape 1", Fresh(follow), Fresh(moved));
            Config base = follow;
            base.droplets.followShape = 0;
            base.lensFlare.followShape = 0;
            Differ("the followed shape moves the layers", Fresh(follow), Fresh(base));
        }

        void SharedShape()
        {
            std::printf("two rects on one shape\n");
            Config shared = LayersConfig();
            shared.droplets.enable = false;
            shared.lensFlare.enable = false;
            shared.spotlight.enable = false;
            NeonRectConfig second = shared.neon.rects[0];
            second.colorStops = {Stop(0.0f, 1.0f, 0.5f, 0.1f)};
            second.intensity = 1.5f;
            shared.neon.rects.push_back(second); // shapeId 0: the first shape too
            Config copies = shared;
            copies.neon.rects.resize(1);
            copies.shapes.resize(1); // no rect-less shape 2: a rect that took the wrong slot would differ
            ToolShapes::AddRectOnShape(copies, second, shared.shapes[0]);
            Same("a shared shape == a copy of it per rect", Fresh(shared), Fresh(copies));
            Config alone = shared;
            alone.neon.rects.resize(1);
            Differ("the second rect draws", Fresh(shared), Fresh(alone));
        }

        void DebugAnnotation()
        {
            std::printf("the debug strip and dots follow the annotated rect\n");
            Config c = LayersConfig();
            c.droplets.enable = false;
            c.lensFlare.enable = false;
            c.spotlight.enable = false;
            NeonRectConfig second = c.neon.rects[0];
            second.colorStops = {Stop(0.0f, 1.0f, 0.5f, 0.1f)};
            ToolShapes::AddRectOnShape(c, second, SecondShape());
            c.debug.enable = true;
            c.debug.showGradientLUT = true;
            c.debug.showColorStops = true;
            // Rect 0 is annotated and off, rect 1 draws: nothing to annotate.
            c.debug.rect = 0;
            c.neon.rects[0].enable = false;
            Config none = c;
            none.debug.showGradientLUT = false;
            none.debug.showColorStops = false;
            Same("an annotated rect that is off draws no strip or dots", Fresh(c), Fresh(none));
            Config on = c;
            on.debug.rect = 1;
            Config onNone = on;
            onNone.debug.showGradientLUT = false;
            onNone.debug.showColorStops = false;
            Differ("the annotated rect on draws them", Fresh(on), Fresh(onNone));
        }

        void Disabled()
        {
            std::printf("a disabled shape hides its followers\n");
            Config on = LayersConfig();
            on.debug.showWireframe = true;
            on.spotlight.clipFollowsShape = true;
            Config off = on;
            off.shapes[0].enable = false;
            // The followers switched off by hand: the layer enables, with the shape enabled.
            Config byHand = on;
            byHand.neon.enable = false;
            byHand.droplets.enable = false;
            byHand.lensFlare.enable = false;
            byHand.debug.showWireframe = false;
            Same("neon, droplets, flare and the box are gone", Fresh(off), Fresh(byHand));
            Differ("the shape's followers draw while it is enabled", Fresh(on), Fresh(byHand));
            // A clip that follows the disabled shape keeps clipping to it.
            Config clipOn = byHand;
            clipOn.spotlight.clipFollowsShape = true;
            Config clipOff = clipOn;
            clipOff.shapes[0].enable = false;
            Same("a spotlight clip following the shape ignores its enable", Fresh(clipOff), Fresh(clipOn));
            Config noClip = clipOn;
            noClip.spotlight.clipFollowsShape = false;
            Differ("the clip follows the shape", Fresh(clipOn), Fresh(noClip));
        }

        void Clip()
        {
            std::printf("the spotlight's clip follows a shape\n");
            Config by = LayersConfig();
            by.neon.enable = false;
            by.droplets.enable = false;
            by.lensFlare.enable = false;
            by.spotlight.resolutionScale = 1.0f;
            // Followed: the clip area's own box is overridden by shape 2.
            Config follow = by;
            follow.spotlight.clipFollowsShape = true;
            follow.spotlight.clipShape = 2;
            Config manual = by;
            manual.spotlight.clipArea.position = by.shapes[1].geometry.position;
            manual.spotlight.clipArea.width = by.shapes[1].geometry.width;
            manual.spotlight.clipArea.height = by.shapes[1].geometry.height;
            manual.spotlight.clipArea.cornerRadius = by.shapes[1].geometry.cornerRadius;
            Same("following shape 2 == the same box set by hand", Fresh(follow), Fresh(manual));
            Differ("the clip's own box is not the shape's", Fresh(follow), Fresh(by));

            // One effect: the shape moves, nothing else changes. The strips are
            // rebuilt from the RESOLVED clip, so the frame matches a fresh effect's.
            EdgeLightingEffect effect;
            CreateEffect(effect, ALL_LAYERS);
            const RGB before = Render(effect, follow);
            Config moved = follow;
            moved.shapes[1].geometry.position = glm::vec2(300.0f, 250.0f);
            moved.shapes[1].geometry.width = 700.0f;
            const RGB after = Render(effect, moved);
            Same("a followed shape moved: the strips rebuild", after, Fresh(moved));
            Differ("the move changes the frame", after, before);
        }
    } // namespace

    /// `neon-scale-check shapes [--verbose]`: E1's shapes, through the renderers.
    /// A shape owns the outline and the one-sided cut; the neon rects, the
    /// droplets, the lens flare, the debug box and (optionally) the spotlight's
    /// clip area name the shape they follow by id. Every case renders two
    /// configs that must draw the SAME frame, byte for byte:
    ///   - a dangling id (neon rect, droplets, flare, clip) against the first shape;
    ///   - a flare and droplets following a shape no rect uses against the same
    ///     geometry on the first shape;
    ///   - two rects sharing one shape against two rects on copies of it;
    ///   - a disabled shape against the layers that follow it switched off, with
    ///     a spotlight clip that follows it unaffected;
    ///   - a spotlight clip following a shape against the same area set by hand,
    ///     and, on one effect, the shape MOVED with nothing else changing against
    ///     a fresh effect at the new place (the strips rebuild);
    /// and each guards itself against passing vacuously (the two frames it
    /// compares must differ from a frame where the thing was left out).
    /// Returns the process exit code: non-zero on any mismatch.
    int ShapesCheck(int argc, char **argv)
    {
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--verbose") == 0)
            {
                gVerbose = true;
            }
        }
        const GLSession gl;
        Dangling();
        RectLessShape();
        SharedShape();
        DebugAnnotation();
        Disabled();
        Clip();
        std::printf("shapes: %d failure(s)\n", gFailures);
        return gFailures == 0 ? 0 : 1;
    }
} // namespace NeonScaleCheck
