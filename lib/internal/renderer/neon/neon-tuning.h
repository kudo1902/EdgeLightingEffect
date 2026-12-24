#ifndef _EDGE_LIGHTING_NEON_TUNING_H_
#define _EDGE_LIGHTING_NEON_TUNING_H_

// ---------------------------------------------------------------------------
// Neon tuning constants, shared by the neon shaders (generate-shaders.cmake
// pastes this file in) and the C++ renderer. Plain #defines, so one file
// compiles as GLSL ES 3.00 and as C++; ASCII only.
//
// px constants are FULL-RESOLUTION px and the shader converts them with
// uResolutionScale, unless a note says BUFFER px. Each note states what a
// constant means and what must change with it; the derivations and
// measurements behind the values are in docs/design/tuning-notes.md, one
// section per note, named by the note's "Notes:" line.
// ---------------------------------------------------------------------------

// clang-format off
// --- Filament (the sharp bright line).
//     FILAMENT_MIN_HALF_WIDTH floors the STATED width (full-res px, converted
//     with uResolutionScale): lineWidth 0 means no line, faded in by lineGate.
//     FILAMENT_NYQUIST_* is the SAMPLING floor, in BUFFER px (NOT converted):
//     the profile must keep MIN_SHARE of its peak SAMPLE_PX out, i.e.
//         sigma >= SAMPLE_PX / pow(log2(1 / MIN_SHARE), 1/N)
//     evaluated by neon.frag and NeonInputs::SetupGeometry, both gated to
//     scales below 1.0. At the default falloff (N = 2) it is exactly 0.5 buffer
//     px. Notes: "Filament floors". ---
#define FILAMENT_MIN_HALF_WIDTH   0.5
#define FILAMENT_NYQUIST_SAMPLE_PX 1.0
#define FILAMENT_NYQUIST_MIN_SHARE 0.0625
#define FILAMENT_GAIN             12.0

// --- Continuous-arc filament gate feathers (neon.frag).
//     INWARD FEATHER: the smooth ramp sits INSIDE the arc's own perimeter
//     span, so nothing outside the arc gets lit -> no corner bleed regardless
//     of width, no perpendicular spike, and the profile is a plain smoothstep
//     that reads the same on straight edges and at corners. Trade-off: the
//     visible arc appears inset by these widths (arc lights up at
//     start + TAIL_FEATHER_PX and ends at start + length - HEAD_FEATHER_PX).
//     Values are pixel-space spans, divided by the current perimeter at the
//     call site, and capped per-arc by ARC_FEATHER_MAX_SHARE below. ---
#define HEAD_FEATHER_PX           14.0
#define TAIL_FEATHER_PX           14.0

// --- Cap on each feather, as a share of the arc's own length, so a short arc
//     keeps its full peak on any rect; 0.4 leaves a 0.2 * length plateau. An arc
//     longer than (HEAD + TAIL) / 0.4 px never reaches it. Notes: "Arc feather
//     cap". ---
#define ARC_FEATHER_MAX_SHARE     0.4

// --- Halo (sharp coloured glow). Halo and bloom are the closed forms of the
//     old perimeter sums, taken over eight finite pieces: the four straights,
//     trimmed to their tangent points, and the four corner arcs, each developed
//     onto its own tangent at rate sqrt(rho * min(rho, r)) (neon.frag's
//     haloSegment, bloomSegment, arcTangentSegment). The NORM factors keep the
//     old peaks at ad = 0 (0.86 halo, 1.005 bloom); the lit interior floor is
//     intended. The corner block is gated on the uniform uCornerRadius > 0, so
//     a sharp rect pays nothing: re-time a cornerRadius 0 scene as well as a
//     rounded one after touching it. Notes: "Halo and bloom: the closed form and
//     the corners". ---
#define HALO_GAIN                 0.90
#define HALO_NORM_FACTOR          0.43

