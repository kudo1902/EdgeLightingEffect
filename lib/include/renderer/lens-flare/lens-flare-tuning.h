#ifndef _EDGE_LIGHTING_LENS_FLARE_TUNING_H_
#define _EDGE_LIGHTING_LENS_FLARE_TUNING_H_

// ---------------------------------------------------------------------------
// Ghost-term constants, shared by lens-flare.frag (and its blit, for
// FLARE_DITHER_STEPS) and the C++ renderer, which solves from them the discs
// outside which each ghost term is exactly zero, so the shader can skip it:
// the bloom radius (exact), the ring radius and floor (necessary only, never
// skipping a lit term) and the hex radius (the circumradius widened by the
// edge, whose half width is the closed form of fwidth - no derivative inside
// the gate). Only the constants both sides need live here. Plain #defines;
// ASCII only.
//
// Change a constant without rebuilding the matching derivation in
// lens-flare-renderer.cpp and the gate clips lit ghost pixels, silently. The
// derivations: docs/design/tuning-notes.md, "Lens flare".
// ---------------------------------------------------------------------------

// clang-format off

/// Bloom term: the constant it is subtracted from, and the per-ghost falloff
/// exponent's scale. `max(FLARE_BLOOM_CUT - pow(lq, size * FLARE_BLOOM_EXP), 0)`.
#define FLARE_BLOOM_CUT     0.01
#define FLARE_BLOOM_EXP     1.4

/// Ring term: the bias it is added to, the shift inside its pow, and that
/// pow's exponent.
/// `max(FLARE_RING_BIAS - pow(l - FLARE_RING_SHIFT, FLARE_RING_EXP) + sin(l * 30), 0)`,
/// and 0 where `l` is not above the shift.
#define FLARE_RING_BIAS     0.001
#define FLARE_RING_SHIFT    0.3
#define FLARE_RING_EXP      (1.0 / 40.0)

/// The share of ghostSize that biases the ring term's radius:
/// `l = length(...) + size * FLARE_RING_L_BIAS`. This is what puts a floor
/// under l, and so under the pow above, which is the whole basis of the ring
/// gate - the renderer cannot derive uRingFloor without it.
#define FLARE_RING_L_BIAS   0.5

/// Hex sprite: the scale from the ghost's position to the sprite's argument
/// `q`, and the apothem - the inradius, where the edge's smoothstep is
/// centred. The scale also sets how far `q` steps per pixel (uHexPx).
#define FLARE_HEX_SCALE      5.0
#define FLARE_HEX_APOTHEM    0.5

/// Floor under the hex edge's half width, so the smoothstep never collapses to
/// a step on a buffer tall enough to make uHexPx vanish.
#define FLARE_HEX_EDGE_FLOOR 1.0e-4

/// Upper bound on |n.x| + |n.y| for the hex's unit edge normals, which is what
/// the closed-form edge width multiplies uHexPx by: sqrt(2). The three normals
/// in use reach 1.4115 at most, so this is a hair loose, and holds for any
/// aperture roll.
#define FLARE_HEX_SPAN_MAX   1.41421356

/// Number of ghost groups scattered along the sun axis. Sizes the shader's
/// GhostBlock array AND the renderer's GhostBlockData that fills it, so the
/// two must agree or the upload disagrees with the std140 layout the shader
/// was compiled against.
#define FLARE_GHOST_COUNT   10

/// Output dither, in 8-bit levels peak to peak, on every write to the caller's
/// target (lens-flare.frag at scale 1.0, lens-flare-blit.frag below it): the
/// haze's gradients are flat enough to band into coloured rings without it.
/// Shader only; 0.0 disables it. Notes: "Flare dither".
#define FLARE_DITHER_STEPS  1.0

// clang-format on

#endif // _EDGE_LIGHTING_LENS_FLARE_TUNING_H_
