# Tuning notes

Why each shared tuning constant has its value: the derivations, the sweeps
and the measurements behind the four tuning headers. Each header keeps, at
its constant, what the constant means, its units and what has to change
with it, and names the section here in a `Notes:` line.

Moved verbatim out of the headers on 2026-12-24, the way
[neon-frag-notes.md](neon-frag-notes.md) was moved out of `neon.frag`: each
section below is the comment as it stood in the header, so it keeps that
comment's wording, including names from before later refactors (`neon-renderer.cpp`
for functions now in `NeonInputs` or `neon-geometry-*.h`, for example) and
measurements dated where they were taken. The header is the source of truth
for the values; this is the record of why.

Change a constant and its note here together: add what was measured, and
leave what it replaced in place rather than rewriting it.

## Neon

From [`neon-tuning.h`](../../lib/include/renderer/neon/neon-tuning.h).

### The file and its conventions

```text
Shared neon tuning constants - single source of truth.

Consumed by BOTH:
- the neon shaders (neon.frag, neon-emission.frag), which
#include this file (lib/shaders/generate-shaders.cmake pastes it in at
build time), and
- the C++ renderer (neon-renderer.cpp), which #includes it for the
glow-reach quad-sizing factors.

The px constants below are written in FULL-RESOLUTION pixels. Where the
renderer draws at a reduced NeonConfig::resolutionScale, the shader converts
each one with uResolutionScale at the point of use; the notes on the
individual constants say which need it and which do not.

Why macros and not const/constexpr: GLSL ES 3.00 has no constexpr and
rejects the 'f' float-literal suffix, so a `const float X = 0.9f;` cannot
be written once and stay valid in both languages. Plain #define is the only
form that compiles identically as GLSL and as C++ from a single file.
(For C++-only constants, prefer constexpr - macros are used here strictly
because these values must also live inside the shaders.)

ASCII only: keep this file free of non-ASCII so every GLSL compiler accepts
the included text.
```

### Filament floors

```text
Filament (the sharp bright line)

FILAMENT_MIN_HALF_WIDTH is a STATED-width floor: it is what makes
lineWidth 0 mean "no line" rather than a single bright dot, and it is
paired with lineGate, which fades the filament in over the same span. It
describes the width the caller asked for, so it is a FULL-RES px constant
and the shader converts it with uResolutionScale like every other one.

The SAMPLING floor is the pair below, and the distinction from the
stated floor is the whole point of having two of them. Below
resolutionScale 1.0 the gather rasterises into a reduced buffer and
neon-blit.frag bilinearly upsamples it, so a filament the buffer cannot
sample is not reconstructed - it is resampled, and what comes out
depends on where the rect edge happens to fall between buffer texel
centres. That is a property of the BUFFER, so these are in BUFFER px and
are NOT converted with uResolutionScale.

Getting that backwards is what made a 1 px line at scale 0.5 disagree
with the same line at 1.0. sigma was floored only by the converted
stated constant, which at scale 0.5 is 0.25 buffer px, so the line sat
under the buffer's Nyquist limit and its peak swung with the rect's
sub-pixel position - 217 on a texel centre, 180 half a texel off,
against a 1.0 reference that holds 230-241 at every position.

THE FLOOR IS NOT A FIXED HALF WIDTH. It was one - a flat 0.5 buffer px -
and a fixed half width asks the wrong question. What survives the blit
is not decided by the profile's width at half maximum; it is decided by
how much signal the NEIGHBOURING buffer texel still carries, because
that is what the bilinear filter rebuilds the peak from. So the floor
says exactly that: the profile must still be at
FILAMENT_NYQUIST_MIN_SHARE of its peak, FILAMENT_NYQUIST_SAMPLE_PX out.
Inverting the generalized Gaussian for sigma gives

    sigma >= SAMPLE_PX / pow(log2(1 / MIN_SHARE), 1/N)

which neon.frag and NeonInputs::SetupGeometry both evaluate.

0.0625 and 1.0 are today's behaviour restated, not a retune: at the
DEFAULT falloff (N = 2) the expression is exactly 0.5 buffer px, the
constant it replaces, so nothing at or near the default moves.

The two questions diverge at a SOFT falloff, and that is what the change
is for. sigma does not only set the core - it multiplies reachSigmas, so
it sets the whole tail. At filamentFalloff 0.27 (N = 0.54) reachSigmas
clamps at FILAMENT_REACH_MAX_SIGMAS and the tail is 64 sigmas, so a flat
0.5 floor stretched a 31 px filament to 61 px at scale 0.5 and past
120 px at 0.25 - to buy 5 levels of peak accuracy (max per-phase error
13 -> 8) on a profile 31 px wide that the buffer was sampling perfectly
well. The share form asks for 0.082 buffer px there, below what the
caller already supplies, so it does not engage.

Where it DOES still engage it is doing the work it was added for: at the
default falloff, without any floor, the peak collapses to 153 against a
235 reference, and at filamentFalloff 1.5 to 24. The known cost of the
share form is the band around filamentFalloff 0.4 to 0.5, where it stops
engaging while the unfloored peak error is still 12 to 18 levels;
tightening MIN_SHARE to cover that would stop the default case being
bit-identical, so the crossover sits here deliberately. See
docs/design/corner-crease-and-filament-nyquist.md section 2.8.

The line does read WIDER at a reduced scale wherever the floor engages,
and that part is not a defect to tune away: a line the buffer cannot
sample cannot be reconstructed from it. The floor buys a stable,
correctly-bright line of the narrowest width the buffer can actually
carry. Deliberately NOT paired with an amplitude compensation to
conserve the line's integral - the grade at the end of neon.frag
tonemaps per-fragment INSIDE the buffer and FILAMENT_GAIN puts the core
deep in saturation, so scaling the linear amplitude barely moves the
8-bit value while it does measurably dim the peak (error 15-23/255
against 0-10 without it). See
docs/design/corner-crease-and-filament-nyquist.md section 2.

GATED to scales below 1.0 in both consumers. At scale 1.0 the reduced
buffer is full size and the blit copies it 1:1, so there is nothing to
survive, and the ring always shades at 1.0. The old flat constant was a
no-op at 1.0 by arithmetic
coincidence - it equalled the converted stated floor; this expression
would not be, above N = 2, so the gate is explicit now.
```

### Arc feather cap

```text
Cap on each feather, as a share of the arc's own length.

The feathers above are a fixed pixel span while an arc's length is a
FRACTION of the perimeter, so the same arc config is a different pixel
length on every rect. Below ~(HEAD + TAIL) px the two ramps overlapped
and ate into the arc's peak: an L = 0.02 arc peaked at 1.00 on an
800x600 rect but only 0.21 on a 200x150 one - the last place rect size
still reached brightness. Capping each feather at a share of the arc
length holds the peak at exactly 1.0 for any length at any size; a short
arc gets a proportionally shorter ramp instead of a truncated top.

0.4 leaves a 0.2 * length plateau at full brightness between the two
ramps. Up to 0.5 also holds the peak, but with no plateau the arc reads
as a spike rather than a flat-topped segment. Arcs longer than
(HEAD + TAIL) / 0.4 px never reach the cap, so the normal case is
bit-identical to before.
```

### Halo and bloom: the closed form and the corners

