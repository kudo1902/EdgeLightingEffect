#ifndef _EDGE_LIGHTING_LENS_FLARE_KEY_H_
#define _EDGE_LIGHTING_LENS_FLARE_KEY_H_

#include "config/config.h"
#include "gl/pass-key.h"

namespace EdgeLighting
{
    /// Append every field of @p flare to @p key, one by one in declaration
    /// order. LensFlareConfig has padding, so it cannot be added as one value;
    /// this is the list that stands in for the config's table-derived
    /// operator==, which the flare's scaled-buffer reuse used to compare.
    ///
    /// GL-free so a CPU test can hold it to the field table
    /// (tests/lens-flare-key-test.cpp: every leaf the table lists under
    /// lensFlare must move the key). A field added to LensFlareConfig belongs
    /// here, or a frame that moved only it reuses a stale buffer.
    inline void AppendLensFlareConfig(PassKey &key, const LensFlareConfig &flare)
    {
        key.Add(flare.enable);
        key.Add(flare.perimeterPosition);
        key.Add(flare.perimeterOffset);
        key.Add(flare.size);
        key.Add(flare.color);
        key.Add(flare.intensity);
        key.Add(flare.spread);
        key.Add(flare.ghostSpacing);
        key.Add(flare.ghostSize);
        key.Add(flare.ghostOffset);
        key.Add(flare.ghostColor);
        key.Add(flare.ghostTint);
        key.Add(flare.flareCenter);
        key.Add(flare.rayDensity);
        key.Add(flare.rotationRate);
        key.Add(flare.resolutionScale);
        key.Add(flare.followShape);
    }
}

#endif // _EDGE_LIGHTING_LENS_FLARE_KEY_H_
