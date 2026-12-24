// NeonInstance's lazy builders: the programs and buffers a frame builds on
// first use (the coverage fill, the two fields' programs, the coverage
// tables), called from the stages in neon-instance-prepare.cpp.

#include "renderer/neon/neon-instance.h"
#include "renderer/neon/neon-inputs.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-formats.h"
#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-rect-block.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/mesh-upload.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "animation/clock.h"
#include "buffer/format-tier-walk.h"
#include "util/geometry-utils.h"
#include "shaders.h"
#include "util/log-util.h"
#include "gl/gl-utils.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <cstdint>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;
    }

    bool NeonInstance::ensureGlowCoverFillProgram()
    {
        // Only for segments that get a table of their own. A fill that will
        // not build is no reason to draw no glow: the segments go back into
        // the main table's bake, for good, and that path needs nothing more.
        if (mGlowCover.segWantedDirect)
        {
            return true;
        }
        if (!mPrograms.EnsureGlowCoverFillProgram())
        {
            mGlowCover.fillUnavailable = true;
            mGlowCover.segWantedDirect = true;
            // The table may exist from an earlier frame (the fill failed on
            // a later one, I130): nothing reads it from here on, so give it
            // back now rather than at the next config change. Offscreen
            // phase only - this is not called from the caller-target run.
            mGlowCover.segBuffer.Release();
        }
        return true;
    }

    bool NeonInstance::ensureFieldPrograms()
    {
        if (!mPrograms.EnsureFieldPrograms())
        {
            mGlowField.schedule.unavailable = true;
            return false;
        }
        return true;
    }

    bool NeonInstance::ensureRingFieldPrograms()
    {
        if (!ensureFieldPrograms())
        {
            mRingField.schedule.unavailable = true;
            return false;
        }
        if (!mPrograms.EnsureRingFieldCompositeProgram())
        {
            mRingField.schedule.unavailable = true;
            return false;
        }
        return true;
    }

    bool NeonInstance::ensureGlowCoverBuffer(bool segments)
    {
        // A live buffer is kept while it can hold this config: this runs every
        // frame a partly lit ring draws. It cannot when segments have appeared
        // on a two-channel table, which has nowhere to put them. The other way
        // round keeps what it has: a four-channel table with no segments reads
        // its .b / .a as zeros like a two-channel one, and dropping back to two
        // would reallocate the table every time a transient segment came and
        // went - so a reallocation for any reason keeps four channels too.
        //
        // Nor when the width the config wants (mGlowCover.wantedWidth,
        // GetGlowCoverWidth) is MORE than it has, or at least two
        // GLOW_COVER_WIDTH_STEPs less. Between the two the wider table stays
        // and is used as it is - more interior columns than needed, which is
        // correct and costs a little more bake - so a resizing rect, or a glow
        // radius that oscillates, does not reallocate it every frame.
        auto widthHolds = [](int wanted, int width)
        { return wanted <= width && wanted > width - 2 * int(GLOW_COVER_WIDTH_STEP); };
        bool fourChannel = segments;
        bool mainHolds = false;
        if (mGlowCover.buffer.IsValid())
        {
            const GLint format = mGlowCover.buffer.GetInternalFormat();
            const bool twoChannel = (format == GL_RG16F || format == GL_RG8);
            mainHolds = (!segments || !twoChannel) && widthHolds(mGlowCover.wantedWidth, mGlowCover.layout.width);
            fourChannel = segments || !twoChannel;
        }
        if (!mainHolds)
        {
            const GlowCoverLayout layout = MakeGlowCoverLayout(mGlowCover.wantedWidth);

            // Over GLOW_COVER_FORMATS (or its RG twin), with a linear filter:
            // the consumer interpolates between neighbouring positions round
            // each piece. Resumed from mGlowCover.format, because this buffer
            // is released with the layer and when it goes unread, and cannot
            // record a refused format in its own attachment. One tier holds
            // for both lists: a row's index is its precision in either.
            const TargetFormat *formats = fourChannel ? GLOW_COVER_FORMATS : GLOW_COVER_FORMATS_RG;
            if (!ResizeInBestFormat(mGlowCover.buffer, formats, std::size(GLOW_COVER_FORMATS), mGlowCover.format,
                                    layout.width, GLOW_COVER_HEIGHT, GL_LINEAR, 1, "glow coverage",
                                    "The halo and bloom coverage will be stored at 8 bits."))
            {
                return false;
            }
            // The layout the bake and every read take from now on - set with
            // the allocation, since its width IS the texture's.
            mGlowCover.layout = layout;
            // Undefined texels until a bake writes them - whatever the flag
            // said about the buffer this one replaces. In the segment table's
            // mode the segment pieces' fill has to run again too, which the
            // segment mask does.
            mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }

        // The segments: baked into the main table directly, or into a table
        // of their own and copied in. Either way, a change of mode re-bakes
        // every segment piece: the main table's .b / .a hold the other mode's
        // values until then.
        const bool direct = !segments || mGlowCover.segWantedDirect;
        if (direct != mGlowCover.segDirect)
        {
            mGlowCover.segDirect = direct;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }
        if (direct)
        {
            return true;
        }
        if (mGlowCover.segBuffer.IsValid() && widthHolds(mGlowCover.segWantedWidth, mGlowCover.segLayout.width))
        {
            return true;
        }
        // Two channels, a precision tier of its own (I116): a refused RG16F
        // here must not send the main table's next allocation to RGBA8. Should it fail, the
        // segments go back into the main table, which needs nothing more.
        const GlowCoverLayout segLayout = MakeGlowCoverSegmentLayout(mGlowCover.segWantedWidth);
        if (!ResizeInBestFormat(mGlowCover.segBuffer, GLOW_COVER_FORMATS_RG, std::size(GLOW_COVER_FORMATS_RG),
                                mGlowCover.segFormat, segLayout.width, GLOW_COVER_HEIGHT, GL_LINEAR, 1,
                                "segment coverage", "The segments' coverage will be stored at 8 bits."))
        {
            mGlowCover.fillUnavailable = true;
            mGlowCover.segWantedDirect = true;
            mGlowCover.segDirect = true;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
            return true;
        }
        mGlowCover.segLayout = segLayout;
        mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        return true;
    }
}