```text
Halo (sharp coloured glow).

The halo and bloom are evaluated ANALYTICALLY from the rounded-box SDF
distance, not summed over the perimeter gather. For a locally straight
emitter of unit density the old sums converge exactly to:

  sum g*sqrt(g) * spacing*kh^2*HALO_NORM  -> HALO_NORM  * 2*kh^2/(ad^2 + kh^2)
  sum 1/(dd+bw^2) * spacing*bw*BLOOM_NORM -> BLOOM_NORM * PI*bw/sqrt(ad^2 + bw^2)

so the NORM factors keep their meaning and their calibration: peak
values at ad = 0 are unchanged (0.86 and 1.005 respectively).

The closed form is what makes the effect geometry-independent. The
gather had to floor its kernel at a multiple of sampleSpacing to stop
128 discrete samples beading into dots, and sampleSpacing is
perimeter / NEON_MAX_LOOP_SAMPLES - so halo width, and via the gate its
brightness, both tracked the rect size, and glowRadius did nothing at
all until it exceeded the floor (~56 px on a 1920x1080 rect, i.e. most
of its usable range). An analytic profile cannot bead at any radius, so
no floor is needed and glowRadius sets the width directly.

Those two limits are of an INFINITE emitter, and evaluating one of them
at ad = the nearest-edge distance is what used to produce the interior
medial-axis creases - the dark wedges running in from each corner, plus
the central spine. A fragment on a corner diagonal has two edges equally
near and was lit by exactly one of them: measured against a fragment with
a single edge at the same distance, the ratio was 1.000 at every distance
tested, where physics says roughly 2.

neon.frag now sums the FINITE-SEGMENT form of the same two integrals over
the four straight edges instead (haloSegment / bloomSegment). Integrating
the same kernels from t1 to t2 along a segment at perpendicular distance
a gives elementary antiderivatives, and as t1 -> -inf, t2 -> +inf each one
reduces to exactly the limit above - so this is a strict generalisation
and the NORM factors keep the calibration they already had. The corner
sweep went from a V kinked at exactly 45 degrees (21 levels deep at
r = 160) to a smooth basin of 12, which is genuine falloff rather than a
crease. Cost is ~1.06-1.10x of the neon frame; the gather loop is still
the overwhelming majority of it.

The CREASE is what the four-segment form was adopted for. It is not the
largest thing it moves. The old expressions were functions of ad and of
nothing else, so the old profile was SYMMETRIC about the line - a
fragment 120 px inside the edge and one 120 px outside were lit
identically, by construction. Outside, the emitter recedes; inside, it
wraps around you. The segment sum knows the difference, so the exterior
now falls off slightly faster (mid-edge peak itself moves by 2/255) and
the INTERIOR stops falling off past roughly one rect-half and settles on
a floor. On the 1000x500 / glowRadius 60 probe the centre goes 162 ->
186 and the interior mean 174.5 -> 188.8; at glowRadius 30 on 800x400 it
is 81 -> 113. The glow reads as bigger, and the part that grew is the
interior - the exterior mean goes slightly DOWN.

Intended, and not tunable back out: a real rectangular tube does light
its own interior, and HALO_GAIN cannot be lowered to undo it without
dimming the line with it. The knobs for a perimeter-hugging glow are the
ones that always meant that - insideCutoff, and glowSide OUTSIDE.

THE CORNERS ARE A FIFTH THROUGH EIGHTH SEGMENT, not an extension of the
four. The straights are trimmed to their TANGENT POINTS, and each quarter
arc contributes one more segment: the arc DEVELOPED onto its own tangent
at whichever arc point is nearest the fragment, carrying the arc's full
length and split about that point, so it abuts the straights exactly in
arclength and the emitter is continuous. See neon.frag's
arcTangentSegment.

DEVELOPED AT RATE sqrt(rho * min(rho, r)), NOT AT RATE r, with the
measure put back by scaling the segment by r/rate - `rho` being the
fragment's distance from the arc centre. Laying an arc out one unit of
tangent per unit of arc is only right for a fragment ON it; the exact
distance to the point dphi away is a^2 + (2*sqrt(rho*r)*sin(dphi/2))^2,
whose slope at the foot is sqrt(rho*r). Rate r cost two things:

  - at the CENTRE OF CURVATURE the whole arc ran off to one side of the
    foot, and both kernels peak at t = 0, so it under-counted - to 54%
    of the true value on a circle, where all four centres coincide at
    the middle of the shape;
  - and it CREASED, because the arc's endpoints slide at the tangent
    rate on one side of the clamp and at rate 1 on the other, which
    agree only where the rate is length(w). Every other point of the two
    lines through an arc centre carried a C1 kink: an L-shaped seam per
    corner, and on a circle an unmistakable dark cross. See
    docs/records/review-findings.md V12.

rho == r gives rate r and weight 1, so a fragment on the tube is
bit-identical to the rate-r form and this calibration is untouched. The
whole emitter's worst error against a numerically integrated perimeter
falls on every geometry tested (16.5 -> 9.8% on a 600x400 r=40,
37.3 -> 26.3% on a circle).

The straights used to run to the SHARP corner instead, on the grounds
that over-extending them past the tangent point stood in for the arc that
has no elementary closed form. It does not stand in for it. The
over-extension is a phantom emitter a few px from a fragment that is tens
of px from the real tube: on an 800x400 rect at cornerRadius 40, a point
20 px outside the arc on the diagonal sits 2.4 px from EACH of the two
phantoms, and rendered 98 -> 146 across the commit that introduced them.
Against a numerically integrated rounded-rect perimeter it was 40 levels
too dark ON the tube and 50 too bright just outside it, which is what
made a rounded corner read square at a narrow glowRadius.

The developed arc costs one extra segment per corner - one atan and a
length on top - and takes the worst error over a quadrant from 76 to 6
levels at glowRadius 5, 112 to 6 at cornerRadius 120, 130 to 8 at 200.
A full circle (cornerRadius == halfMin) is still the residual case,
since its perimeter is four developed arcs and no straights at all.

Gated on uCornerRadius > 0, which is a UNIFORM - safe branching, and the
reason a sharp rect pays nothing and stays bit-identical (nine scenes
cmp-equal, not argued, and still cmp-equal after the rate fix above).
Rounded costs 1.19x of the neon pass against no arcs at all, and the rate
fix adds 1.03x on top - but the sharp path pays 1.026x of THAT for code
it never runs, because what decides this block is REGISTER PRESSURE, not
structure: with a per-arc bloom pedestal it was heavy enough to cost the
sharp path 1.14x. Re-time a cornerRadius 0 scene as well as a rounded one
after touching this. See docs/design/corner-crease-and-filament-nyquist.md
sections 1.7 to 1.9, and docs/records/review-findings.md V4, V10 and V12.
```

### Colour kernel

```text
Width of the COLOUR gather kernel, as a FRACTION OF THE PERIMETER.

The perimeter colour blend is the one part of the shader that is still a
discrete sum over the loop samples, and it is the only place a length has
to be expressed this way rather than in pixels. The reason is that the
signal it filters - the gradient LUT - is itself parameterised by
perimeter fraction: sample i contributes LUT(i / NEON_MAX_LOOP_SAMPLES).
A kernel measured in pixels therefore covers a DIFFERENT span of the
gradient on every geometry, and the same colour stops render washed out
on a small rect and crisp on a large one. Measured on the stock 4-stop
ring, the colour sampled exactly on the red stop ran (0.95, 0.33, 0.06)
at 200x150 against (0.96, 0.04, 0.00) at 2800x2200 - roughly 8x the hue
bleed from geometry alone. Scaling the kernel with the perimeter is what
makes the gradient read identically at any size.

Two further properties fall out of the same choice:

  - A constant anti-bead margin. The kernel has to stay >= about one
    sample spacing, or it collapses between samples and the blend beads
    into dots. Spacing is perimeter / NEON_MAX_LOOP_SAMPLES, so a
    perimeter fraction pins the ratio at
    COLOR_BLEND_PERIM_FRAC * NEON_MAX_LOOP_SAMPLES = 1.13 spacings on
    every geometry, where the previous fixed 24 px span met the bound
    only up to a ~3000 px perimeter and was down to 0.31 spacings by
    9900 px. (No beading was actually measurable there - a DFT of the
    hue around the perimeter put the 128-cycle component at the noise
    floor - because the gradient varies slowly over one spacing on a
    rect that large. The margin is a guarantee for dense colour stops,
    not a fix for an observed artifact.)

  - Sample-count independence. The kernel comes from the
    NEON_MAX_LOOP_SAMPLES-based fraction rather than from the runtime
    sample count, so the numSamples knob does not move the colour
    blend. (An earlier sampleSpacing-derived floor divided by the live
    count and landed 2x wider at reduced counts.)

Deliberately NOT coupled to glowRadius. The gather produces colour only -
the halo and bloom have been closed-form since they stopped riding on it -
so a wide glow has no reason to desaturate the gradient, and the old
max(glowRadius, floor) reintroduced exactly the pixel-space dependence
this constant exists to remove.

0.0088 puts the kernel at 24.0 px on the stock 800x600 / radius 40
geometry, matching the previous fixed span, so default-sized output is
unchanged.

NOTE: unit-free, unlike the px constants around it. The shader
multiplies it by a perimeter that is already in scaled px, so it needs
no uResolutionScale correction - applying one would double-apply.
```

### Emission on/off ramp

```text
Emission on/off ramp. glowRadius = 0 must read as "filament only", but
an analytic profile at radius 0 is a sub-pixel spike of full height
rather than nothing, so the halo and bloom fade in over
glowRadius = [0, this]. A FIXED pixel width: gating against the
sampleSpacing-derived floor instead would re-couple brightness to the
rect size, which is the whole thing this design removes.

NOTE: full-res pixel span, compared against a uGlowRadius that arrives
already scaled, so the shader multiplies this by uResolutionScale at
the point of use. Identity at scale 1.0.
```

### Arc frame guard

