# Source notes

Why a few blocks of the renderers' sources and shaders are written the way they are: the
measurements, the rejected alternatives and the longer arguments behind
them. The source keeps, at each block, the rule and what must change with
it, and names the section here in a `Notes:` line.

Moved verbatim out of `lib/src/` and `lib/shaders/` on 2026-12-25, the way
[tuning-notes.md](tuning-notes.md) was moved out of the tuning headers: each
section below is the comment as it stood, so it keeps that comment's wording
and its dated measurements. The source is the truth for what the code does;
this is the record of why. Only the comments that held something recorded
nowhere else are here; the rest were shortened in place, and git has the
old text (`git log -p -- lib/src lib/shaders`). `neon.frag` and `neon-shade.glsl`
have a document of their own, [neon-frag-notes.md](neon-frag-notes.md).

Change one of these blocks and its note together: add what was measured, and
leave what it replaced in place rather than rewriting it.

## `renderer/spotlight/spotlight-renderer.cpp`

### The scaled buffer's format

```text
Why mScaled is half float with an RGBA8 fallback - the one list
the neon, the flare and this layer share (ScaledTarget::DefaultFormats).
Where the fallback is in use, spotlight.frag dithers into the buffer
too (uDither; holdsSubLevels is false for it).

Half float leads because this layer's tail is the flattest gradient
in the library - one 8-bit level every 13 to 50 px at default
settings, so 3 to 12 texels at 0.25 - and in RGBA8 it is a staircase
of one-level plateaus before the blit reads it. Dithering into the
buffer does not save it: the blit's bilinear read averages that
noise over texels 1 / scale px wide, and what reaches the target is
blotches and blocky, diamond-shaped contours where 1.0 is smooth.
In half float the buffer keeps the tail to a fraction of a level,
the bilinear read joins it smoothly, and spotlight-blit.frag
dithers once per destination pixel - the split the neon makes (R7).

Measured at 1280 x 720 against the 1.0 render, as the error left
after a 9 x 9 box filter (which removes the dither and keeps the
contours), over tail pixels between 1 and 48 levels: pixels off by
more than half a level at 0.25 went 3,586 -> 49 on a wide soft
lamp and 6,472 -> 0 on a five-lamp fan (7,359 -> 498 and
15,608 -> 210 at 0.125). The RGBA8 row below, dithered in the pass
AND in the blit, only reaches 2,676 and 5,855: better than it was,
still visibly blotchy. Scale 1.0 is byte-identical - it never
touches this buffer.

What it costs (AMD Radeon Pro 5300M, 1920 x 1080, wall clock, four
interleaved rounds): 1.04-1.08x the old scaled frame for one to
eight lamps at 0.25 and 0.5, of which half float itself is
1.01-1.05x and the blit's dither the rest - see
spotlight-blit.frag for the two things that keep that small. Eight
lamps at 0.25 still render in a third of their 1.0 time.

The blend is a SCREEN into this buffer, so the format has to be
blendable as well as renderable: half float is both wherever it is
renderable at all (GL 3.3 core; GLES 3.x with
EXT_color_buffer_half_float or EXT_color_buffer_float - only 32-bit
float blending needs EXT_float_blend). RGBA8 follows for a driver
that refuses it, with the old in-pass dither switched back on.

Twice the memory: 960 x 540 texels at 1080p and 0.5 is 4.1 MB
instead of 2.1; 1.0 MB at 0.25.
```

### Why a clipped lamp pins the scale to 1.0

```text
SpotlightConfig::resolutionScale clamped to (0, 1] - and PINNED
to 1.0 while any drawn lamp is clipped.

WHY THE CLIP DISABLES THE SCALE. spotlight.frag evaluates the clip
mask in whatever buffer it is rasterising into, so on the scaled
path the boundary is resolved at THAT buffer's texel pitch and the
blit then bilinearly smears the result back to full resolution. The
mask's geometry is in app coordinates and survives that untouched;
its EDGE does not. Measured across a KEEP_INSIDE boundary crossing
bright light, in 1/255, by destination pixel from the boundary:

  offset   scale 1.0   scale 0.5   scale 0.25
    -1        255         255         191
     0        183         128         128
    +1          0           0          64
    +2          0          28 (*)       0
                             (*) edgeSoftness 4

Three things wrong with the right-hand columns: the boundary moves
by up to a destination pixel, light leaks up to 64/255 OUTSIDE an
area whose whole job is to stop it, and ClipArea::edgeSoftness
loses its range once a feather is finer than a buffer texel - at
0.25, softness 1 and softness 4 render identically.

This is the failure neon-blit.frag records at length, and the neon
fixed it by moving its one-sided cut out of the reduced buffer into
the full-res blit. That fix does not transfer: SpotLight::clipped
is PER LAMP, while the buffer this pass blits holds every lamp's
light summed together, so a mask applied at blit time would cut the
lamps that opted out along with the ones that opted in. Separating
them means a second buffer and a second blit - and the blit is
already the fixed cost that makes this scale a marginal bargain
(see SpotlightConfig::resolutionScale), so paying it twice would
leave nothing to win.

Pinning is therefore the honest trade: the scale is a performance
knob whose benefit this layer only sees on a large rig, and the clip
is a correctness statement about where light stops. A host loses
speed it was unlikely to be gaining, and keeps the edge it asked
for. SpotlightRenderer::OnConfigChanged logs the transition so
the loss is never silent.
```

### The spotlight's blend

