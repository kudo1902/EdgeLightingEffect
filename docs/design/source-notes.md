# Source notes

Why a few blocks of the renderers' sources are written the way they are: the
measurements, the rejected alternatives and the longer arguments behind
them. The source keeps, at each block, the rule and what must change with
it, and names the section here in a `Notes:` line.

Moved verbatim out of `lib/src/` on 2026-12-25, the way
[tuning-notes.md](tuning-notes.md) was moved out of the tuning headers: each
section below is the comment as it stood, so it keeps that comment's wording
and its dated measurements. The source is the truth for what the code does;
this is the record of why. Only the comments that held something recorded
nowhere else are here; the rest were shortened in place, and git has the
old text (`git log -p -- lib/src`).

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

## `renderer/neon/neon-inputs-geometry.cpp`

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