```text
Degenerate guard for the corner arc's tangent frame (neon.frag,
arcTangentSegment). The frame is built by normalising the fragment's
offset from the arc centre, clamped into the quarter the arc occupies;
that offset is the zero vector only for a fragment sitting exactly on an
arc centre, where the direction is undefined and atan(0, 0) is undefined
with it. Below this the frame falls back to the nearer of the two tangent
points, which is the correct clamp for the whole region the guard covers.

It floors `rho` in the same function, for the same fragment: the
development rate divides into the segment's weight, so an exactly-zero
rho would be a division by zero. The floored value is nowhere near a
pixel and the limit it lands on is the exact answer anyway, so this only
keeps a NaN out.

Unit-free: compared against a length in the shader's own px space, and
small enough that nothing but the exact degeneracy reaches it.
```

### Coverage table size

```text
Glow coverage table (neon-glow-cover.frag, V20 and V21): for each piece
of the emitter and each fragment position round it, the arcs' and the
segments' coverage of that piece as the halo and the bloom see it. Laid
out in neon-pieces.glsl: four bands of ROWS rows, each holding one
straight at its left and one corner at its right. A band's columns are
shared between the two in proportion to their lengths (uGlowCoverSplit,
NeonRenderer::GetGlowCoverSplit), so a circle's corners get the columns
its straights do not need and a long rect's straights get its corners':
the straight has OVERHANG columns past each end, the corner
CORNER_OVERHANG on each side of its arc and a guard texel at each end of
its block, and the columns left over (the layout's `shared`) are split
between the two interiors, each keeping at least MIN_INTERIOR. ROWS 32 is half of them
within one halo width of a straight, and 16 inside and 16 outside a
corner's arc. 1024 x 128 RGBA16F is 1.0 MB - half V20's single table per
perimeter. Sizing it, against an exact per-piece reference (V21 in
docs/records/review-findings.md): 48 rows (1.5 MB) read at most 2 levels off where
32 reads 3 on a few pixels of a segment scene, for 1.3x the bake's cost
under animation; 768 columns read 6 levels off a 1 px halo on a 4K-sized
rect.

The WIDTH is not a constant: the table's layout is a parameter
(NeonRenderer's GlowCoverLayout, the shaders' uGlowCoverLayout), between
MIN_WIDTH and MAX_WIDTH in steps of WIDTH_STEP. ROWS and HEIGHT are.
```

### Coverage table width

```text
The glow coverage table's width (NeonRenderer's GetGlowCoverWidth):
enough interior columns that the longest band - its straight plus its
quarter arc, L full-res px - gets one every S px, S growing with the
halo width kh (max(glowRadius, EMISSION_MIN_WIDTH), px):

    S    = clamp(PX_PER_COLUMN_PER_KH * kh, MIN_PX_PER_COLUMN, MAX_PX_PER_COLUMN)
    need = 2 + 2 OVERHANG + 2 CORNER_OVERHANG + ceil(L / S)
    W    = clamp(need rounded up to WIDTH_STEP, MIN_WIDTH, MAX_WIDTH)

In full-res px because the edge ring reads the table at full
resolution; lengths enter the layout only as ratios, so every scale
shares one table.

Calibrated 2026-10-09 on an AMD Radeon Pro 5300M against the 1024-wide
table (docs/design/neon-glow-cover-resolution-plan.md step 2): 250 configs -
rects 200 x 120 to 3600 x 2000, glowRadius 1 / 2 / 5 / 10 / 20,
cornerRadius 0 / 40 / a circle, both windings, three partial arcs with
and without colour stops and with two segments, at scales 1.0 / 0.5 /
0.25 - each at every width from 256 to 960, the frame after a light
change, against the same frame at 1024. The widest spacing that still
met the plan's criterion (max 2 levels, 99.9% of lit pixels within 1)
on every config was ~2.2 px per column at kh 1, 2.5 at 2, 4.6 at 5, 6.8
at 10 and 10 at 20. These constants sit under that envelope - 12% at
kh 5, 27% or more elsewhere - and at the widths they give, every config
read at most 2 levels with at least 99.988% of lit pixels within 1.
Spacing 20% wider failed at kh 5 (4 levels on a 200 px circle). A
narrow glow on a large rect still gets MAX_WIDTH: at kh 1-2 a
3600 x 2000 rect needed all 1024 columns.
```

### Segment table width

```text
The segment table (NeonRenderer's GetGlowCoverSegmentWidth,
neon-glow-cover-fill.frag): the segments' two channels of the glow
coverage table, baked at a width of their own and copied in. A bell's
standard deviation is 0.3536 x its length x the perimeter - ~100 px for
a length-0.05 segment on a 1840 x 1000 rect, against an arc's 14 px
feather - so it needs far fewer columns than the arcs:

    sigma = 0.3536 x the shortest lit segment's length x perimeter   (full-res px)
    need  = 2 + 2 SEG_OVERHANG + 2 SEG_CORNER_OVERHANG + ceil(L / (sigma / SEG_COLUMNS_PER_SIGMA))
    W     = clamp(need rounded up to WIDTH_STEP, SEG_MIN_WIDTH, the main table's width)

with L the longest band, as for the main table. Where W would be at
least SEG_DIRECT_SHARE of the main table's width (very short segments)
the separate table saves nothing, and the segments are baked into the
main table directly, as before it existed.

Calibrated 2026-10-09 on an AMD Radeon Pro 5300M against the segments
baked into the main table directly (plan step 3): 135 configs - rects
200 x 120 to 3600 x 2000, glowRadius 2 / 5 / 10, cornerRadius 0 / 40 /
a circle, scales 1.0 / 0.5 / 0.25, segments of length 0.01-0.2 with
boosts 0.5-2, overlapping, abutting, over the corners, travelling, and
under a partial arc - the frame after a light change, the segment table
forced on. With overhangs 16 / 8, every COLUMNS_PER_SIGMA from 3 to 8
read at most 2 levels with 99.9992% of lit pixels within 1; 2 read 3
levels on a thin glow at 3840 x 2160. 4 is one step of margin. Overhangs
8 / 4 held at every value tried (99.988%), 32 / 16 read at most 1 level
from 4 up but do not fit SEG_MIN_WIDTH.
```

### Bell reach

```text
How far the glow coverage bake integrates a segment's bell either side
of its centre, in units of 1 / invSigma (the bell is exp(-(d invSigma)^2),
so 3 is 4.24 standard deviations, where it has fallen to 1.2e-4 of its
peak). The bake (neon-glow-cover.frag, segmentsOnPiece) cuts the bell
here and NeonRenderer's GetGlowCoverDirtySegmentPieces mirrors it to
find the pieces a moved segment reaches: change one and the other
follows, or a piece the bell reaches is not re-baked. It was 5 / sqrt(2)
(5 sigma); at 3 a moved segment dirties fewer pieces, which took the
segment table's bake on a band of 8 segments from 0.75 to 0.58 (timer
units, AMD Radeon Pro 5300M), at most 1 level, on up to 1.6% of a
frame's lit pixels (0.15% on average over the cover set; I61 in
docs/records/review-findings.md). An 8-node rule on top halved it again but
read 3 levels off a long, bright segment, and was not taken.
```

### Blit guard bands

```text
One-sided cut guard band, in BUFFER pixels. Scaled path only.

One of the two constants in this file stated in buffer px rather than
full-res px (BLIT_CUTOFF_GUARD_PX below is the other): it describes the
BUFFER's own sampling, so it must NOT be converted with uResolutionScale.

For pass 1b the one-sided cut is not applied by neon.frag at all -
neon-blit.frag applies it at DESTINATION resolution, where a pixel is a
pixel and the edge can land exactly where the full-resolution shading
puts it. What neon.frag still does is cull the dark side, and the bound
it culls at cannot be the cut itself: the blit reconstructs each
destination pixel from the 2x2 buffer texels around it, so a texel
killed at the cut leaves the first LIT destination pixel rebuilt partly
from black. Measured at scale 0.5, glowSide OUTSIDE: the first lit pixel
came back at 178 against the 239 full resolution puts there, a dark seam
hugging the inside of the glow's own edge.

So the cull runs this far PAST the cut, and the guard band's emission is
what the blit's filter reconstructs the boundary from. One buffer texel
is the filter's reach; 2.0 covers that with room for the diagonal, where
fwidth of an SDF is sqrt(2) rather than 1, and for the half-texel of
phase between the cut and the nearest texel centre.

The band costs a two-texel strip along the perimeter - nothing beside
the half-plane the cull still removes - and none of it is visible: the
blit's mask is zero everywhere past the cut, including at the hard step
where this bound finally discards.

NOT used by the edge ring, which owns its own cut (uBlitOwnsCut 0). See
neon.frag's sideCull and the post-grade cut block.
```

### Blit guard bands: the cutoffs