```text
The spotlight's blend, PipelineState::Screen(): SCREENED, colour and alpha alike - `dst + src * (1 - dst)` - and the
only separate-alpha blend in the library.

COLOUR is GL_ONE_MINUS_DST_COLOR / GL_ONE. Light still only adds - a
lamp never darkens what is under it - but the sum now APPROACHES full
scale instead of crossing it. That is the whole point: spotlight.frag's
highlight shoulder keeps ONE lamp under 1.0 and cannot see the
others, so under the GL_ONE / GL_ONE this used to be, two beams
crossing at ~0.6 each summed to ~1.2 and the RGBA8 target clipped
the overlap to a flat white disc with a hard rim - V12a in
docs/records/review-findings.md. Screened, the same pair reads ~0.84 and
shades smoothly through the crossing, and the blend costs exactly
what the add did.

Still ORDER-INDEPENDENT: 1 - (1 - a)(1 - b) is symmetric and
associative, so the lamp order in the config cannot change the
image, and the scaled path - lamps screened into a cleared buffer,
the buffer screened onto the target - makes the same
composite as the direct path up to the buffer's rounding.

What it gives up against the add, measured at 3840x2160:
  - nothing over a transparent clear, which is the Tizen surface: a
    lone lamp is byte-identical there, colour and alpha;
  - a lamp adds LESS over anything already lit - up to 9 levels at a
    default lamp's core over the demo's (0.03, 0.03, 0.05) clear, and
    more over a bright neon glow, which the add clipped as well;
  - it screens per CHANNEL, so a coloured overlap drifts towards
    white: two 2700 K beams cross at green/red 0.80 against 0.72 for
    one beam alone (the clipped sum read 0.87).
Putting the hue-preserving shoulder on the SUM instead - every lamp
evaluating the lamps it overlaps - was built and measured against
this and rejected: 2.5x to 9.3x the GPU time on overlapping rigs, and
a crease wherever two differently coloured beams cross. See V12a.

ALPHA is GL_ONE_MINUS_DST_ALPHA / GL_ONE: the coverage composites the
same way the colour does, so N overlapping lamps saturate towards 1
whatever order they are in. And it has to be WRITTEN at all, which it
once was not. Every other layer writes a coverage alpha; the
spotlight wrote 0 and so left the surface transparent wherever it was
the only thing that drew. On a desktop window that is invisible - the
window is opaque and nobody reads the alpha back. On an embedded
surface it is fatal: a compositor or hardware video plane finishes
the frame with `out = ui.rgb * ui.a + video * (1 - ui.a)`, and every
lit spotlight pixel is multiplied by zero. That is the Tizen report -
the layer missing over a playing video while neon, droplets and the
flare (all of which write coverage) came through.

Measured offscreen at 640x360 over a transparent clear, before the
fix: one lamp lit 72,615 pixels of colour and 0 pixels of alpha, and
composited to nothing at all.

One host-state assumption the add did not make: (1 - dst) is a
weight only while the destination is in [0, 1]. Every target this
library owns is RGBA8, but a host that hands Render a FLOAT
framebuffer already holding values above 1 turns the factor negative,
and the layer subtracts light there.

ONE preset for it, because three draws take it: the lamps onto the
caller's framebuffer at 1.0, and below it the lamps into the
scaled buffer (RenderOffscreen) and that buffer onto the
framebuffer (Render).
```

## `renderer/spotlight/spotlight-strips.cpp`

### The strip bound: a union, not a sum

```text
Half-width of the WHOLE support at a: the cone, UNIONED with the
aperture bloom's disc. The +1 is a rasterisation safety margin, the
same spirit as droplets-renderer.cpp's SAFETY_PX.

UNION, but spotlight.frag ADDS - `cone + bloom`. So what this
bounds is "each term alone is under the floor", which is not quite
"their sum is". Where the cone's lateral boundary crosses the
bloom's disc, both terms can sit just below the floor and add to
just above it, and a pixel in that thin region can round to 1/255
outside the strip.

Left as a union rather than solved against floor/2 per term, which
would close it exactly, because two things already cover it and the
tighter bound costs geometry everywhere to buy it:

  - the +1 px margin. At the cone boundary the gaussian falls by
    roughly a factor of two per pixel for a typical lamp, so the
    drawn edge already sits where the cone is about half the floor.
  - the bloom's window reaches exactly zero at `bloomWindow`, not
    merely "under the floor". Wherever the disc is window-limited -
    which is the common case, and always so for a strong bloom -
    its term is 0 at the boundary and there is nothing to add.

Measured over fourteen single-lamp scenes at 1280x720 against a CPU
evaluation of the shader: at most 5 clipped channels out of 2.76
million, every one at value 1, which is the rounding coin-flip at
the boundary rather than this gap. See I17 in
docs/records/review-findings.md.
```

### Why no strip clips a lit fragment

```text
Sample the support, then widen every sample to the MAXIMUM of
the support across the half-intervals it shares with its
neighbours, so a straight chord between two samples bulges
OUTSIDE the true support rather than cutting inside it.

Sub-sampled rather than checking the two midpoints alone because
c(a) falls to zero at the far end with a near-vertical tangent
(it carries a sqrt of a term going to zero), so a midpoint pair
does not bound the last chord. It is also where most of this
method's arithmetic goes, so read WIDEN_SUBSAMPLES before
deciding it is free.

WHAT THIS DOES AND DOES NOT PROVE, because it is easy to read it
as the whole correctness argument and it is not.

Widening bounds the chord wherever the widened curve is CONVEX
over the segment. It does not where that curve is concave, and
there is one such place by construction: SolveConeAcross reads
max(a, 0), so the support is FLAT for a < 0 and decreasing after
- a corner at a = 0 that a long first segment cuts straight
across. Measured against this solve, throwLength 900 cuts 1.52
px inside it at a = -7.4, and intensity 50 under a 4x tint cuts
1.66 px. Neither is covered by the +1 px margin SupportAt adds.

NO FRAGMENT IS LOST THERE, and the reason is the term this solve
deliberately does not invert. Every cut lands at NEGATIVE a,
where spotlight.frag's near-end fade is still closing:
smoothstep(-apertureWidth, SPOT_NEAR_FADE * apertureWidth, a) is 0.33 at
a = 0 and 0.07 at a = -7.4, so over exactly the span where the
chord cuts, the bound is 3x to 13x more conservative than the
shader it bounds. Verified by evaluating the shader's own term
stack on a 1 px grid of the lamp frame: across twelve parameter
sets (throws to 4000 px, beams from 2 to 150 degrees, large
apertures, large blooms, boosted tints, an eight-lamp floor) and
sixteen clip scenes, ZERO fragments above the visibility floor
fell outside the strip.

So the guarantee holds on two legs, not one: widening plus the
margin bound the strip wherever the solve is exact, which is
a >= SPOT_NEAR_FADE * apertureWidth, and the un-inverted near fade
covers the corner at the start. That makes SPOT_NEAR_FADE load
bearing beyond the a0 bound its own comment describes - raising
it spends this slack. Re-run the grid if it moves.
```

## `renderer/lens-flare/lens-flare-renderer.cpp`

### The flare's buffer format