// --- Width of the COLOUR gather kernel, as a FRACTION OF THE PERIMETER: the
//     gradient LUT is indexed by perimeter fraction, so a kernel in px would
//     blend the stops differently on every rect size. Holds the anti-bead
//     margin at 1.13 sample spacings everywhere, independent of numSamples and
//     glowRadius; 0.0088 is 24 px on the stock 800x600. Unit-free: NO
//     uResolutionScale correction (the perimeter is already scaled). Notes:
//     "Colour kernel". ---
#define COLOR_BLEND_PERIM_FRAC    0.0088

// --- Emission on/off ramp: halo and bloom fade in over glowRadius = [0, this]
//     so glowRadius 0 reads as filament only. A fixed px span (a size-derived one
//     would tie brightness to rect size); full-res px, so the shader multiplies
//     it by uResolutionScale. ---
#define GLOW_GATE_FADE_PX         2.0

// --- Lower bound on the analytic emission widths. Guards the divides only;
//     anything this small is already multiplied out by GLOW_GATE_FADE_PX. ---
#define EMISSION_MIN_WIDTH        1e-3

// --- Degenerate guard in arcTangentSegment (neon.frag): a fragment exactly on
//     an arc centre has no direction (it takes the nearer tangent point) and a
//     zero rho (floored, to keep a NaN out). Unit-free. ---
#define ARC_FRAME_EPSILON         1e-6

// --- Bloom (wide background spill). See the halo note above for the closed
//     form; BLOOM_SPACING_FLOOR is gone with the gather. ---
#define BLOOM_REACH_TO_GLOW       6.0
#define BLOOM_NORM_FACTOR         0.32

// --- Travelling-segment array size (shared by C++ vector cap + GLSL uniform array) ---
#define MAX_SEGMENT_BOOSTS        8

// --- Arc range array size (shared by C++ vector cap + GLSL uniform array).
//     Each arc gates a slice of the perimeter with its own colour + intensity.
//     Overlap resolves winner-take-all (max mask*intensity wins). ---
#define MAX_ARCS                  8

// --- Slots of the per-rect shade block (RectBlock in neon-common.glsl, one
//     NeonRect per slot). One while every rect still draws its own passes;
//     the batched pass grows it. The shading reads its slot through
//     NEON_RECT_SLOT, defined in neon-common.glsl. ---
#define NEON_RECT_SLOTS           1

// The most rects the BATCHED composites sum: one sampler (uWindow0..3) and one
// BatchBlock element each, and a fragment shader has 16 texture units, of
// which the ring's own shading takes eight. With more drawing, the neon falls
// back to over-compositing (NeonRenderer).
#define NEON_BATCH_RECTS          4

// --- Crossing tiles (neon-batch-tiles.h): the pieces of a rect's ring that a
//     lower ring draws. 4 strips of a ring, 2 pieces at most per lower rect,
//     rects 1..3 have 1..3 lower: 4 * 2 * 6. The atlas holding them is sized in
//     ATLAS_STEP texels and kept until it is ATLAS_SLACK times too big. ---
#define NEON_BATCH_TILES          48
#define ATLAS_STEP                64
#define ATLAS_SLACK               4

// The largest value a rect's linear (pre-tone-map) buffer and the sum of them
// hold, under half float's 65504.
#define NEON_LINEAR_MAX           65000.0

// --- Perimeter gather-loop upper bound. Sizes the LoopSamplesBlock UBO and
//     the shader's array. The gather iterates only uNumSamples of them
//     (NeonRectConfig::numSamples, which defaults to this), so it is a ceiling,
//     not a fixed cost. ---
#define NEON_MAX_LOOP_SAMPLES     128

// --- Glow coverage table (neon-glow-cover.frag, laid out in neon-pieces.glsl):
//     four bands of ROWS rows, each a straight on the left and a corner on the
//     right, the band's columns split in proportion to their lengths
//     (uGlowCoverSplit). The straight has OVERHANG columns past each end, the
//     corner CORNER_OVERHANG each side and a guard texel at each end; each
//     interior keeps at least MIN_INTERIOR. ROWS and HEIGHT are fixed; the width
//     is a parameter stored with the table (uGlowCoverLayout), MIN_WIDTH to
//     MAX_WIDTH in WIDTH_STEP steps. Notes: "Coverage table size". ---
#define GLOW_COVER_MAX_WIDTH      1024
#define GLOW_COVER_MIN_WIDTH      256
#define GLOW_COVER_WIDTH_STEP     64
#define GLOW_COVER_ROWS           32
#define GLOW_COVER_OVERHANG       64
#define GLOW_COVER_CORNER_OVERHANG 32
#define GLOW_COVER_MIN_INTERIOR   16
#define GLOW_COVER_HEIGHT         (4 * GLOW_COVER_ROWS)