```text
Cutoff guard band, in BUFFER pixels. Pass 1b only.

BLIT_SIDE_GUARD_PX's argument, applied to the inside/outside cutoffs.
For pass 1b neon-blit.frag applies the cutoff masks at
DESTINATION resolution, and neon.frag only culls - this far past the end
of each ramp, so the blit's bilinear filter rebuilds every boundary from
lit texels rather than from black. Same value as the side guard, for the
same reasons: one buffer texel of filter reach, plus room for the
diagonal and for the phase between the boundary and the nearest texel
centre.

It replaces CUTOFF_SOFT_FLOOR_PX, a feather in buffer px that let a mask
drawn INTO the buffer place its boundary sub-texel. That was the best the
buffer could do, and it still softened the boundary across a buffer
texel and snapped it toward the buffer grid: on the bounded_band scene of
docs/pages/neon-resolution-scale-comparison.html it read p99 41/255 against the
1.0 render at scale 0.5, and 69 at 0.25, and the band spread past its
own cutoffs as the scale fell (50,703 lit px at 0.5 and 53,568 at 0.25,
against 47,012 at 1.0). Drawn by the blit instead it reads p99 4 at 0.5
and 12 at 0.25, with 47,012 lit px at every scale; what is left is the
reduced-resolution glow inside the band, not its edges. See
docs/design/neon-resolution-scale-plan.md, step 2.

NOT used by the edge ring, whose masks and culls are its own. See
neon.frag's cutGuard and NeonInputs::SetupGeometry's cutGuardPx.
```

### Edge ring width

```text
Edge ring width. CPU only.

At every scale, NeonRenderer redraws a ring around the rect
edge at FULL resolution (neon.frag's ring program),
reading only the gather's result from the gather buffer. The ring reaches R
full-res px either side of the edge (GetRingWidth in neon-renderer.cpp):

    R = max(reach(1.0), reach(scale)) + RING_GUARD_TEXELS / scale

where reach(s) is the filament's reach as neon.frag computes it at scale
s, in full-res px. BOTH, because inside R the reduced pass's filament -
floored to what its buffer can sample, so wider than the real one
whenever the line is thin - is replaced by the real one, and R has to
clear whichever reaches further. Uncapped: the reach is where a filament
has fallen to FILAMENT_CUTOFF of its gain, about 2/255 after the grade,
which is exactly how far its error can show. RING_GUARD_TEXELS adds the
reduced buffer's bilinear footprint past that.

Calibrated over lineWidth {1, 2, 4, 8, 16} x filamentFalloff
{0.5, 1, 2, 4} x glowRadius {0, 2, 5, 20}, each config rendered at
scales 0.75, 0.5 and 0.25 and compared against its own 1.0 render
(docs/design/neon-resolution-scale-plan.md, step 5). Worst error over all 80:

  RING_GUARD_TEXELS    scale 0.75    scale 0.5    scale 0.25
         0.5               3            12            3
         1.0               4             2            2
         2.0               2             2            2

1.0 is the smallest that holds 2/255 at 0.5 and 0.25, the targets. 2.0
also brings 0.75 within 2 (its worst at 1.0 is a 1 px flat-top line
with no glow) for a ring one buffer texel wider each side.

The two things that made the first version of this ring fail that sweep,
both now handled: R used to cover only the full-res filament (fixed by
taking the reduced pass's too, above), and at a small glowRadius pass 1's
quad stopped short of R, so the ring read gather texels nothing wrote
(fixed by covering the ring with the quad; since the gather was split
out, the gather pass's own quad, built in NeonInputs::SetupRingGeometry, covers
it).
```

### Gather resolution

```text
Gather resolution. CPU only.

At every resolutionScale the gather - ~95% of neon.frag's cost when it
ran inline - runs in a pass of its own (neon-gather.frag) at its own
scale, and pass 1 and the
edge ring shade from its result. Its scale is (GetGatherScale in
neon-renderer.cpp)

    clamp(GATHER_TEXELS_PER_KERNEL / kc, GATHER_MIN_SCALE,
          min(resolutionScale, GATHER_MAX_SCALE))

with kc the colour kernel's width in full-res px, perimeter *
COLOR_BLEND_PERIM_FRAC: the gather's outputs are Lorentzian-weighted
means whose kernel is never narrower than kc, so this many texels per kc
carries them through a bilinear read.

Calibrated on Mesa llvmpipe with an RGBA16F gather buffer (worst error
against 1.0 over `probe scenes`, and the default scene's frame time):

  GATHER_TEXELS_PER_KERNEL   worst error   default 0.5   default 0.25
           1.0                   4              -              -
           1.5                   2           10.5 ms        8.0 ms
           2.0                  1-2          10.8 ms        7.3 ms
           4.0                   -           14-17 ms      11-12 ms
    (gather at resolutionScale)  1-2          37.5 ms       12.3 ms

2.0 is the knee: 1.5 saves nothing measurable (the gather is no longer
the pass that costs) and 4.0 costs half as much again for no visible
gain. With an RGBA8 gather buffer - the fallback - 2.0 reads 3/255.
GATHER_MIN_SCALE barely matters - full-viewport rects
at 720p and 1080p read 1-2 at a floor of 0 and 0.0625 alike - and is
kept as a cheap guard: the gather buffer is clipped to the viewport, so
at the floor it is at most 128 x 80 texels at 1080p. See
docs/design/neon-resolution-scale-plan.md section 13.
```

### Gather ceiling

```text
The gather's ceiling. CPU only.

GetGatherScale never gathers finer than this, at any resolutionScale.
It binds only on a rect whose perimeter is under ~450 px (kc under 4
px), which would otherwise gather near full resolution: its gather
buffer - RGBA16F over the glow quad's box, two attachments with
segments - ran to 16 / 33 MB at 1080p for a 40 x 24 rect whose glow
fills the frame. At 0.5 that is a quarter, the same as the scaled path
at 0.5 always gathered at, and the check suite's smallest rect (perimeter
478 px) is not touched.

It replaces the split gate at 1.0 (FULL_RES_SPLIT_GATHER_MAX_SCALE /
FULL_RES_SPLIT_MIN_AREA_PX, removed - docs/design/neon-shader-cleanup-plan.md
step 3), which ran the gather INLINE in neon.frag where splitting it
out did not pay: on an AMD Radeon Pro 5300M, where the first offscreen
pass of a frame costs ~0.15 ms, for a still cutoff band under ~140k px
of quad and for a gather near full resolution. Since unchanged frames
stopped re-running the gather (I40) the still case no longer leaves
the caller's framebuffer at all; an Apple M2 Pro measured the split
1.1-4.75x faster at every size and mode, and the AMD, re-measured with
every rect split against its own gate, 0.98-1.02x in every animated
mode with one loss - a cutoff band under an intensity pulse, 0.84x.
So every scale splits, and the inline loop went with the gate.
```

### Neutralised cutoff

```text
Stand-in distance for a cutoff that glowSide has already subsumed.

neon.frag hands this to the band distance on the side the one-sided cut
culls, so the discard and the mask there no-op through the arithmetic
exactly as a DISABLED cutoff does - same mechanism, same sentinel shape,
no extra branch downstream.

Matches CUTOFF_DISABLED_SIZE in neon-renderer.cpp, which is what a
disabled cutoff actually arrives as. It is a distance in the shader's own
px space and only has to be far enough that no realistic geometry reaches
it; see the note on that constant for the same reasoning.
```

### Glow reach

```text
Glow reach (quad sizing). The draw quad is sized to
rect + glowRadius * RADIUS_FACTOR * (1 + bloomStrength * intensity).

Named for the reach, not for an early-out: the per-fragment
`ad > earlyOut -> discard` this constant was originally calibrated for
no longer exists. Geometry culls the far region instead, which is
tiler-friendly, so what the factor sets is how far the glow is allowed to
reach before the quad stops covering it. The locals it feeds already say
so - `glowReach` in NeonInputs::SetupGeometry, `reach` in both shaders.

glowRadius only: the companion sampleSpacing * SPACING_FACTOR term is
gone. sampleSpacing is perimeter / NEON_MAX_LOOP_SAMPLES, so it won on
any reasonably large rect at default glowRadius and made both the
distance the bloom got truncated at and the brightness it still had
there track the rect size. The bloom's reach is a function of glowRadius
alone, so that is all that sizes the quad.

Used by the renderers' NeonInputs::SetupGeometry AND by the shaders, which recompute
the same expression to place the bloom pedestal that lets this margin
stay tight without the truncation showing. Keep the two in step.
```

### Quad fade

