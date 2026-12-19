#ifndef _NEON_SCALE_CHECK_SHAPES_CHECK_H_
#define _NEON_SCALE_CHECK_SHAPES_CHECK_H_

namespace NeonScaleCheck
{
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
    int ShapesCheck(int argc, char **argv);
}

#endif