// --- The coverage table's width (GetGlowCoverWidth), in full-res px:
//         S    = clamp(PX_PER_COLUMN_PER_KH * kh, MIN_PX_PER_COLUMN, MAX_PX_PER_COLUMN)
//         need = 2 + 2 OVERHANG + 2 CORNER_OVERHANG + ceil(L / S)
//         W    = clamp(need rounded up to WIDTH_STEP, MIN_WIDTH, MAX_WIDTH)
//     L the longest band (its straight plus quarter arc), kh the halo width.
//     Calibrated to read within 2 levels of the 1024-wide table. Notes:
//     "Coverage table width". ---
#define GLOW_COVER_PX_PER_COLUMN_PER_KH 0.8
#define GLOW_COVER_MIN_PX_PER_COLUMN    1.6
#define GLOW_COVER_MAX_PX_PER_COLUMN    5.0

// --- The segment table (GetGlowCoverSegmentWidth, neon-glow-cover-fill.frag):
//     the segments' two channels, baked at a width of their own and copied in.
//         sigma = 0.3536 x the shortest lit segment's length x perimeter   (full-res px)
//         need  = 2 + 2 SEG_OVERHANG + 2 SEG_CORNER_OVERHANG + ceil(L / (sigma / SEG_COLUMNS_PER_SIGMA))
//         W     = clamp(need rounded up to WIDTH_STEP, SEG_MIN_WIDTH, the main table's width)
//     At SEG_DIRECT_SHARE of the main width or more, the segments bake into the
//     main table directly. Notes: "Segment table width". ---
#define GLOW_COVER_SEG_COLUMNS_PER_SIGMA 4.0

// --- How far the coverage bake integrates a segment's bell either side of its
//     centre, in units of 1 / invSigma (3 is 4.24 sigma). The bake
//     (segmentsOnPiece) and GetGlowCoverDirtySegmentPieces both read it: change
//     one and the other follows, or a piece the bell reaches is not re-baked.
//     The SEG_* lines after it belong to the segment table above. Notes: "Bell
//     reach". ---
#define GLOW_COVER_BELL_REACH            3.0
#define GLOW_COVER_SEG_OVERHANG          16
#define GLOW_COVER_SEG_CORNER_OVERHANG   8
#define GLOW_COVER_SEG_MIN_WIDTH         128
#define GLOW_COVER_SEG_DIRECT_SHARE      0.75

// --- Grading ---
#define TONE_MAP_SHOULDER         0.6
#define GAMMA_EXPONENT            0.85

// --- The output dither (R7), peak to peak in 8-bit levels: neonDither
//     (neon-grade.glsl) adds noise in +/- half this to every colour the neon
//     writes to the caller's framebuffer - the blit, the edge ring and the
//     ring's field composite, never an offscreen buffer. The halo and bloom
//     are slow gradients that cross a level only every few px, up to tens of
//     px in the dark tail, so an undithered write draws concentric contour
//     rings around the rect. 1.0 is the least that removes them; 0 turns the
//     dither off. It assumes an 8-bit target. ---
#define OUTPUT_DITHER_LSB         1.0

// --- Epsilons ---
#define WSUM_EPSILON              1e-6

// --- One-sided cut guard band, in BUFFER px (NOT converted). The blit applies
//     the cut at destination resolution; pass 1b only culls, this far past it,
//     so the blit's bilinear filter rebuilds the boundary from lit texels, not
//     from black: one texel of filter reach plus the diagonal and the phase. Not
//     used by the edge ring (uBlitOwnsCut 0). Notes: "Blit guard bands". ---
#define BLIT_SIDE_GUARD_PX        2.0