```text
Why mScaled is half float with an RGBA8 fallback (the one list all
three reduced buffers share, ScaledTarget::DefaultFormats; V32 in
review-findings.md).

The haze has almost no distance falloff, so the flare lights the
whole frame in gradients that cross one 8-bit level every 20 to
600 px. In RGBA8 the buffer rounds them to one-level plateaus before
the blit reads them, and no noise downstream recovers what was
rounded away: a blit dither over this buffer, simulated, left 35.7%
of lit pixels in plateaus 32 px or wider against 37.2% without. In
half float the buffer keeps the haze to a fraction of a level, and
lens-flare-blit.frag dithers once per destination pixel.

Measured against the undithered 1.0 render (AMD Radeon Pro 5300M,
1920 x 1080, five scenes at 0.5): lit pixels in plateaus of 32 px
or more 35.6-63.4% -> 0.1-2.6%, and pixels whose 9 x 9 box mean
(which removes the dither and keeps the contours) is more than a
quarter level off it 30-48% -> 0.02-0.43%. The RGBA8 row below,
dithered in the pass AND in the blit, reaches 1.8-7.4% and
0.16-1.65%: no bands, but diagonal streaks one texel wide where
the filter joins the per-texel noise. Alpha, which is not
dithered, moves by at most 1 level from the RGBA8 buffer's, and
colour by under 1 level, the dither included, so the saturated core
is no wider (lens-flare.frag clamps for that). 1.06-1.07x the scaled
frame, still or with the rays turning, wall clock.

Half float is renderable and blendable on GL 3.3 core, and on GLES
3.x with EXT_color_buffer_half_float or EXT_color_buffer_float.
Twice the memory: 960 x 540 texels at 1080p and 0.5 is 4.1 MB
instead of 2.1.
The RGBA8 fallback's holdsSubLevels is false: the pass then
dithers into the buffer too (uDither).
```

### The ghost table and its hash

```text
Bakes the table the shader reads as uGhosts: xyz is a ghost's
final colour, w its distance along the sun axis.

Both are pure functions of the ghost index and the config, so the
shader was deriving the same ten values in every one of the
viewport's fragments. Hoisting them is the same split the neon
emission pre-pass is built on, one tier cheaper: one 160-byte
std140 block, no texture and no pass. It also consumes ghostOffset,
ghostColor and ghostTint entirely, which is why the shader no longer
declares uniforms for them.

WHY THIS SHIFTS THE LOOK SLIGHTLY, AND WHY THAT IS AN IMPROVEMENT
  The distances come from the reference's `fract(sin(w) * 1000.0)`
  hash, which is precision-chaotic. GLSL guarantees sin to only
  about 2^-11, and multiplying by 1000 before taking the fractional
  part turns that slack into a different value - so the hash never
  had one answer, it had a per-driver answer. Computed here in
  double the ten distances are the same on every GPU, which they
  were not before; the price is that they no longer match what any
  one GPU used to produce.

  Measured against this machine's GPU they agree to about three
  decimals, a sub-percent shift in ghost placement. Across the
  demos' ghostSize range that lands as a max delta of 7 to 10 / 255
  with under 0.02% of the frame past 8, on smooth gradients where it
  is not visible. It is larger where a ghost's hex edge is sharpest:
  at ghostSize 0 (degenerate, below what the sliders reach) the max
  is 24 and 1.5% of the frame is past 8, because there the shift
  moves a hard edge by a pixel rather than sliding a gradient.
```

## `renderer/neon/neon-inputs.cpp`

### Two margins: the shader's and the rasteriser's

```text
uQuadMargin KEEPS THE UNCAPPED VALUE. It is not a description of the
rectangle being drawn; it is the distance the shader fades its
emission out over, and neon.frag's quad-edge fade is written against
the margin the GLOW needs, not the one the rasteriser gets. Feeding
it a capped margin puts the fade's ramp a few px from the rect edge,
where it lands on the lit interior and erases it - measured on a
300x200 rect at glowRadius 40, glowSide INSIDE: the glow survived to
11 px inside the edge and was flat black from 13 px in, 48131 pixels
of interior gone. GetGlowMargin's outside-cutoff cap has the same shape and
is safe only where the cutoff's own mask HAS taken that region to
zero - which is why it is now skipped on the side glowSide culls,
where the shader neutralises that mask and nothing takes it to zero.

So the two margins are separated: the shader is told what the glow
does, the rasteriser is told what to cover. They agree except where a
cull makes the second one smaller, and where they disagree the
fragments that go missing are ones the shader discards anyway.
```

## `neon-glow-cover.frag`

### Why the coverage is a table, and one per piece

