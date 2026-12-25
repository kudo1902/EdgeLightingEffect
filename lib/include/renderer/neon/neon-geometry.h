#ifndef _NEON_GEOMETRY_H_
#define _NEON_GEOMETRY_H_

// The neon's pure CPU helpers: bounds and extents, regions and UV maps,
// annuli, eligibility predicates and the uniform blocks' CPU mirrors. No GL, so
// a CPU test can hold them.
//
// One include for the family. Include a part directly where only that part is
// needed.

#include "renderer/neon/neon-geometry-base.h"
#include "renderer/neon/neon-geometry-blocks.h"
#include "renderer/neon/neon-geometry-reach.h"
#include "renderer/neon/neon-geometry-bounds.h"
#include "renderer/neon/neon-geometry-regions.h"
#include "renderer/neon/neon-geometry-annulus.h"
#include "renderer/neon/neon-geometry-predicates.h"

#endif // _NEON_GEOMETRY_H_