// --- Cutoff guard band, in BUFFER px: the same for the inside / outside
//     cutoffs, which the blit also applies at destination resolution. Not used
//     by the edge ring. Notes: "Blit guard bands: the cutoffs". ---
#define BLIT_CUTOFF_GUARD_PX      2.0

// --- Edge ring width. CPU only (GetRingWidth). The ring reaches
//         R = max(reach(1.0), reach(scale)) + RING_GUARD_TEXELS / scale
//     full-res px either side of the edge, reach(s) being the filament's reach
//     at scale s. 1.0 is the smallest guard that holds 2/255 at scales 0.5 and
//     0.25. Notes: "Edge ring width". ---
#define RING_GUARD_TEXELS         1.0

// --- Gather resolution. CPU only (GetGatherScale):
//         clamp(GATHER_TEXELS_PER_KERNEL / kc, GATHER_MIN_SCALE,
//               min(resolutionScale, GATHER_MAX_SCALE))
//     kc = perimeter * COLOR_BLEND_PERIM_FRAC, the colour kernel in full-res px.
//     Two texels per kc is the knee; the floor is a cheap guard. Notes: "Gather
//     resolution". ---
#define GATHER_TEXELS_PER_KERNEL  2.0
#define GATHER_MIN_SCALE          0.0625

// --- The gather's ceiling. CPU only. Binds only on a rect whose perimeter is
//     under ~450 px, which would otherwise gather near full resolution into tens
//     of MB. Notes: "Gather ceiling". ---
#define GATHER_MAX_SCALE          0.5

// --- Stand-in distance for a cutoff glowSide already subsumes: neon.frag hands
//     it to the band distance on the culled side, so it no-ops there exactly as
//     a disabled cutoff does. Matches the C++ CUTOFF_DISABLED_SIZE. ---
#define CUTOFF_NEUTRALISED        1.0e6

// --- Glow reach (quad sizing): the quad is
//         rect + glowRadius * RADIUS_FACTOR * (1 + bloomStrength * intensity)
//     NeonInputs::SetupGeometry and the shaders (which place the bloom pedestal
//     from it) both compute it: keep the two in step. Notes: "Glow reach". ---
#define GLOW_REACH_RADIUS_FACTOR  48.0

// --- Where the quad-edge fade begins, as a FRACTION of the quad margin (which
//     follows glowRadius), so the bloom's tail never clips as a hard rectangle.
//     Both shaders floor its start at an outside cutoff inside the quad
//     (neon.frag's fadeStart). Notes: "Quad fade". ---
#define QUAD_FADE_START_FRAC      0.8

// --- Where each piece's bloom starts fading out, as a FRACTION of `reach`
//     (V23): bloom *= 1 - smoothstep(FRAC * reach, reach, a) of its own distance,
//     both sides, so the glow does not stop on a crease. 0.5 is about the latest
//     start that does not steepen the tail. A factor of position alone and at
//     most 1, which GetGlowInnerReach, the coverage ratios and the field rely
//     on. Notes: "Bloom end fade". ---
#define BLOOM_FADE_START_FRAC     0.5

// --- Filament reach for the quad, in sigmas. Solving
//     core * FILAMENT_GAIN < FILAMENT_CUTOFF:
//         reach = sigma * log2(FILAMENT_GAIN / FILAMENT_CUTOFF) ^ (1/N)
//     clamped to [MIN_SIGMAS, MAX_SIGMAS]; the shaders pedestal-subtract the core
//     at exactly this reach. Keep it in step across NeonInputs::SetupGeometry and
//     both fragment shaders. Notes: "Filament reach". ---
#define FILAMENT_CUTOFF           0.002
#define FILAMENT_REACH_MIN_SIGMAS 2.0
#define FILAMENT_REACH_MAX_SIGMAS 64.0
// --- Cap on the exponent 1 / N of the two pows above (V40): at the slider's
//     floor 1 / N is 500 and the pow overflows float. Capping at 8 changes no
//     result. Keep it in step across neon-shade.glsl and GetFilamentExtent.
//     Notes: "Filament exponent cap". ---
#define FILAMENT_EXP_MAX          8.0

#endif // _EDGE_LIGHTING_NEON_TUNING_H_