```text
---------------------------------------------------------------------------
Glow coverage pre-pass (V20, V21).

Bakes, for every PIECE of the emitter - the four straights and the four
corner arcs neon.frag sums the halo and bloom over - how lit that piece is
as each layer sees it from a fragment: the piece's own coverage over its own
extent, weighted by the layer's kernel at the fragment's distance,

    INTEGRAL_piece cover(q) K(q - x) dq  /  INTEGRAL_piece K(q - x) dq,

with q the arclength along the piece and x the fragment's foot on it.
neon.frag scales each piece's halo and bloom - itself that piece's integral
of K - by one filtered fetch of it, so the product is the piece's integral
of cover * K. The table's layout, and where a fragment reads it, is in
neon-pieces.glsl, included ahead of this file.

Why a table
-----------
Each piece's halo and bloom has to be scaled by the coverage of THAT piece,
near ITS foot, under ITS kernel - not by one coverage gathered around the
fragment, which is dominated by whichever piece is nearest. Scaled by the
fragment's, a dark stretch borrowed light from lit ones far along the line
(V19, a thin bright line along it) and the lit far edges were dimmed by the
dark near one (V20, a groove along it). The closed form evaluated in
neon.frag for eight pieces per fragment cost 2-3x on a partly lit ring, and
none of it depends on the fragment except through two numbers per piece, so
it is baked here once per config change and read with one fetch per piece.

Why one per piece (V21)
-----------------------
V20 baked one table per PERIMETER, indexed by perimeter position and
distance, which convolved the coverage along a straight line through the
foot that ran on past the piece's ends as if the outline did not turn. So
near a corner where a lit stretch met a dark one, a lit piece read a little
dim and a dark one a little lit: 8-15 levels over most of a partly lit
frame, 33 in one segment scene. Here each piece's integral stops at its own
ends, and a corner's runs along the line arcTangentSegment develops it onto
- the line its halo and bloom are integrated along.

The kernels
-----------
Along a line at distance a the halo's kernel is c^2 / (t^2 + c^2)^1.5 and
the bloom's c / (t^2 + c^2), c = sqrt(a^2 + k^2) - kh for the halo, bw for
the bloom (haloSegment / bloomSegment in neon.frag are the same integrands
up to a constant, which the ratio above cancels). In the angle
theta = atan(t / c) both are elementary - the bloom's mass is d(theta), the
halo's cos(theta) d(theta) - which is how every integral below is written:
it keeps a difference of two nearly equal masses from cancelling when the
fragment is far off to one side.

A corner is developed at a rate other than 1 (see arcTangentSegment), so its
arclength q sits at t1 + q / weight on that line. Along the arc, then, the
kernel is the same kernel with width c * weight, centred on the foot
q = -t1 * weight, and the corner's integral is a straight one in its own
arclength.

The coverage
------------
An arc's coverage is a plateau of its intensity between two linear ramps -
its feathers - so against either kernel it is closed form: each linear piece
of it needs the kernel's mass and first moment over its span. A segment is a
Gaussian bell, which has no closed form against either kernel, so it is
integrated - see bellMass for the two quadratures and the accuracy they were
picked for.

Units and output
----------------
Every length here is a FRACTION OF THE PERIMETER, so one table serves both
resolution paths: neon.frag's pixel lengths all scale with
uResolutionScale, the perimeter included, and their ratios do not move.

Output: (.r halo, .g bloom) arc coverage x intensity and (.b halo, .a bloom)
segment boost x bell, each encoded c / (1 + c) like the gather buffer -
intensity and boost are unbounded, and the RGBA8 fallback would otherwise
clamp them at 1.

Two targets (uBakeTarget). 0 is the table neon.frag reads, through
uGlowCoverLayout - every channel above. 1 is the SEGMENT TABLE: the
segments' two channels alone, on .r / .g of a narrower table of their own
(uGlowCoverLayout is then ITS layout), since a bell is far wider than an
arc's feather and needs far fewer columns. neon-glow-cover-fill.frag copies
it into the main table's .b / .a. Either way a texel is decoded through the
layout and split it is given, so the integrals below never know which.
---------------------------------------------------------------------------
```

## `neon-pieces.glsl`

### The corner arcs' development rate

```text
--- Corner arcs, developed onto their tangent -------------------------
The four straights cover the rect's flat runs. Above cornerRadius 0 the
emitter also turns through four quarter arcs, and a circular arc has no
elementary antiderivative under either kernel. This develops each arc onto a
straight line instead: the tangent at whichever ARC POINT IS NEAREST the
fragment, carrying the arc's full length PI*r/2 and split about that point.

That choice is what makes it accurate where the naive one is not. The
perpendicular distance it reports is the true distance to the arc wherever
the fragment faces it (|length(w) - r|), and the two halves run exactly as
far as the real arc does in each direction, so the developed arc abuts the
trimmed straights in arclength and the emitter is continuous - no gap and no
overlap at the tangent points.

`w` is the fragment's offset from the arc centre in that corner's own frame:
x along the outward normal of one incident edge, y along the other's, both
positive pointing away from the rect. So the arc occupies exactly the first
quadrant of `w`, from +x (one tangent point) to +y (the other), and clamping
the direction into that quadrant is max(w, 0).

Off the ends the nearest arc point is a tangent point, and which one follows
from |w - (r,0)|^2 - |w - (0,r)|^2 = 2r*(w.y - w.x): the +x end when
w.x >= w.y. That is what the fallback picks, so it is the right clamp for the
whole region it covers and not only for the degenerate point that forces it.

--- THE DEVELOPMENT RATE IS NOT r. ------------------------------------
Laying the arc out at its own arclength - one unit of tangent per unit of
arc - is only right for a fragment ON the arc. The exact distance to the
point at angle dphi from the nearest one is

    D^2 = a^2 + (2*sqrt(rho*r)*sin(dphi/2))^2,   rho = length(w)

so the tangent coordinate the kernels actually want is t = 2*sqrt(rho*r)*
sin(dphi/2), whose slope at the foot is sqrt(rho*r), not r. Develop at rate
`lam` instead of r and the emitter comes out short or long, so the measure
is put back by scaling the whole segment by r/lam - `w` of the returned
vec4. Rate x weight is r either way, so the arc always carries its full
PI*r/2 of emitter.

Two things follow, and they are the whole reason for the change:

  - AT THE CENTRE OF CURVATURE IT IS NOW EXACT. rho -> 0 collapses the
    segment to zero length against an infinite weight, and the limit is
    f(r) * PI*r/2: every point of the arc at distance r, which is what a
    fragment at the centre actually sees. At rate r the arc ran off to one
    side of the foot instead, and since both kernels peak at t = 0 that
    UNDER-counted - on a circle, where all four arc centres coincide at the
    middle of the shape, to 54% of the true value.
  - THE CLAMP STOPS CREASING. Crossing w.y = 0 the arc's endpoints slide at
    -lam * d(th) on the facing side and at -d(off) on the clamped side; the
    first is -lam/w.x and the second -1, and they agree only where lam is
    length(w). At rate r they agreed only at w.x == r, so every other point
    of the lines through the arc centre carried a C1 crease - a dark cross
    at the centre of curvature, unmistakable on a circle. Measured as the
    spurious curvature of (model - numerically integrated truth): 19.9% of
    the local value at rate r, 0.5% here.

lam is min(rho, sqrt(rho*r)), i.e. sqrt(rho * min(rho, r)). The inner
branch's rate has to be rho for the clamp to join smoothly; outside the arc
the linearisation above wants sqrt(rho*r), and the two meet at rho == r,
where lam is r and the weight is 1 - so a fragment on the arc is bit-
identical to the rate-r form this replaces, and the calibration the NORM
factors carry is untouched. Against a numerically integrated perimeter the
whole emitter's worst error drops as well, on every geometry tested: 16.5 ->
9.8% on a 600x400 r=40, 37.3 -> 26.3% on a circle.

Cost is 1.03x of the neon pass at 1280x720, and - as the arc pedestal's note
in neon.frag warns - that includes the cornerRadius 0 path, which never
executes a line of this and still pays 1.026x for the register pressure.
Re-time both after touching it. An inversesqrt formulation that trades the
sqrt and the divide for two inversesqrts was measured and came out inside
the noise, so the readable form stays.

Returns (a, t1, t2, weight) for haloSegment / bloomSegment; the caller
multiplies the segment by .w. The coverage bake reads the same four numbers
to lay the arc's coverage along that line: arclength q from the +x end sits
at t1 + q / weight.

`u` is the direction of the arc point the arc is developed about, which
arcTangentSegment below picks; the bake also calls this with each of the two
fallback directions, behind the centre where the pick flips between them.
```