```text
Where the shaders' quad-edge fade begins, as a FRACTION of the quad
margin. The emission ramps to zero over [FRAC * margin, margin], so the
bloom's 1/D tail - still ~10% of peak out at the quad edge - never clips
as a hard rectangle.

A fraction, not a pixel span, because the margin is proportional to
glowRadius (see GLOW_REACH_RADIUS_FACTOR) and so is the bloom profile it
hides. A fraction keeps the ramp at a constant proportion of the bloom's
reach, so the fade reads the same at every glow radius; a fixed px ramp
would vanish on a wide glow and dominate a narrow one. At the stock
glowRadius 5 / bloom 0.3 / intensity 1 the margin is 312 px, giving a
62 px ramp.

Nothing derives 0.8 - anything leaving a ramp wide enough to hide the
clip behaves the same. What it DOES assume is that the margin was set by
the glow, where 20% of it is a long distance. When outsideCutoff clamps
the margin instead (to where its fade ends, size + softness, plus 1),
20% of ~13 px is 2.6 px and
the ramp lands INSIDE the cutoff band, dimming the band's outer edge
ahead of the cutoff mask - and only on the exterior, since the fade keys
on positive d. Both shaders therefore floor the ramp's start at the
cutoff boundary whenever that boundary falls inside the quad; see the
fadeStart block in neon.frag.

Since V23 the bloom no longer relies on this fade to end smoothly - each
piece fades by its own distance from BLOOM_FADE_START_FRAC, below, which
has it under a level well before this ramp starts.
```

### Bloom end fade

```text
Where each piece's bloom starts fading out, as a FRACTION of `reach`
(neon.frag's bloom end fade, V23).

The pedestal takes the bloom's 1/a tail to exactly 0 at `reach`, but
with its slope still on, so the glow stopped on a crease: inside a large
rect, a hard-edged dark rectangle `reach` in. The quad-edge fade above
hid it outside, but over [0.8, 1.0] of the margin, where the tail is
still ~5 levels up, and a fade that late STEEPENS the tail before it
flattens it - a shoulder, then flat, which reads as an edge too. So
each piece's bloom is multiplied by 1 - smoothstep(FRAC * reach, reach,
a) of its own distance, on both sides.

0.5 is about the latest start that does not steepen it: the steepest
slope inside the fade over the slope where it starts, on the
infinite-line bloom at glowRadius 5, bloomStrength 0.52, intensity 0.8,
is 1.40 at 0.8, 1.14 at 0.6, 1.035 at 0.5 and 1.00 from 0.4 down. (It
is also where c * (reach - a)^2 meets the pedestalled 1/a tail in value
and slope.) An earlier start costs more of the tail; at 0.5 the glow
reads up to 6 levels dimmer in the outer half of its reach.
```

### Filament reach

```text
Filament reach for the same quad sizing, expressed in sigmas.

glowRadius = 0 means "filament only" - the halo and bloom are gated off
by GLOW_GATE_FADE_PX - but the filament itself is still there, sized by
lineWidth, so the quad has to cover it or the exterior gets clipped.

The reach is NOT a constant, because the profile is
exp2(-(ad/sigma)^N) with N = 2 * filamentFalloff and the slider runs
down to falloff 0. Solving core * FILAMENT_GAIN < FILAMENT_CUTOFF gives

    reach = sigma * log2(FILAMENT_GAIN / FILAMENT_CUTOFF) ^ (1/N)

which is 1.9 sigmas at falloff 2.0, 3.5 at 1.0, 12.6 at 0.5, 67.8 at 0.3
and 558 at 0.2 - it diverges as falloff -> 0. A fixed 12 (calibrated for
falloff 0.5) left the low end badly under-sized: the interior is
unbounded because the quad always covers it, so a soft filament flooded
inward while the exterior was chopped at 12 sigmas. That asymmetry is
the "no outer glow at glowRadius 0" report.

MAX_SIGMAS bounds the fill cost where the formula diverges; the shaders
pedestal-subtract the core at exactly this reach, so hitting the cap
shortens the glow symmetrically on BOTH sides instead of showing a cliff
on the outside. MIN_SIGMAS keeps a little room at very high falloff.
Keep the expression in step across neon-tuning.h, NeonInputs::SetupGeometry
and both fragment shaders.
```

### Filament exponent cap

```text
The cap on the exponent 1 / N of the two pows below (V40). N = 2 *
filamentFalloff reaches 0.002 at the slider's floor, so 1 / N is 500 and
pow(log2(GAIN / CUTOFF), 500) is about 1e549: past float, which GLSL
leaves undefined (a GPU may return NaN, and clamp() passes a NaN on).
Capping the exponent at 8 changes no result:
  reach:   log2(GAIN / CUTOFF) = log2(6000) = 12.55, and 12.55 ^ 8 =
           6.2e8, far above FILAMENT_REACH_MAX_SIGMAS, so every
           exponent past 8 clamped to that maximum already.
  nyquist: log2(1 / FILAMENT_NYQUIST_MIN_SHARE) = 4, and 4 ^ 8 = 65536
           makes the floor FILAMENT_NYQUIST_SAMPLE_PX / 65536 = 1.5e-5
           buffer px, under sigma's own 1e-3 floor, so sigma is the
           same with the cap and without it.
pow(reachSigmas, N) stays finite without a cap: reachSigmas is in
[2, 64], and it equals 12.55 ^ (1 / N) whenever it is not clamped, so
the product is 12.55; clamped at 64 N is under 0.61 (64 ^ 0.61 = 12.6),
and clamped at 2 N is at most 64 (falloff 32), where 2 ^ 64 is finite
in float. Keep the cap in step across neon-shade.glsl and
GetFilamentExtent.
```


### Neon geometry

The measurements and the reasons that stood in the comments of the
`neon-geometry*.h` and `neon-glow-cover-layout.h` headers, moved here verbatim
on 2026-12-25. The headers keep the rule.

`GetRegionLayout` (`REGION_ORIGIN_SNAP`):

```text
A reduced buffer sized to the glow window @p window of a grid of
@p grid texels (the instances' own buffers once several rects draw,
plan section 5): the window with its corner snapped DOWN to a
multiple of REGION_ORIGIN_SNAP and its far side snapped UP to one
(or the grid's edge, so a window reaching the viewport's edge ends
where the viewport-wide buffer does and a bilinear read clamps to
the same texel). Why snap: the buffer is drawn through the grid's
own projection with the viewport shifted by minus the origin, which
keeps every vertex and texel centre where it is in a grid-sized
buffer - but the GPU's varying interpolation is not shift
invariant in the last float bits, and a shift that is not a multiple
of its tile size moved a few texels by one 8-bit level (373 pixels
in 1728 frames at 1 texel granularity, 7 at 32). The cost is under
REGION_ORIGIN_SNAP texels of margin on each side, clamped to the
grid.
```

`GetBufferRegion`, why the gather's region is never cut at the viewport:

```text

NEVER capped at the viewport: ending the buffer AT the viewport's
edge, as the reduced buffer does, leaves a reader's bilinear
footprint clamping to the last texel - harmless at the reduced
buffer's pitch, but a gather texel is 1 / gatherScale px (11 px for
an 800 x 500 rect), and a rect running off the bottom of the frame
read 5/255 off 1.0 along the last rows from holding one gather value
across them.

The texel grid stays where a viewport-sized buffer would put it -
texel centres (i + 0.5) / @p scale from the viewport's corner - so a
reader still lands on the same texel centres. The texel COUNT comes
from the unsnapped box plus one, which covers the box whatever its
offset from that grid, so a rect that moves without reaching the
viewport's edge keeps the same buffer. Rounding it up to
REGION_ALLOC_STEP grows the region on its upper side; the texels
past what was asked for are cleared and never read.
```

`GetViewportRegion`, why the projection covers the exact extent:

```text
The whole viewport at @p scale, for the rect centred at
@p centerFull: what the reduced buffer covers, as the neon's shared
buffer (SharedBufferId::NEON) - so a reader's uv is its pixel over
the viewport, wherever the rect is. @c floor(viewport * scale)
texels (GetScaledExtent) drawn through an ortho over the EXACT
scaled extent, viewport * scale.

The exact extent is a global stretch, not a rounding detail. Map
the truncated texel count instead and the round trip (draw at
x * scale, blit back over the viewport) scales everything by
viewport * scale / floor(viewport * scale), pushing it outward from
the viewport origin by an amount that grows with distance from it:
measured on a 1234 px viewport at scale 0.7, the outside-cutoff
boundary landed 0.9 px past its stated size. With the exact extent
the buffer just samples at floor(viewport * scale) / viewport rather
```

`GetGlowMargin`, why the margin is a function of the glow alone:

```text
bounds the far region instead of a per-fragment discard
(tiler-friendly). Factors come from the shared neon-tuning.h.

glowRadius ONLY - deliberately not the old
max(glowRadius * RADIUS, sampleSpacing * SPACING). sampleSpacing is
perimeter / NEON_MAX_LOOP_SAMPLES, so the spacing term won on any
reasonably large rect at default glowRadius and made the quad - and
with it the distance the bloom got truncated at, and the brightness
it still had there - track the rect size: the fade began at 250 px on
a 200x150 rect and 1542 px on a 1920x1080 one. The bloom's reach is a
function of glowRadius and nothing else, so that is all that sizes the
quad now. It also caps the worst case: the old spacing term asked for
a ~5800x4900 px quad on a 1920x1080 rect.

The wide bloom (1/D tail) stays visible further out as bloomStrength /
intensity rise, so grow the quad with them. The shader reproduces this
exact expression to place its bloom pedestal, which is what lets the
margin stay this tight without the truncation showing - keep the two
in step.
```

`FillsWholeViewport`, why the test is not `mode == ALL`:

```text
Does this config's opaque fill cover EVERY pixel at coverage 1?

The question the fill passes actually need answered is not "which
OpaqueMode did the host pick" but "is the coverage uniformly 1",
because that is what decides between a scissored glClear and a
shaded draw. ALL says so by definition. BOTH says so too whenever
NEITHER of the fill's cutoffs is enabled - and since both default to
disabled (@ref NeonRectConfig::opaqueInsideCutoff / opaqueOutsideCutoff),
that is the state a host lands in by simply selecting BOTH. The
glow's own cutoffs play no part: they no longer shape the fill.

Trace it: a disabled cutoff arrives as CUTOFF_DISABLED_SIZE, so in
black-rect.frag dIn = d + 1e6 is hugely positive and dOut = d - 1e6
hugely negative, both smoothsteps saturate, and coverage is exactly
1 at every fragment. @ref NeonInputs::SetupFillGeometry independently
degenerates its ring to a solid +-1e6 quad in the same case (the
hole collapses to zero extent). The two together were drawing the
whole viewport through the shader to write what a clear writes -
measured at ~0.4 ms per frame at 3840x2160, the exact cost the ALL
clear path exists to avoid.

Deliberately NOT normalised into the stored config: the config
getters round-trip @c opaqueMode, so a host that sets BOTH must
read BOTH back. This is a render-time question, asked at both the
geometry build and the draw so the two cannot disagree.

The partial cases stay on the shader path, and must: BOTH with one
cutoff enabled is bounded on that side, OUTSIDE with its cutoff
disabled covers the viewport MINUS the rect interior, and INSIDE
with its cutoff disabled covers only the interior. None of those is
a clear.
```

`NeonPasses::RenderFillPass`, what the clear is worth: with
`debug.opaqueOnly` isolating the pass, 3600 x 2126, min of 200 frames around
`glFinish`, `BOTH` with its cutoffs off took 1.18 ms through the shader and
0.59 ms as a clear, stable to 0.07 ms, byte-identical. It saves the fragments,
the blending and the vertex work, nothing more: the clear is scissored and
runs mid-pass, so on a tiler it does not avoid the tile load (reasoned, not
measured on a device).

`GetGlowCoverDirtyArcPieces`, an arc that only moved:

```text
An arc whose ends moved but whose intensity and abut flags did
not: its trapezoid is a ramp at each end and a plateau between,
so its coverage changed only where an end's ramp was or is - from
the old end to the new, the short way, plus the feather each
side. Not elsewhere, provided the arc never shrinks through 0 or
grows through the whole ring on the way, which `wrapped` checks.
So a wipe re-bakes round its head, a travelling arc round both
ends, rather than every piece either support meets.

"Moved" is BITWISE, since the table is compared - and has to stay -
texel for texel with a full bake: an end moved if the float the
bake computes it as changed (arc.x for the tail, arc.x + arc.y for
the head, which a start wrapping past 0 changes by a whole lap
with the head where it was), or if its ramp's width did (the bake
caps each feather at ARC_FEATHER_MAX_SHARE of the length, computed
here as arcsOnPiece computes it). And when ONE end moved, the
pieces holding the other end's ramp that lie half a perimeter on
from the moved band are dirtied too: arcsOnPiece shifts each
arc's image by k = floor(lo + 0.5), lo measured from one end, so
an end passing a piece's antipode sends that piece's other ramp
down another float path to the same value. (A piece wholly on the
plateau or off the arc clips to the same span or to nothing
whatever k is.) Measured: without both rules 1 table in 795
random edits differed from a full bake by a half-float step.

Never more than the two supports: those are exact too, and for a
short arc they are the smaller set.
```

## Spotlight

From [`spotlight-tuning.h`](../../lib/include/renderer/spotlight/spotlight-tuning.h).

### The file, who reads what, and the solve

```text
Shared spotlight constants - single source of truth.

Consumed by BOTH:
- the spotlight shaders (spotlight.frag, and spotlight-blit.frag for
SPOT_DITHER_STEPS), which #include this file
(lib/shaders/generate-shaders.cmake pastes it in at build time), and
- the C++ renderer (spotlight-renderer.cpp), which #includes it to solve
each lamp's support and size the strip it draws.

WHICH SIDE READS WHAT
Unlike droplets-tuning.h and lens-flare-tuning.h, the two sides here do
not read the same set. The split is deliberate and worth knowing:

SPOT_NEAR_FADE, SPOT_BLOOM_WINDOW_INNER   shader only - they shape terms
                                          the CPU only has to bound, and
                                          it bounds them conservatively.
SPOT_DITHER_STEPS                         shader only - it perturbs the
                                          output by less than one
                                          destination step, which is
                                          below everything the CPU
                                          bounds.
SPOT_BLOOM_WINDOW_OUTER                   CPU only - it fixes where the
                                          bloom window ends, and that
                                          number reaches the shader as a
                                          per-vertex attribute rather
                                          than as this macro.
SPOT_MIN_APERTURE / SPOT_MIN_THROW        BOTH - the only constants here
                                          that each side applies itself,
                                          which is exactly why they have
                                          to be shared.
SPOT_SOFT_MIN / SPOT_SOFT_MAX             CPU only - the renderer maps
                                          softness to the gaussian
                                          exponent and ships the result
                                          as an attribute.
SPOT_MAX_LAMPS, SPOT_STRIP_SEGMENTS,
SPOT_VISIBILITY_FLOOR                     CPU only - geometry sizing.

They all live here anyway because they describe ONE falloff, and a
maintainer changing the shape needs to see the whole shape in one place.

THE INVARIANT THIS HEADER CANNOT ENFORCE
The renderer solves, in closed form, where the shader's own falloff drops
below one 8-bit step, and draws a strip that stops there. That solve
inverts the WHOLE expression spotlight.frag evaluates - not just these
constants. Change the falloff's SHAPE in the shader (swap the gaussian,
change the exponent on the 1/halfW spread term other than through
SpotLight::spreadFalloff, add a factor) without redoing the solve in
SolveConeAcross, and the strip starts clipping lit pixels: the cone gets a
straight edge where the geometry ends, with nothing in the log to say so.

The guard for that is not this file - it is the offscreen diff described
in docs/design/spotlight-renderer-plan.md, which renders the same rig through the
solved strip and through an oversized quad and requires the two to be
byte-identical.

Why macros and not const/constexpr: GLSL ES 3.00 has no constexpr and
rejects the 'f' float-literal suffix, so a single definition that compiles
as both GLSL and C++ has to be a plain #define. Same reasoning as
neon-tuning.h.

ASCII only: keep this file free of non-ASCII so every GLSL compiler accepts
the included text.
```

### Near fade

```text
Aperture widths over which the beam fades in at the lamp itself.
`smoothstep(-apertureWidth, SPOT_NEAR_FADE * apertureWidth, along)` - what
stops the cone from painting backwards out of the lamp.

The CPU does not read this, but it depends on it TWICE and only one of the
two is obvious:

- It starts the strip at -max(2 * apertureWidth, bloomReach), which
covers this fade for any value at or below 2.0. Raise it past 2.0 and
that bound stops being conservative.
- The strip's FIRST CHORD cuts inside the solved support, by up to ~1.7
px at a long throw or a boosted tint, because SolveConeAcross reads
max(a, 0) and so puts a corner in the support at a = 0. Nothing is
clipped only because this fade leaves the solve 3x to 13x conservative
over exactly that span. Lowering this value spends that slack.

Both are verified by grid evaluation rather than by argument - see the long
note on the widening pass in buildStrips, and re-run it if this moves.
```

### Bloom window

