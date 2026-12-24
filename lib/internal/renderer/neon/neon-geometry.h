#ifndef _NEON_GEOMETRY_H_
#define _NEON_GEOMETRY_H_

// The neon's pure CPU helpers, lifted out of neon-instance.cpp: bounds,
// extents, reach / margin / skip derivations, regions, windows, UV maps,
// annulus helpers, eligibility predicates and the uniform blocks' CPU mirrors.
// No GL calls, so they can be tested without a context.
//
// One include for the whole family, split by role on 2026-12-24 (it had grown
// to 1473 lines): include a part directly where only that part is needed.

#include "renderer/neon/neon-geometry-base.h"
#include "renderer/neon/neon-geometry-blocks.h"
#include "renderer/neon/neon-geometry-reach.h"
#include "renderer/neon/neon-geometry-bounds.h"
#include "renderer/neon/neon-geometry-regions.h"
#include "renderer/neon/neon-geometry-annulus.h"
#include "renderer/neon/neon-geometry-predicates.h"

#endif // _NEON_GEOMETRY_H_