### The coverage table's layout, and why every read is a division

```text
--- The glow coverage table's layout (V21) ----------------------------
One table per PIECE of the emitter, because the coverage that scales a
piece's halo and bloom is that piece's own: its coverage over its own extent,
weighted by the layer's kernel at the fragment. V20's table was one per
PERIMETER, indexed by the foot's perimeter position, and convolved along a
straight line through the foot that ran on past the piece's ends - so near a
corner where a lit stretch met a dark one, each piece borrowed its
neighbour's coverage (V21 in docs/records/review-findings.md).

`tableLayout.x` texels across - the table's width - and four bands of
GLOW_COVER_ROWS rows down. Band b holds straight b at its left and corner b
at its right:

  straight   `tableLayout.y` overhang columns, the straight's own `inner`
             columns, `tableLayout.y` more: across, the fragment's projection
             along the straight -
             uniform over the piece and rational past each end; down, its
             distance a from the line, a / (a + kh), as V20's table had it. A
             straight's clipped extent follows from the projection, so two
             variables still describe it, and its table is symmetric about
             the line.
  corner     a guard texel, `tableLayout.z` overhang columns, the corner's own
             `tableLayout.w` - inner columns, `tableLayout.z` more, a guard: across, the
             fragment's direction from the arc's centre - uniform over the
             arc's own quadrant, then on either side of it to the diagonal
             behind the centre, where the two sides meet; down, its
             distance from the centre, the arc's inside in the top half and
             its outside in the bottom. Polar position determines everything
             arcTangentSegment returns, inside, outside and behind the centre
             alike, so two variables describe a corner too.

THE LAYOUT IS A PARAMETER (`tableLayout`, the uniform uGlowCoverLayout): .x the
columns - the texture's width, so the forward maps divide by the texture
they read - .y a straight's overhang columns past each end, .z a corner's
either side of its arc, and .w the columns a band's straight and corner
share, .x - 2 - 2 .y - 2 .z. NeonRenderer sizes the table per config and
stores the layout WITH it (GlowCoverLayout), so the bake and every read take
the same four numbers; all are whole columns.

`inner`, how many of a band's `tableLayout.w` columns its straight gets, is the
uniform uGlowCoverSplit (.x the vertical straights' bands, .y the
horizontal ones'), whole columns, set by NeonRenderer::GetGlowCoverSplit in
proportion to the straight's and the arc's lengths. It comes from the CPU
rather than from each shader's own arithmetic because the two shaders work
in different units, and a split that rounded differently in one of them
would read every texel of the band from the wrong place. So a circle's
corners get the columns its zero-length straights do not need, and a long
rect's straights get its small corners': at a fixed size, every piece gets
a column density in proportion to its length.

THE READ HAS TO BE CHEAP, AND THAT IS WHY EVERY MAP HERE IS A DIVISION.
neon.frag computes these coordinates for up to eight pieces, and at scale 1.0
the program also carries the gather loop, which makes it sensitive to the
size of everything else in it - including code that a frame never runs.
Measured on an AMD Radeon Pro 5300M, against the build before V21, on a fully
lit ring that skips every read: with the corner direction an atan, the
spacing past each end a log and the inside of the arc spaced by two more
logs, the whole neon pass was 1.16x slower - 1.163x on a SHARP-cornered ring,
which never enters the corner block at all - and stubbing the corner
coordinates out took it to 1.04x. So the direction is a diamond angle (one
division, see glowCoverDiamond), the spacing past the ends rational, and the
inside a ratio of square roots, which took it to ~1.08x; the rest came from
running neon.frag's corner block one arc at a time (addCornerPiece there).
The bake inverts the maps, where cost does not matter. Do not put an atan or
a log back in the forward maps without re-timing a fully lit ring at scale
1.0.

WHICH PROGRAM COMPILES WHICH HALF. The forward maps (where a piece's
coverage is READ) and their inverses (what each texel HOLDS) are compiled
only into the programs that call them, since this compiler builds every
function in a source whether main() reaches it or not: neon.frag takes the
forward half, the bake (NEON_GLOW_COVER_BAKE) the inverse half, and the
segment table's fill (NEON_GLOW_COVER_FILL), which decodes a texel of one
table and reads its value from another, both.
```

## `neon-blit.frag`

### Why the blit applies the cut and the cutoffs