```text
The aperture bloom's window, as the two edges of one smoothstep:
`1 - smoothstep(bloomWindow * SPOT_BLOOM_WINDOW_INNER, bloomWindow, d)`,
where `bloomWindow = bloomRadius * SPOT_BLOOM_WINDOW_OUTER` is the per-lamp
value the renderer computes and ships as a vertex attribute.

The bloom is inverse-square and so has NO natural end - without this window
its support is the whole framebuffer and there is no finite strip to draw.
Same problem, same fix, as GetGhostBloomRadius in the lens flare.

_INNER is shader only. _OUTER is renderer only: it multiplies this out and
ships the product, so the shader never sees the factor.

THREE WORDS, ONE EACH, because this cluster used to share them. The value
below was SPOT_BLOOM_SUPPORT while its product was `bloomWindow` in C++,
`bloomSupport` in three doc comments and `sup` in the shader - four names
for one float, with "support" naming both the factor and the product. Now:

window - the artificial cutoff, i.e. these two constants and the
       per-lamp `bloomWindow` px value they produce.
reach  - where the bloom actually stops mattering, i.e. LampSolve's
       `bloomReach` = min(bloomWindow, the inverse-square core's own
       visibility limit). Pairs with SolveConeReach.
support - reserved for the STRIP's support (SupportAt), which is a
       different thing: the union of cone and bloom that the geometry
       has to cover.
```

### Aperture and throw floors

```text
Floors under SpotLight::apertureWidth and SpotLight::throwLength.

Shared, because BOTH sides apply them and they have to agree about what a
degenerate lamp means: spotlight.frag clamps the two attributes it reads,
and DeriveLamp clamps the same two config fields before the solve inverts
that shader. They were a matched pair of bare `1.0` literals in the shader
against MIN_APERTURE / MIN_THROW in the .cpp - the one pair of shared
constants in this layer that had no shared name.

A throwLength of 0 would divide by zero in the throw term; an apertureWidth
of 0 would collapse halfW at the lamp and take `apertureWidth / halfW` to
0/0.
```

### Strip segments

```text
Quads per lamp along the beam. The strip approximates a curved support with
this many straight chords; each sample is widened to cover its neighbours'
midpoints so a chord bulges outward rather than cutting inside.

More segments means a tighter fit and more vertices, and nothing else - the
drawn image is identical at any value, because everything the strip adds or
removes is a region where the shader writes zero.

LOWERING it is the direction that needs care. The widening does not by
itself bound the chord at the corner the support carries at a = 0, and what
covers the resulting cut is SPOT_NEAR_FADE's slack over a span that grows
as segments get longer: at 12 the deepest cut measured is ~1.7 px against
3x to 13x of headroom. Fewer, longer chords eat into that margin from the
other side. See the widening note in buildStrips for the grid evaluation,
and re-run it before shipping a lower value.
```

### Strip rebuild

`SpotlightRenderer::uploadStrips` (`buildStrips` then) runs whenever `Config::spotlight` or the
resolved clip changes, so every frame under an animation of a lamp. Over 2,000
rebuilds, best of nine runs: about 20 us for one lamp and 32 us for eight, the
upload of at most 37 KB included, or 0.1 - 0.2% of a 16.7 ms frame. Taken
before the clip attribute, which added one float per vertex. Moved here from
`spotlight-renderer.h` on 2026-12-25.

### Spotlight dither

```text
Width of the ordered dither added before the framebuffer quantises the
layer's output, peak to peak, in destination steps - by spotlight.frag at
resolutionScale 1.0, and by spotlight-blit.frag below it (see
spotlight-dither.glsl for why never into the reduced buffer). 1.0 is therefore
a rectangular +/- HALF a step - the classic dither for an 8-bit target: it
decorrelates the rounding error from the signal without adding visible
noise, and its peak is exactly the rounding threshold, so it cannot round
a black fragment up to 1.

WHY THIS LAYER NEEDS IT AND THE OTHERS MOSTLY DO NOT. A spotlight's outer
falloff is the flattest gradient in this library: at default settings the
cone crosses one 8-bit step every 13 to 50 px, so RGBA8 turns it into a
handful of wide bands with long, almost perfectly straight edges - the
cone's iso-contours are near-straight rays, so the quantisation contours
are too. Straight edges are exactly what the eye finds, which is why the
banding reads as a hard-edged "strip" laid over whatever is behind it
rather than as a smooth pool of light. Neon and the flare quantise the
same way but their gradients are steep enough that a band is a pixel or
two wide.

Shader only: the strip solve does not read it. See SPOT_VISIBILITY_FLOOR
for what the dither costs that solve.

0.0 disables it and restores the exact pre-dither output.
```

### Highlight knee

```text
Where the highlight shoulder in spotlight.frag starts bending, as a
fraction of full scale. Below this the shading is passed through untouched;
above it the whole RGB vector is scaled by a Reinhard shoulder on its
BRIGHTEST channel, so it approaches 1.0 without ever reaching it.

WHY A SHOULDER AND NOT A CLAMP. At the lamp itself the cone is ~1 and the
bloom is ~bloomStrength, so the core peaks near intensity * (1 + bloom) -
past full scale for any lamp much brighter than 0.7 at the default bloom.
An RGBA8 target clips each channel on its own, and independent clipping is a
HUE change, not a brightness one: a 2700 K lamp at intensity 3 reaches
(3.9, 2.4, 1.1) and is written as (255, 255, 245), so an amber lamp renders
a white core that grows with intensity.

Scaling the vector by its own peak fixes the hue but not the look: a hard
knee at 1.0 leaves a C1 discontinuity, and the core becomes a flat lozenge
with a visible edge - the same "straight contour in a shallow gradient"
artefact SPOT_DITHER_STEPS exists to remove, arriving by another route.
This shoulder is C1 continuous at the knee (its derivative there is exactly
1) and asymptotic above it, so the core saturates in brightness, holds its
colour, and has no edge anywhere.

Shader only, and safe to be: the shoulder only ever scales a fragment DOWN,
and only above this fraction of full scale, which is three orders of
magnitude above the SPOT_VISIBILITY_FLOOR the strip bound is solved
against. SolveConeAcross therefore stays conservative without knowing this
exists.

WHY 0.30 AND NOT 0.75, which is where this started. The shoulder's first job
is the hue fix above. Its second - the reason the value is this low - is that
it decides how far SpotLight::intensity can be driven before the EMITTER
stops looking like an emitter.

Raising intensity multiplies the whole field, and the cone's near field is
already ~1 at the lamp, so what grows is not the peak (the shoulder holds
that) but the AREA sitting at the top of the curve: the lamp turns into a
long white streak down the beam. Measured at 1920x1080, throwLength 3000,
intensity 8, counting pixels at or above 240:

knee 0.75 -> 8577 px, streaking 221 px down the axis
knee 0.50 -> 1076 px,             61 px
knee 0.30 ->   29 px,             18 px
knee 0.15 ->    0 px,              0 px

while the far field does not move at all - 1200 px out reads 61 at every one
of those, because those values are below the knee and pass through
unchanged. Lowering it therefore buys headroom for intensity almost for
free.

What it costs is the pinpoint hotspot at LOW intensity: a default lamp's
core reads 211 at 0.75 and 156 at 0.30. That is the whole cost - 100 px out
and beyond is byte-identical between the two. The hotspot comes back by
raising intensity, which is now the point.

0.15 flattens the emitter completely but starts eating the near beam (100 px
out moves for the first time), which is why the value stops here.

PER LAMP. The shoulder sees one lamp's light and cannot see the others, so
it bounds each lamp, not their sum: two crossing beams each held near 0.6
would still add past full scale. What stops that is the renderer's blend,
which SCREENS the lamps rather than adding them - see
SpotlightRenderer::Render, and V12a in docs/records/review-findings.md for why the
shoulder was not moved onto the sum instead.

1.0 disables the shoulder and restores per-channel clipping of a lone lamp.
```

### Visibility floor

```text
HALF an 8-bit step - the level below which a value quantises to zero,
and therefore the budget the strip bound is solved against.

Half, not whole, because GL rounds float-to-unorm to NEAREST: a
contribution of 0.9/255 still lands on 1, so cutting at a full step clips
pixels that were about to be lit. That is not a theoretical worry - cutting
at 1/255 differed from an unbounded reference by exactly 1 LSB across tens
of thousands of pixels in every scene of the offscreen diff.

The renderer divides this by the number of ENABLED lamps before solving, so
the whole rig's clipped remainder stays inside one half-step however many
lamps overlap: N lamps each under floor/N sum to under floor. A single-lamp
rig therefore pays nothing for the sharing, and an eight-lamp rig draws the
larger strips it actually needs.

SPOT_DITHER_STEPS softens what this bound means, and improves what it is
worth. A dithered fragment carries up to half a step of noise, so a pixel
just inside the strip whose signal this solve cut can round to 1 where an
undithered one could not. That does not make the boundary MORE visible: the
pixels that light up are a sparse scatter rather than a line, which is the
same reason the dither is here. The contour the boundary used to hide
behind - the last 1/255 band edge - was the visible artefact, and it is the
one the dither removes.
```


## Lens flare

From [`lens-flare-tuning.h`](../../lib/include/renderer/lens-flare/lens-flare-tuning.h).

