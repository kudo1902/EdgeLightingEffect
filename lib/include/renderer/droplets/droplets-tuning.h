#ifndef _EDGE_LIGHTING_DROPLETS_TUNING_H_
#define _EDGE_LIGHTING_DROPLETS_TUNING_H_

// ---------------------------------------------------------------------------
// Droplet band constants, shared by droplets.frag and the C++ renderer (which
// sizes the band's draw ring). Only constants both sides need; the field's own
// look constants stay in droplets.frag. Plain #defines; ASCII only. Notes:
// docs/design/tuning-notes.md, "Droplets".
// ---------------------------------------------------------------------------

// clang-format off

/// How far past each band boundary the shader still shades, in band widths.
///
/// The band coordinate runs 0 at the inner boundary to 1 at the outer, and
/// droplets.frag's early bail keeps [-GUARD, 1 + GUARD] rather than [0, 1]:
/// BandFade needs a drop's neighbourhood, not just the drop, to fade a whole
/// drop by where its centre sits.
///
/// This is the OUTER bound on anything the pass can write, which is exactly
/// what the renderer's draw quad has to clear - so the two read it from here.
/// Widen the bail without widening this and the quad clips the band's outer
/// edge into a straight line along all four sides.
#define DROPLET_BAND_GUARD 0.25

/// uDropTime = clock time * DROPLET_TIME_SCALE * DropletsConfig::speed, wrapped
/// on the CPU, in double, into [0, DROPLET_TIME_PERIOD), so a float time never
/// loses the frame step. The wrap is seamless only because the period scrolls
/// both layers by a WHOLE number of cell rows and the shader hashes the row
/// modulo DROPLET_HASH_ROWS = 0.75 * 2 * DROPLET_TIME_PERIOD: change the three
/// only together. Notes: "Droplet time period".
#define DROPLET_TIME_SCALE 0.2
#define DROPLET_TIME_PERIOD 2048.0
#define DROPLET_HASH_ROWS 3072.0 // 0.75 * 2 * DROPLET_TIME_PERIOD

// clang-format on

#endif // _EDGE_LIGHTING_DROPLETS_TUNING_H_