```text
Pass 2b of the scaled neon path: bilinear composite of the reduced-resolution
neon FBO (premultiplied colour + coverage alpha) onto the backbuffer, over
the part of the frame outside the thin edge ring that pass 2c re-shades at
full resolution - and only where the glow can still be non-zero there: past
the cut, the cutoffs and the glow's own fade margin this shader would write
exactly 0, so NeonInputs::SetupRingGeometry, which builds both areas,
leaves those pixels out. The
opaque-mode silhouette is handled entirely by the black-rect fullscreen pass
drawn just before this blit in NeonRenderer::Render - the black quad's
analytic SDF anti-aliasing lands cleanly on rounded corners regardless of
softness, whereas the old per-fragment discard here stair-stepped at any
corner radius > 0.

THE ONE-SIDED CUT IS APPLIED HERE, not in neon.frag, whenever this pass runs
at all. That is the whole reason this shader knows anything about geometry.

neon.frag rasterises into a buffer at NeonConfig::resolutionScale and this
pass bilinearly upsamples it, so a cut made in there is a cut made in the
wrong units: each destination pixel is rebuilt from the 2x2 buffer texels
around it, and a texel whose centre is on the lit side contributes to
destination pixels 1/scale away in BOTH directions. Measured at scale 0.5,
glowSide OUTSIDE, softness 0, with the cut made in neon.frag at d = 0: the
destination pixel at d = -0.5 - on the DARK side of the line, over backdrop
an OpaqueMode fill never covers - came back at 59/255. At scale 0.25 the
same wash ran four destination pixels deep, 105 / 75 / 45 / 15 going inward
from the line.

No placement inside the buffer fixes that, because the buffer does not
contain a destination-resolution edge to place. This pass does: it runs
full-res on the caller's framebuffer, exactly like black-rect.frag, so
its pixel width here (sdRoundBoxFwidth) is one DESTINATION pixel and the cut lands where the direct
path puts it. Measured on the same scene after the move, first lit pixel
against the direct path's 239: scale 0.5 gives 237, scale 0.25 gives 230,
and the dark side is 0 at both.

The emission it cuts is real rather than reconstructed-from-black because
neon.frag culls BLIT_SIDE_GUARD_PX past the cut instead of at it, leaving a
lit guard band for the filter to rebuild the boundary from. See
neon-tuning.h. The hard step where that cull finally bites sits well inside
the region this mask zeroes, so it is never visible.

It also puts glowSideSoftness back on a destination-pixel footing, which is
what makes the feather scale-invariant. Sized in buffer px it lost its whole
bottom range: at scale 0.25 a softness of 0, 2 and 4 rendered BYTE-IDENTICAL,
because 4 px is one buffer texel there and the filter is wider than that.
The first lit pixel now reads 37 / 37 / 36 at softness 4 across scales
1.0 / 0.5 / 0.25, against 37 / 56 / 29 with the cut made in the gather and
everything else held here. That sequence is the point: it tracks neither the
scale nor the 4 px the caller asked for, it just wanders with where the
boundary falls between buffer texels.

THE INSIDE AND OUTSIDE CUTOFFS ARE APPLIED HERE TOO, for the same reason and
in the same way. They are edges as hard as the cut - softness 0 is legal -
and drawn into the buffer they were softened across a buffer texel and
snapped toward its grid. neon.frag now culls BLIT_CUTOFF_GUARD_PX past the end
of each ramp and leaves the ramps themselves to this pass.
```

### The blit's one branch

```text
GlowSide::BOTH pays nothing, and the branch that arranges that is safe
BECAUSE uGlowSide IS A UNIFORM: every invocation in the draw takes the
same side, helper invocations included, which is the "uniform control
flow" a derivative is allowed to sit inside. The rule it must not break
is a derivative under control flow that varies BETWEEN fragments.

Not the same shape as the early returns black-rect.frag's main() warns
about at length, and measured not to behave like them. Those sat ABOVE
the derivative and cost 35% on this driver whichever mode ran; this one
CONTAINS it, and skipping the block is a straight saving: scaled BOTH at
1920x1320 runs 1.255 ms branched against 1.396 ms with the SDF hoisted
unconditionally, which is back to what the pass cost before it grew a cut
at all. One-sided is unmoved either way. Re-measure BOTH as well as a
one-sided scene if this block is ever restructured.

The cutoffs join the same branch, on the same terms: whether a side is
live is a function of uniforms alone, so control flow stays uniform and
a config with neither a cut nor a cutoff - the default - still pays only
the texture read. A side is live when it is enabled AND glowSide does not
already cull it; neon.frag neutralises exactly that side (its band
distance block), because the cut subsumes it.
```

## `neon-gather.frag`

### Two loop bodies, one uniform branch

```text
TWO LOOP BODIES, ONE UNIFORM BRANCH, and the duplication is deliberate.

Row 1 of the emission table is the segment term, and neon-emission.frag
writes it as vec4(segSum, bellSum) over a loop bounded by uSegmentCount.
At uSegmentCount == 0 that loop does not execute, so the row is exactly
vec4(0.0) at every texel - and the two accumulations it feeds here are
provably no-ops. A config with no segments was therefore issuing one
texture read per sample per fragment to add zero: 128 of them, over a
quad that covers most of the viewport at the default glowRadius.

The branch has to be OUTSIDE the loop, not inside it. Gating the fetch
per iteration (`uSegmentCount > 0 ? texelFetch(...) : vec4(0.0)`) was
measured SLOWER than leaving the fetch alone - 4.52 ms against a 4.23 ms
baseline at 1920x1080 - because the per-iteration branch costs what the
fetch it skips cost. Hoisting it so each body is straight-line is what
actually pays: 1.46x on the whole neon layer, measured as an interleaved
A/B over seven rounds at two resolutions.

That was when this loop ran inline in every fragment. Re-measured once
it ran only here, on the gather's coarse grid (AMD Radeon Pro 5300M,
1920 x 1080): one body for both cases was still 0.88x on hue frames at
scale 1.0 (down to 0.72x on one scene) and 1.26x slower on a 40 x 24
rect, whose gather buffer is the largest - so keep both
(docs/design/neon-shader-cleanup-plan.md step 4).

The uSegmentCount > 0 body below is the original loop VERBATIM, which is
what makes a segmented config byte-identical by construction rather than
by measurement. The segment-less body drops exactly the two dead
accumulations and the fetch that fed them; segAcc and wsumSegW keep the
vec3(0.0) / 0.0 they were initialised with, which is what the deleted
adds would have left them holding. Verified 0 of 2073600 pixels changed
across six scenes - no segments, a plain segment, a segment with its own
stops, four arcs with stops, both cutoffs enabled, and resolutionScale
0.5.

Branching on a uniform is safe here for the same reason the lens flare's
uSpread guard is (see lens-flare.frag): the condition is uniform across
the draw, so control flow stays uniform. Nothing in either body takes a
derivative in any case - texelFetch has no LOD to compute.
```

## `black-rect.frag`

### No early return above the fill's derivative

```text
ONE straight-line path to a single write at the bottom: no early return
above the derivative, and no discard anywhere. Both of those are load
bearing, and each cost a separate measurement to learn.

NO EARLY RETURN. The NONE and ALL guards used to sit here as
`fragColor = ...; return;`, ahead of the derivative below. They read as
free - they branch on a uniform, so every lane in the draw takes the
same side - but the compiler does not get to assume that, and a
derivative downstream of a return it cannot prove uniform lands the
whole shader on a slower path. Measured at 3840x2160 on a fill covering
the surface: 0.29 ms before the returns were added, 0.41 ms with them,
0.26 ms once they moved back into the chain below. That is a ~35%
penalty paid by EVERY fragment in EVERY mode, to skip work in two modes
the CPU never dispatches (NONE is guarded caller-side, ALL is a
scissored glClear). Keep the guards where they are - folded into the
coverage chain, below the derivative - and if a new one is ever needed,
it goes there too, not up here.

NONE is not tested at all: it matches no arm of that chain, so it falls
through at coverage 0 and writes transparent black, which is the correct
no-op for this pass's blend.
```