### The ghost gates and their derivations

```text
Shared ghost-term constants - single source of truth.

Consumed by BOTH:
- the flare shader (lens-flare.frag) and its blit (lens-flare-blit.frag),
which #include this file
(lib/shaders/generate-shaders.cmake pastes it in at build time) - the
blit reads only FLARE_DITHER_STEPS - and
- the C++ renderer (lens-flare-renderer.cpp), which #includes it to derive
the two support bounds it uploads as uniforms.

Only the constants both sides must agree on live here. Everything else that
shapes a ghost - the 50.0 / 3.0 / 0.05 term magnitudes, the hex's 0.9
offset and its axes, the procedural palette - stays in lens-flare.frag: the
renderer never reasons about those, and a constant with one consumer does
not need two homes. Same split as droplets-tuning.h.

WHY THE RENDERER NEEDS THEM AT ALL
circle() evaluates three terms per ghost per fragment, and all three are
compactly supported - provably zero outside a disc. The shader skips each
where it cannot contribute, testing a squared distance against a squared
radius, so a fragment outside all three pays three dot products per ghost
and no sqrt, pow, sin or smoothstep. The bounds are pure functions of
uGhostSize and the buffer height, so they are solved once on the CPU
instead of in every one of the viewport's fragments:

BLOOM   c > 0  <=>  pow(lq, size * FLARE_BLOOM_EXP) < FLARE_BLOOM_CUT
             <=>  lq < FLARE_BLOOM_CUT^(1 / (size * FLARE_BLOOM_EXP))
      which is the bloom radius (uBloomRadiusSq, squared). Exact, not
      conservative: pow is strictly increasing in lq for a positive
      exponent, so the implication runs both ways.

RING    c1 > 0 <=>  sin(l * 30) > pow(l - FLARE_RING_SHIFT, FLARE_RING_EXP)
                                - FLARE_RING_BIAS
      Two bounds come out of this, one per side.

      The disc. sin is at most 1, so c1 > 0 needs
        pow(l - FLARE_RING_SHIFT, FLARE_RING_EXP) < FLARE_RING_BIAS + 1
        <=>  l < FLARE_RING_SHIFT + (FLARE_RING_BIAS + 1)^(1 / FLARE_RING_EXP)
      which is 0.3 + 1.001^40 = 1.34080. With
      l = lr + size * FLARE_RING_L_BIAS, the term lives where
        lr < max(1.34080 - size * FLARE_RING_L_BIAS, 0)
      - the ring radius (uRingRadiusSq, squared): 0.2408 at the default
      ghostSize 2.2, and nothing at all past ghostSize 2.6816. Only
      necessary, not sufficient, and it is the cheap test that runs on
      every fragment. Where l - FLARE_RING_SHIFT is negative (ghostSize
      below 0.6, I13) lr is inside the disc anyway, so the gate passes
      that undefined pow through exactly as before.

      The floor. l is never below size * FLARE_RING_L_BIAS and pow is
      increasing, so the right-hand side is never below
        pow(size * FLARE_RING_L_BIAS - FLARE_RING_SHIFT, FLARE_RING_EXP)
        - FLARE_RING_BIAS
      which is uRingFloor. Inside the disc, testing the (much cheaper)
      sin against that first errs only in the safe direction: it can
      run the term where the term turns out to be zero, never skip one
      that is not.

HEX     The sprite's argument is q = FLARE_HEX_SCALE * (p + sunUV * dist)
      + 0.9, and its coverage is 1 - smoothstep(A - w, A + w, d), with
      A = FLARE_HEX_APOTHEM and d the hexagon's support distance: |q|
      projected onto the nearest of its six edge normals. That is zero
      wherever d >= A + w. The normals are 60 degrees apart, so the
      nearest is never more than 30 degrees from q and d >= |q| cos 30;
      the sprite therefore lives where
        |q| < (A + w_max) / cos 30
      - the hex radius (uHexRadiusSq, squared): the hexagon's
      circumradius, widened by the edge.

      w is the edge's half width, which used to be fwidth(d) and is now
      its closed form, because a derivative inside the gate above would
      be taken in non-uniform control flow - undefined in GLSL. p steps
      1 / uResolution.y per pixel in BOTH x and y (the shader multiplies
      uv.x by the aspect), so q steps uHexPx = FLARE_HEX_SCALE /
      uResolution.y, and on the winning normal n
        fwidth(d) = |dFdx(d)| + |dFdy(d)| = uHexPx * (|n.x| + |n.y|)
      which is the closed form, floored at FLARE_HEX_EDGE_FLOOR as
      fwidth was. |n.x| + |n.y| <= sqrt(2) for a unit n, so
        w_max = max(uHexPx * FLARE_HEX_SPAN_MAX, FLARE_HEX_EDGE_FLOOR)
      The closed form differs from the hardware's fwidth only on a 2x2
      quad that straddles a change of winning normal (a hex vertex):
      there the finite difference mixes two normals' slopes. One level,
      on a handful of pixels per frame.

Change a constant here without rebuilding the matching derivation in
lens-flare-renderer.cpp and the gate starts clipping ghost pixels that
should be lit - the flare quietly loses ring arcs, bloom edges or hex
corners, with nothing in the log to say so.

Why macros and not const/constexpr: GLSL ES 3.00 has no constexpr and
rejects the 'f' float-literal suffix, so a single definition that compiles
as both GLSL and C++ has to be a plain #define. Same reasoning as
neon-tuning.h.

ASCII only: keep this file free of non-ASCII so every GLSL compiler accepts
the included text.
```

### Flare dither

```text
Output dither amplitude, in 8-bit levels peak to peak: lens-flare-dither.glsl
adds +/- half of this to the colour of every write to the caller's target -
lens-flare.frag at resolutionScale 1.0, lens-flare-blit.frag below it.

The flare's haze has almost no distance falloff, so it lights the whole
frame in gradients that cross one 8-bit level every 20 to 600 px; rounded
undithered, that is a set of wide contour rings with coloured fringes,
since each channel steps at its own place (V32 in review-findings.md:
37% of lit pixels in plateaus 32 px or wider at the defaults, 1080p).

Shader only: no support bound reads it. 0.0 disables it and restores the
undithered output.
```


## Droplets

From [`droplets-tuning.h`](../../lib/include/renderer/droplets/droplets-tuning.h).

### The file

```text
Shared droplet band constants - single source of truth.

Consumed by BOTH:
- the droplet shader (droplets.frag), which #includes this file
(lib/shaders/generate-shaders.cmake pastes it in at build time), and
- the C++ renderer (droplets-renderer.cpp), which #includes it to size the
draw quad.

Only constants that BOTH sides must agree on live here. The droplet field's
own look constants (CELL_UV, TRAIL_FLAT_SPAN, TRAIL_FLAT_DROPS) stay in
droplets.frag: the renderer never reasons about them, and a constant with
one consumer does not need two homes.

Why macros and not const/constexpr: GLSL ES 3.00 has no constexpr and
rejects the 'f' float-literal suffix, so a single definition that compiles
as both GLSL and C++ has to be a plain #define. Same reasoning as
neon-tuning.h.

ASCII only: keep this file free of non-ASCII so every GLSL compiler accepts
the included text.
```

### Droplet time period

```text
The droplet field's time, uDropTime, is clock time * DROPLET_TIME_SCALE *
DropletsConfig::speed wrapped into [0, DROPLET_TIME_PERIOD) - on the CPU,
in double (droplets-renderer.cpp). Unwrapped it grew without bound, and a
float time loses the frame step after enough uptime (the effect may run
for days); wrapped, it never exceeds what the first ~2.8 h at speed 1
already reached.

The field is not periodic in time on its own: the trickling layers scroll
their cell grid down by `t * 0.75` uv, two rows per uv (DropLayer's
`grid.y`), and every cell hashes its row, so a wrap would re-roll every
drop at once. So the period is chosen to scroll by a WHOLE number of rows
in both layers - 0.75 * 2 * DROPLET_TIME_PERIOD rows, in each layer's own
cells, since the fine layer applies the scroll after its 1.85x scale - and
the shader hashes the row modulo exactly that count. Then the wrap moves
every cell onto one with the same hash and the same sub-cell offset, and
every `fract(t + n.z)` cycle, the period being a whole number, lines up:
the seam is invisible. The modulo is an identity until a row on screen
reaches DROPLET_HASH_ROWS - late in the first period - so before that the
field is the unwrapped one.

The hashed rows repeat on screen only if one layer shows more than
DROPLET_HASH_ROWS rows at once: the fine layer has 2 * 1.85 rows per uv
and a uv is CELL_UV (12) cell widths of at least a pixel each, so a 4320 px
tall viewport shows at most ~1330. Change either constant only together.
```
