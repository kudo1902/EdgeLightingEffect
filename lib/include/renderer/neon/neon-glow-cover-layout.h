#ifndef _NEON_GLOW_COVER_LAYOUT_H_
#define _NEON_GLOW_COVER_LAYOUT_H_

// The glow coverage table's layout, piece spans and dirty-piece masks, lifted
// out of neon-instance.cpp. Pure CPU code, no GL calls.
//
// One include for the three parts, split by role on 2026-12-24: include a part
// directly where only that part is needed.

#include "renderer/neon/neon-glow-cover-table.h"
#include "renderer/neon/neon-glow-cover-pieces.h"
#include "renderer/neon/neon-glow-cover-dirty.h"

#endif // _NEON_GLOW_COVER_LAYOUT_H_