### No discard in the fill

```text
No `if (coverage <= 0.0) discard;` here, and it is safe to leave out:
under this pass's glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA) a coverage
of 0 gives dst = 0 + dst * (1 - 0) = dst, so writing transparent black
is bit-exact with discarding - 333 offscreen scenes come back
byte-identical either way.

It buys nothing measurable HERE: restoring the discard and re-running
the 3840x2160 cases came back inside noise, because the ring in
NeonInputs::SetupFillGeometry already keeps most zero-coverage
fragments from being rasterised at all, and the cases it cannot bound
are the ones where coverage is 1 and the discard never fires anyway.
It is left out because a shader with no discard is the friendlier shape
for the Mali / Tizen targets, where discard defeats forward pixel kill -
UNVERIFIED on device, but it costs nothing to be on the right side of.
```

## `neon-fill-coverage.glsl`

### The fill's edge: an exact box filter

```text
The d == 0 edge is covered by an EXACT box filter, not a smoothstep.

For a straight edge with |grad d| = 1, a pixel whose centre sits at
signed distance d is covered by exactly clamp(0.5 - d/aa, 0, 1) - a ramp
ONE pixel wide, spanning d in [-aa/2, +aa/2]. smoothstep(-aa, aa, d)
spans TWO, so it shaded pixels that are wholly inside the shape.

That showed up as "the outermost 1 px is not black" whenever the
geometry ends on a pixel boundary - a 1920x1080 rect filling a 1920x1080
surface, i.e. the on-device fullscreen case. The outer pixel's centre is
at gl_FragCoord 0.5, so d = -0.5: half a pixel inside, hence fully
covered, but the doubled ramp returned 1 - smoothstep(-1, 1, -0.5)
= 0.844 and let 15.6% of the background through all the way round.
OUTSIDE had the mirror bug, tinting that same ring at 0.156 when it
should not touch the interior at all.

Normally invisible because the neon filament peaks at d = 0 and covers
that pixel - DebugConfig::opaqueOnly is what exposes it.

Linear, not smoothstep, on purpose: this IS the analytic coverage, and
it matches the "pixel-crisp" intent stated above. The cutoff boundaries
keep their smoothstep even though they are now the same width, because
there the ramp is an artistic feather that can run tens of px wide
(the cutoffs' softness), and a linear alpha ramp that wide shows Mach banding
at its ends. At the aa floor the two shapes differ by at most ~0.09
coverage on the single boundary pixel, which is not resolvable.
```

### The band boundaries, inside their arms

```text
The band boundaries are computed INSIDE the arms that read them, not
once above the chain. Each arm uses at most one of them - OUTSIDE never
looks at the inner boundary, INSIDE never at the outer - so hoisting
them made every OUTSIDE and INSIDE fragment pay for a distance it then
discarded. bandOuterDistance is the one that matters: at cornerRadius 0
it is a whole second sdRoundBox, length() and all, and cornerRadius 0 is
not an exotic setting.

MEASURED NOTHING, and that is worth writing down so nobody re-measures
it hoping otherwise. INSIDE at cornerRadius 0, cutoffs off, fill
isolated with debug.opaqueOnly, 3600x2126, min of 200 frames around
glFinish, three runs a side: 0.79 / 0.84 / 0.82 ms hoisted against
0.81 / 0.74 / 0.87 ms sunk. That is one distribution, not two - the
Apple GLSL compiler was already sinking the pure computation into the
arm that consumes it, exactly as a compiler is free to do.

Kept anyway, on two grounds and neither of them speed on this driver:
the source now says what it means, and this project's real target is a
Mali / Tizen compiler nobody here has measured. Also because this
shader has already been bitten once by trusting a compiler to do the
obvious thing with its control flow - see the 35% note at the top of
main(), which is why the guards below are arms rather than early
returns. Being explicit is free; assuming was not.

Note what did NOT move: `aa`, `inHalf`, `outHalf`, `edgeIn` and
`edgeOut` all stay above the chain, because `aa` comes from a derivative.
A derivative must not end up downstream of control flow the compiler
cannot prove uniform - that IS the 35% mistake documented at the top.
Only branch-free ALU moves down here; the derivative stays put.
```

## `spotlight-blit.frag`

### What the blit does for speed

```text
SpotlightRenderer's composite of its reduced-resolution buffer back over the
caller's framebuffer, below resolutionScale 1.0. Drawn with neon.vert over an
NDC quad at an identity uMVP, so vPos is NDC. The renderer's screen blend
(`dst + src * (1 - dst)`, colour and alpha) is still in force.

Its own program rather than blit.frag, because it does one thing more: it is
where the scaled path DITHERS. spotlight.frag dithers its own output at 1.0,
but on this path it writes a buffer the bilinear read below filters, and a
filtered read averages a per-texel dither into blotches - while an RGBA8
buffer has already rounded the dark tail into one-level plateaus that no
later noise can recover. So the buffer is half float and undithered, and the
noise goes on here, once per destination pixel, after the filter: the same
split the neon makes between the neon's reduced buffer and neon-blit.frag (R7).
The format list is ScaledTarget::DefaultFormats (buffer/scaled-target.h).

The same offset on colour and coverage, as spotlight.frag adds it - the
layer's alpha screens exactly as its colour does, so the two take the same
noise and the premultiplication is unchanged.

On a driver that will not render to half float the buffer falls back to
RGBA8 and spotlight.frag dithers into it as well (uDither 1); this pass
still dithers on top, which joins the plateaus' rounding to the target's.

TWO THINGS HERE ARE FOR SPEED, and both were measured, because this pass
covers the whole viewport and is the fixed cost that decides whether the
scale pays at all (AMD Radeon Pro 5300M, 1920 x 1080, one lamp at 0.25,
against the undithered blit):

  - the pixel position comes from vPos and uViewportSize, NOT gl_FragCoord.
    Reading gl_FragCoord in this pass alone cost +0.05 ms (1.29x the frame);
    the same noise from the interpolated position costs 1.06x. Same pixel
    centres to well under the noise's own precision.
  - an EMPTY texel writes an exact 0, not max(0 + noise, 0). The result is
    the same - under half a level screened onto anything rounds back to it -
    but a zero source is a write the blend can skip, and most of the
    viewport is empty.
```

