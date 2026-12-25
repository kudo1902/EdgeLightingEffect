#include "renderer/neon/neon-rect-state.h"
#include "renderer/neon/neon-geometry.h"
#include "util/geometry-utils.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cstdint>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;
    }

    void NeonDetail::Mesh::Upload(const float *data, size_t floatCount)
    {
        if (MeshUploadIsRedundant(last, vertexArray.HoldsData(), data, floatCount))
        {
            count = static_cast<int>(floatCount / 2);
            return;
        }
        vertexArray.SetVertexData(data, floatCount * sizeof(float), GL_DYNAMIC_DRAW);
        stamp.Bump();
        last.assign(data, data + floatCount);
        count = static_cast<int>(floatCount / 2);
    }

    void NeonDetail::Mesh::Draw()
    {
        vertexArray.DrawArrays(GL_TRIANGLES, count);
    }

    NeonDetail::LazyBake::Decision NeonDetail::LazyBake::Decide(const glm::ivec2 &frameViewport,
                                                                    uint64_t frameGradientVersion, bool firstFrame,
                                                                    float frameIntensity, bool intensityMoving)
    {
        if (frameViewport != viewport || frameGradientVersion != gradientVersion)
        {
            viewport = frameViewport;
            gradientVersion = frameGradientVersion;
            Invalidate();
        }
        Decision decision;
        if (current)
        {
            decision.use = true;
            if (frameIntensity != intensity)
            {
                // Scaled while the intensity moves below the bake's - whose
                // quad covers this one's - and baked again, exactly, when it
                // climbs past it or stops anywhere else.
                if (intensityMoving && frameIntensity >= 0.0f && frameIntensity < intensity)
                {
                    decision.gain = frameIntensity / intensity;
                }
                else
                {
                    decision.bake = true;
                }
            }
        }
        else if (settled)
        {
            decision.bake = true;
            decision.use = true;
        }
        else if (firstFrame)
        {
            decision.bake = true;
        }
        else
        {
            settled = true;
        }
        return decision;
    }

    bool NeonRectState::glowCoverUnread(const InstanceConfig &config) const
    {
        return !bypasses(NeonBypass::GLOW_COVER_UNREAD) && IsGlowCoverUnread(config.neon.segmentBoosts, config);
    }

    glm::vec2 NeonRectState::frameCentre(const glm::ivec2 &viewport) const
    {
        const InstanceConfig &config = mCurrentConfig;
        return glm::vec2(config.geometry.position.x + config.geometry.width * 0.5f,
                         static_cast<float>(viewport.y) - config.geometry.position.y - config.geometry.height * 0.5f);
    }

    glm::mat4 NeonRectState::frameMVP(const glm::ivec2 &viewport) const
    {
        return glm::ortho(0.0f, static_cast<float>(viewport.x), 0.0f, static_cast<float>(viewport.y), -1.0f, 1.0f) *
               glm::translate(glm::mat4(1.0f), glm::vec3(frameCentre(viewport), 0.0f));
    }

    namespace NeonDetail
    {
        using namespace NeonGeometry;

        EdgeMaskValues GetEdgeMaskValues(float scale, const InstanceConfig &config)
        {
            EdgeMaskValues v;
            v.glowSide = static_cast<int>(config.neon.glowSide);
            v.glowSideSoftness = config.neon.glowSideSoftness * scale;
            v.insideCutoff = GetCutoffSize(config.neon.insideCutoff) * scale;
            v.insideCutoffSoftness = config.neon.insideCutoff.softness * scale;
            v.outsideCutoff = GetCutoffSize(config.neon.outsideCutoff) * scale;
            v.outsideCutoffSoftness = config.neon.outsideCutoff.softness * scale;
            return v;
        }
    }

    const PassKey &NeonRectState::makeEmissionKey(float huePhase, const InstanceConfig &config) const
    {
        // Exactly what DrawEmissionSlice uploads and binds. Add an input to that
        // pass and it belongs here, or the table goes stale whenever it moves.
        //
        // The hue phase is the whole of the shader's time, and does not move while
        // the hue rate is 0. Compared bitwise.
        PassKey &key = mKeyScratch.emission;
        key.Clear();
        key.Add(GetClampedNumSamples(config));
        key.Add(mGradientLUT.GetVersion());
        key.Add(mSegmentLUT.GetVersion());
        key.Add(mArcLUT.GetVersion());
        key.Add(mLightBlocks.segment.GetVersion());
        key.Add(mLightBlocks.arc.GetVersion());
        key.Add(huePhase);
        return key;
    }

    const PassKey &NeonRectState::makeTileKey(const NeonBatchBlockData &block, int self,
                                             const Framebuffer &atlas) const
    {
        // Everything RenderBatchTiles draws from. Add an input to that draw (or
        // to the two tile programs) and it belongs here, or a still crossing
        // keeps the light of the frame before the input moved.
        //
        // SHADOWING, as in makeShadeKey:
        //  - the viewport vs the centre and the boxes: it only places them.
        //  - a tile's offset vs the other tiles' boxes: NeonBatchTiles::Pack
        //    is a function of the whole set, so a rect whose own tiles held
        //    still is redrawn when another's moved them.
        //  - the atlas stamp vs a change of size: it also covers a release and
        //    a new context, which nothing else here would see.
        //  - on the field path, the ring field's layout vs its produced stamp
        //    (a layout change re-bakes the field).
        //  - on the shading path, the LUT and block versions vs the gather's
        //    stamp: what re-bakes the emission table redraws the gather.
        PassKey &key = mKeyScratch.tiles;
        key.Clear();
        key.Add(atlas.GetStamp());
        const int first = static_cast<int>(block.rects[self].tiles.x);
        const int count = static_cast<int>(block.rects[self].tiles.y);
        for (int i = first; i < first + count; ++i)
        {
            key.Add(block.tiles[i].box);
            key.Add(block.tiles[i].offset);
        }
        key.Add(frameCentre(mFrame.viewport));
        key.Add(mFrame.viewport);
        key.Add(mFrame.ringField.use ? 1 : 0);
        key.Add(mGather.produced.stamp);
        key.Add(mFrame.gatherUVFull.scale);
        key.Add(mFrame.gatherUVFull.offset);
        const InstanceConfig &config = mCurrentConfig;
        if (mFrame.ringField.use)
        {
            const RingFieldLayout &layout = mRingField.layout;
            key.Add(layout.origin);
            key.Add(layout.hole);
            key.Add(layout.rows);
            key.Add(mRingField.produced.stamp);
            key.Add(mFrame.ringField.gain);
            key.Add(config.neon.segmentBoosts.empty() ? 0 : 1);
            return key;
        }
        // The ring's shading: every uniform (the transform is per tile, and
        // the boxes and centre above stand for it), the textures and blocks by
        // version.
        makeShadeUniforms(glm::mat4(1.0f), 1.0f, mFrame.huePhase, mRingLimits, false, config).AppendTo(key);
        key.Add(mGradientLUT.GetVersion());
        key.Add(mSegmentLUT.GetVersion());
        key.Add(mArcLUT.GetVersion());
        key.Add(mLightBlocks.segment.GetVersion());
        key.Add(mLightBlocks.arc.GetVersion());
        key.Add(mGlowCover.produced.stamp);
        return key;
    }

    bool NeonRectState::isEmissionTableStale(float huePhase, const InstanceConfig &config) const
    {
        return !mEmission.cache.Hit(makeEmissionKey(huePhase, config), bypasses(NeonBypass::EMISSION));
    }

    const PassKey &NeonRectState::makeGatherKey(const InstanceConfig &config, int viewportWidth, int viewportHeight) const
    {
        // Exactly what RenderGatherPass uploads and binds, besides its projection
        // and its quad. Add an input to that pass and it belongs here.
        //
        // The viewport is NOT dead, although dropping it survived the gates: a
        // WIDTH-only change under a quad that crosses the right edge needs texels
        // the held buffer never drew, and no case there widens it so.
        const float scale = GetClampedResolutionScale(config);
        PassKey &key = mKeyScratch.gather;
        key.Clear();
        key.Add(mEmission.produced.stamp);
        key.Add(mLoopSamplesBlock.GetVersion());
        key.Add(GetClampedNumSamples(config));
        key.Add(scale);
        key.Add(glm::vec2(config.geometry.width * scale, config.geometry.height * scale));
        key.Add(GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale);
        key.Add(config.neon.segmentBoosts.empty() ? 1 : 2);
        key.Add(glm::ivec2(viewportWidth, viewportHeight));
        key.Add(glm::vec2(config.geometry.position.x + config.geometry.width * 0.5f,
                          static_cast<float>(viewportHeight) - config.geometry.position.y -
                              config.geometry.height * 0.5f));
        return key;
    }

    NeonShadeUniforms NeonRectState::makeShadeUniforms(const glm::mat4 &mvp, float scale, float huePhase,
                                                      const ShadeLimits &limits, bool blitOwnsCut,
                                                      const InstanceConfig &config) const
    {
        // Every pixel-valued uniform here is multiplied by `scale` (1.0 for the
        // edge ring); the shader converts neon-tuning.h's full-res px constants
        // with uResolutionScale.
        NeonShadeUniforms u;
        u.mvp = mvp;
        u.rectSize = glm::vec2(config.geometry.width * scale, config.geometry.height * scale);
        u.cornerRadius = GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale;
        u.resolutionScale = scale;
        u.blitOwnsCut = blitOwnsCut ? 1 : 0;
        u.lineWidth = config.neon.lineWidth * scale;
        u.filamentFalloff = config.neon.filamentFalloff;
        u.intensity = config.neon.intensity;
        u.huePhase = huePhase;
        u.glowRadius = config.neon.glowRadius * scale;
        u.bloomStrength = config.neon.bloomStrength;
        const EdgeMaskValues edge = GetEdgeMaskValues(scale, config);
        u.glowSide = edge.glowSide;
        u.glowSideSoftness = edge.glowSideSoftness;
        u.insideCutoff = edge.insideCutoff;
        u.insideCutoffSoftness = edge.insideCutoffSoftness;
        u.outsideCutoff = edge.outsideCutoff;
        u.outsideCutoffSoftness = edge.outsideCutoffSoftness;
        u.winding = static_cast<int>(config.geometry.winding);
        // NeonBypass::PERIMETER_UNREAD / GLOW_COVER_UNREAD: the shader walks the
        // pieces / reads the table as for any partly lit ring.
        u.perimeterUnread = (!bypasses(NeonBypass::PERIMETER_UNREAD) &&
                             IsPerimeterUnread(config.neon.segmentBoosts, config, mGradientLUT.IsOpaque()))
                                ? 1
                                : 0;
        u.uniformCover = glowCoverUnread(config) ? 1 : 0;
        // The layout and split the table was baked with, never the config's
        // own: see GlowCoverLayout.
        u.glowCoverLayout = mGlowCover.layout.AsUniform();
        u.glowCoverSplit = mGlowCover.split;
        u.quadMargin = limits.quadMargin;
        u.cornerSkip = limits.cornerSkip;
        return u;
    }

    const PassKey &NeonRectState::makeFieldKey(float scale, const InstanceConfig &config) const
    {
        // Pass 1f's uniforms with everything the field is NOT a function of zeroed:
        // the hue phase, the intensity (served as a gain), and what the intensity
        // moves - the glow quad's margin, the corner skip and the region. A field
        // baked at I0 serves every lower intensity, whose quad lies inside its own.
        // What those bounds are computed FROM is a uniform or a light block, so a
        // change there moves the key. The mesh stamp moves with the intensity, so
        // the rect's position stands for the field's texel grid.
        NeonShadeUniforms u = makeShadeUniforms(glm::mat4(1.0f), scale, 0.0f, ShadeLimits{}, true, config);
        u.intensity = 0.0f;
        u.glowCoverLayout = glm::vec4(0.0f);
        u.glowCoverSplit = glm::vec2(0.0f);
        PassKey &key = mKeyScratch.field;
        key.Clear();
        u.AppendTo(key);
        appendFieldInputs(key, config);
        return key;
    }

    void NeonRectState::appendFieldInputs(PassKey &key, const InstanceConfig &config) const
    {
        // The rule: a field key holds EVERYTHING the bake reads except the hue
        // phase and the intensity, or says here where another input shadows it.
        // The bake (neon-field-bake.frag) reads:
        //  - the shade uniforms: in the callers, through makeShadeUniforms;
        //  - uSegmentLUT, uArcLUT and the two light blocks: by version, below
        //    (the gradient ring's version is LazyBake::Decide's own);
        //  - the glow coverage table: a function of the arcs, segments, shape,
        //    winding and glow radius, all of which are the blocks and uniforms
        //    above, so its re-bakes move nothing the key lacks. Its layout and
        //    split are zeroed by the callers (a re-layout re-bakes the same
        //    function);
        //  - the gather buffer's coverage channels (the hues are the bake's
        //    constants), which are a function of the sample walk: the count
        //    and the sample block, below, plus the shape and centre (uniforms
        //    and the position), the arc / segment tables above and the
        //    emission table, whose own inputs are those tables, the blocks, the
        //    gradient ring and the count - the table's PRODUCED STAMP is not
        //    usable, since it moves on every hue frame, which is exactly the
        //    frame the field exists to serve - and the segment attachment's
        //    presence.
        key.Add(config.geometry.position);
        key.Add(GetClampedNumSamples(config));
        key.Add(mLoopSamplesBlock.GetVersion());
        key.Add(config.neon.segmentBoosts.empty() ? 1 : 2);
        key.Add(mSegmentLUT.GetVersion());
        key.Add(mArcLUT.GetVersion());
        key.Add(mLightBlocks.segment.GetVersion());
        key.Add(mLightBlocks.arc.GetVersion());
    }

    const PassKey &NeonRectState::makeRingFieldKey(const RingFieldLayout &layout, const InstanceConfig &config) const
    {
        // As makeFieldKey, at full resolution.
        NeonShadeUniforms u = makeShadeUniforms(glm::mat4(1.0f), 1.0f, 0.0f, ShadeLimits{}, false, config);
        u.intensity = 0.0f;
        u.glowCoverLayout = glm::vec4(0.0f);
        u.glowCoverSplit = glm::vec2(0.0f);
        PassKey &key = mKeyScratch.ringField;
        key.Clear();
        u.AppendTo(key);
        appendFieldInputs(key, config);
        key.Add(layout.origin);
        key.Add(layout.size);
        key.Add(layout.hole);
        key.Add(layout.rows);
        key.Add(layout.atlas);
        return key;
    }

    const PassKey &NeonRectState::makeShadeKey(const glm::mat4 &mvp, float scale, float huePhase, const ReducedLayout &layout,
                                       const glm::ivec4 &window, const UVMap &gatherUV, const glm::ivec2 &viewport,
                                       const InstanceConfig &config) const
    {
        // Everything RenderShadePass uploads, binds and writes. Add an input to
        // that pass and it belongs here (a uniform, through NeonShadeUniforms),
        // or pass 1b is skipped on a frame that input alone moved.
        //
        // SHADOWING - several inputs below are covered by another one, which
        // is why a mutation that drops any ONE of them survives the gates.
        // Keep them: they are the safety margin, and dropping two that cover
        // each other together is caught only by a case that moves exactly one
        // (dropping the whole uniform list AND the mesh stamp together was
        // killed). The pairs:
        //  - the uniforms vs the mesh stamp: bloom, line width, filament
        //    falloff, intensity, glow radius, winding, glow side and the
        //    cutoffs all rebuild the glow quad (geometryDirty), which bumps
        //    mGlowMesh.stamp; the stamp covers them and the uniforms cover
        //    the ones that do not (hue phase, mvp, the gather's UV).
        //  - the three LUT and two block versions vs the emission table: a
        //    change to any of them makes isEmissionTableStale true, which the
        //    reuse test (RenderOffscreen) refuses before this key is asked.
        //  - the gather stamp and gather UV vs the gather's own prediction in
        //    that reuse test (the gather must hold) - the stamp names what was
        //    drawn, the prediction what is about to be.
        //  - the coverage table's stamp vs glowCoverStale, likewise.
        //  - mScaled's id and version vs the gather buffer's IsValid: a release
        //    ends both.
        //  - glow side softness and the outside cutoff's softness are dead for
        //    pass 1b (the blit owns the cut), so they move nothing alone.
        PassKey &key = mKeyScratch.shade;
        key.Clear();
        makeShadeUniforms(mvp, scale, huePhase, mGlowLimits, true, config).AppendTo(key);
        key.Add(gatherUV.scale);
        key.Add(gatherUV.offset);
        // The textures and blocks it reads, by version: a LUT re-baked by a
        // cross-fade moves no config field.
        key.Add(mGradientLUT.GetVersion());
        key.Add(mSegmentLUT.GetVersion());
        key.Add(mArcLUT.GetVersion());
        key.Add(mLightBlocks.segment.GetVersion());
        key.Add(mLightBlocks.arc.GetVersion());
        key.Add(mLoopSamplesBlock.GetVersion());
        key.Add(mGlowCover.produced.stamp);
        key.Add(mGather.produced.stamp);
        // The quad it draws (the hole, the margin, the bounds all go through
        // SetupGeometry's upload) and the window of the buffer it writes.
        key.Add(mGlowMesh.stamp);
        key.Add(window);
        key.Add(layout.origin);
        key.Add(layout.texels);
        key.Add(layout.grid);
        key.Add(viewport);
        // The buffer it writes: a release (the layer switched off) holds
        // nothing, which no config comparison would see.
        key.Add(mScaled->GetId());
        key.Add(mScaled->GetVersion());
        key.Add(mLinearWanted ? 1 : 0); // uLinearOut: linear emission, not tone-mapped
        return key;
    }
}