## `lens-flare.frag`

### What differs from the reference shader

```text
Sun + hexagonal-aperture lens flare. Ported from the Shadertoy
https://www.shadertoy.com/view/Xlc3D2 - see the LICENSE NOTE below.

LICENSE NOTE
  Shadertoy shaders default to CC BY-NC-SA 3.0 when the author does not
  grant a more permissive licence in the source. The referenced shader
  contains no explicit licence, so this port inherits that restriction.
  If this library needs to ship in a commercial product, treat this file as
  a reference implementation and rewrite the elements you keep, OR obtain a
  permissive re-license from the original author. The prior version in git
  history (based on Shadertoy 4sX3Rs, explicit Unlicense) is safe to ship.

Structure (matches the reference so the visual reads the same):
  10x ghosts    - `circle()` called in a loop. Each iteration is a group of
                  {big pow-based ghost, ring, hex sprite} at a pseudo-random
                  distance / size along the sun axis. The distance and the
                  group's colour are read from uGhosts, which the renderer
                  bakes; the reference derived them here, per fragment.
                  Hex shape comes from regShape(N=6).
  sun rays+core - three layered terms on top of the ghosts, tinted by
                  uSunColor so the sun's temperature is controllable.
  post          - global exp() vignette away from the sun.

Cleanups vs the reference: dead sun() function removed, dead per-iteration
`circColor` params dropped (the function overrides them with a procedural
palette anyway), noise-texture reads replaced with hash so no atlas needed,
sky-gradient background removed (this renderer's single responsibility is
the flare itself - use a dedicated background renderer for atmosphere).

Three departures from the reference are performance, not looks. The
reference's hex distance went through atan(); it is a max of three dot
products instead. Its two compactly-supported ghost terms were evaluated at
every fragment; they are now gated on the exact radius outside which each is
zero. Both are value-preserving - see hexCoverage and circle below. And its
per-ghost distance and palette, pure functions of the ghost index and the
config, were re-derived in every fragment; they now arrive baked in uGhosts.
That last one shifts ghost placement in the third decimal, for the reason
the renderer's BakeGhostTable spells out. The ghost loop was 88% of this
shader's cost, and hexCoverage alone 43%.
```

### The hex sprite without an atan

```text
Hex aperture sprite. Returns anti-aliased *inside* coverage: 1 within the
hexagon, 0 outside, with the edge feathered over the pixel footprint of the
polygon distance.

The reference sliced the sprite out with `max(0.01 - regShape, 0)`, where
regShape was a 0.5..0.51 smoothstep. That threshold lands at the flat bottom
of the smoothstep, so the *visible* fill boundary was razor-thin (sub-pixel)
no matter how wide the smoothstep band was - it aliased into stair-steps,
and worse in the half-res optimized pass where a pixel spans ~2x the width.
Building coverage straight from the polygon distance with a pixel-sized
edge keeps the boundary ~1px wide at whatever resolution the pass runs at,
so the hex ghosts resolve cleanly at full and half res alike.

WHY THERE IS NO atan HERE
  The distance being measured is the hexagon's support function: p projected
  onto whichever of the six edge normals it lies nearest. The reference found
  that normal by angle - atan(p.x, p.y), snapped to the nearest multiple of
  2 PI / N, then cos(snapped - a) * length(p). But for a convex regular
  polygon the nearest normal is also the one with the LARGEST projection:
  every other normal sits further round, so its cosine is smaller. That makes
  the whole construction a plain max over the six dot products, with no
  transcendental in it. Opposite normals differ only in sign, so three
  abs()-ed dots cover all six.

  Same value to within float noise (max deviation 5e-6 over the plane, which
  is the reference's own 6.28319 truncation), at roughly a third of the cost.
  atan alone was ~43% of this shader.

HEX_AXIS_* are dir(k * 2 PI / 6 - 0.2) for k = 0, 1, 2, in the reference's
(sin, cos) convention and carrying its +0.2 radian aperture roll.
```

## `spotlight.frag`

### The spotlight's dither

```text
DITHER, and the reason this layer is the one that needs it.

Everything above is a smooth function, and every bit of that smoothness
is then thrown away by an 8-bit framebuffer. That is normally harmless
because a gradient crossing a step in a pixel or two quantises into an
edge nobody can see. The outer cone is the opposite case: it is the
flattest gradient in this library, crossing one step every 13 to 50 px
at default settings, so the rounding lays down a handful of very wide
bands - and because the cone's iso-contours are near-straight rays, the
band edges are long straight lines. THAT is what reads as a hard-edged
strip sitting on top of whatever is behind this layer, and it is not a
clipped strip, a seam, or a blend mode: it is the last few 1/255 steps
of the falloff, drawn exactly.

Half a step of noise, added BEFORE the framebuffer rounds, decorrelates
that rounding from the signal: a pixel near a band edge lands on either
side of it with a probability that follows the true value, so the edge
spreads across the whole width of the band and stops being an edge. The
noise itself is under one destination step and invisible.

Rectangular +/- half a step, not the triangular +/- one step a
convolution textbook would reach for, for one reason that matters here:
`fract` returns strictly under 1, so this offset is strictly under half
a step, and GL's round-to-nearest therefore cannot take a fragment the
falloff left at ZERO up to 1. This pass draws over a strip that is
mostly dark - the region behind the lamp, the corners the bloom disc
does not fill - and speckle across all of it would be a worse artefact
than the banding. Fragments that DO light up where an undithered pass
rounded them away are the ones carrying real sub-step signal, which is
exactly how the outermost band edge stops being an edge.

Same offset on all three channels and on the coverage, so the dither
moves the value and never the hue or the premultiplication.

vLocal, not vApp or gl_FragCoord: the lamp frame is a rotation plus a
translation of the framebuffer, so one fragment is one unit of it
whatever the lamp's angle, and the pattern is anchored to the lamp - it
travels WITH the beam under an animation instead of crawling across it,
and two overlapping beams dither independently rather than in lockstep.

Scaled by uDither, which is 0 on the scaled path's half-float buffer:
one fragment there is 1 / scale destination pixels, and the blit's
bilinear read would average this noise into blotches that wide. The blit
dithers instead (spotlight-blit.frag).
```
