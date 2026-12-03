#ifndef _EDGE_LIGHTING_NEON_RENDERER_H_
#define _EDGE_LIGHTING_NEON_RENDERER_H_

#include "renderer/base-renderer.h"
#include "renderer/neon-instance.h"
#include "renderer/neon-programs.h"
#include <cstdint>
#include <memory>
#include <vector>

namespace EdgeLighting
{
    /// The neon layer: the frame loop over one or more neon rects, and what
    /// does not depend on a rect.
    ///
    /// What one rect is - its tables, buffers, meshes, skip keys and passes,
    /// and the whole account of how its glow is drawn - lives in
    /// @ref NeonInstance, whose class documentation is the one to read. This
    /// class owns what every rect shares:
    ///   - @ref NeonPrograms - the eleven programs, the record of which failed
    ///     to build, and the NDC quad: built once, on first use, and handed to
    ///     each instance by reference;
    ///   - the instances themselves, one per rect of @ref NeonConfig::rects
    ///     (at most @ref MAX_NEON_RECTS; always at least one, which is
    ///     disabled while @c rects is empty - D10), created and released here as the count
    ///     changes - rect @c i is instance @c i, its identity being its index
    ///     - and destroyed before the programs they draw with;
    ///   - the neon's shared buffer registration
    ///     (@ref SharedBufferId::NEON), which is instance 0's reduced buffer;
    ///   - the verification bypass mask (@ref SetBypass), forwarded to every
    ///     instance.
    ///
    /// Every @ref BaseRenderer entry point forwards to the instances in order,
    /// with the effect's own two-phase frame unchanged: every instance's
    /// @ref RenderOffscreen before any instance's @ref Render. In
    /// @ref Render the rects are drawn back to front - index 0 first - each
    /// its fill, blit and ring, premultiplied over what is already there, so a
    /// rect is a complete glow composited over the ones behind it.
    ///
    /// The renderer is where the whole @ref Config is narrowed to what an
    /// instance may read: @ref OnConfigChanged hands each instance its own
    /// @ref NeonRectConfig (geometry included) and the layer-wide inputs
    /// (@ref NeonLayerInputs: the layer switch, the resolution scale, the
    /// debug opaque-only flag), nothing else. There is no config validation
    /// layer in the library, so the cap on the rect count is applied here:
    /// rects past @ref MAX_NEON_RECTS are ignored and the clamp is logged
    /// once per change of the configured count.
    ///
    /// The shared buffer (@ref SharedBufferId::NEON) is instance 0's reduced
    /// buffer, so it holds the FIRST rect only - and is not ready while that
    /// rect is disabled, whatever the others are doing - until the combine
    /// pass of the plan's step 3.
    ///
    /// Debug overlays (LUT strip, colour-stop markers) are NOT here - they are
    /// a separate layer, @ref DebugRenderer, driven by @ref DebugConfig.
    class NeonRenderer : public BaseRenderer
    {
    public:
        /// Creates the instances - and with them the GL objects their meshes,
        /// uniform buffers and LUT textures need - so a GL context must be
        /// current. Builds no program and allocates no buffer: see
        /// @ref Initialize.
        NeonRenderer();
        /// Gives the shared buffer's slot back, then releases every GL object
        /// through the RAII wrappers; the context they were created in must be
        /// current. A reader that still holds the buffer finds it not ready,
        /// never dangling.
        virtual ~NeonRenderer();

        /// Builds the one program every frame uses (the emission pre-pass),
        /// initialises each instance (the emission table, the meshes' vertex
        /// format, the CPU-side inputs and geometry from the config the last
        /// @ref OnConfigChanged stored), uploads the NDC quad and claims
        /// @ref SharedBufferId::NEON for instance 0's reduced buffer in the
        /// effect's registry. Refused (a second neon in one effect), the
        /// buffer stays the instance's own.
        ///
        /// Every other program is built on the first frame that needs it, so
        /// a @c neon.frag that fails to compile does not fail this call: the
        /// frame then draws the fill alone (see @ref NeonPrograms).
        /// @return false if the emission program fails to build, or no format
        ///         for an emission table allocates.
        virtual bool Initialize() override;

        /// Per-frame bookkeeping, before @ref Render, for every instance; see
        /// @ref NeonInstance::Update.
        virtual void Update(float deltaTime, double time, const Config &config) override;

        /// Phase 1 of the neon's frame, for every instance; see
        /// @ref NeonInstance::RenderOffscreen. Restores the framebuffer and
        /// viewport it was handed, and returns with @c GL_BLEND on and
        /// @c GL_SRC_ALPHA, @c GL_ONE_MINUS_SRC_ALPHA.
        virtual void RenderOffscreen(int viewportWidth, int viewportHeight, double time,
                                     const Config &config) override;

        /// Phase 2 of the neon's frame, onto the caller's framebuffer,
        /// premultiplied over, for every instance; see
        /// @ref NeonInstance::Render for the passes and the GL state the host
        /// has to supply.
        virtual void Render(int viewportWidth, int viewportHeight, double time, const Config &config) override;

        /// The composited configuration changed. Creates or releases instances
        /// to match the configured rect count (a new one is initialised at
        /// once if the renderer is), then hands every instance its own pair
        /// and the layer inputs; each records what moved and rebuilds only
        /// what that feeds - see @ref NeonInstance::OnConfigChanged. Can run
        /// before @ref Initialize.
        virtual void OnConfigChanged(const Config &config) override;

        /// @return @ref RendererLayer::NEON.
        virtual RendererLayer GetLayer() const override { return RendererLayer::NEON; }

        /// Bypass the skips and reuses @p mask names (bits of @ref NeonBypass)
        /// from the next frame on, in every instance - a verification hook;
        /// see @ref NeonBypass. @ref NeonBypass::REBUILD acts in
        /// @ref OnConfigChanged, so on the next config change.
        void SetBypass(uint32_t mask);
        /// @return The mask @ref SetBypass last set; 0 by default.
        uint32_t GetBypass() const { return mBypass; }

    private:
        // --- Shared by every rect --------------------------------------------
        /// The programs and the NDC quad every instance draws with. Declared
        /// BEFORE the instances, which hold a reference to it and so must be
        /// destroyed first.
        NeonPrograms mPrograms;

        /// The skips and reuses to bypass - see @ref NeonBypass. 0 outside
        /// tools/neon-scale-check. Kept here for @ref GetBypass; each instance
        /// holds the same value.
        uint32_t mBypass = 0;

        /// The effect's registry accepted instance 0's reduced buffer as
        /// SharedBufferId::NEON, so the destructor gives the slot back.
        bool mScaledShared = false;

        /// @ref Initialize has succeeded: an instance created after it is
        /// initialised on creation.
        bool mInitialized = false;

        /// The rect count the host last configured, so the clamp to
        /// @ref MAX_NEON_RECTS logs once per change rather than per call.
        int mLoggedRectCount = 0;

        /// Bring @c mInstances to @p count, creating or releasing at the end.
        /// A created instance is handed its config first (so its first
        /// @c Initialize builds from it) and initialised if the renderer is.
        void resizeInstances(const Config &config, int count);

        // --- One per rect ------------------------------------------------------
        /// The rects, in z-order - index 0 is the backmost. Never empty:
        /// instance 0 is the first rect, the whole of the old single-rect
        /// renderer. Owned through @c unique_ptr because an instance holds a
        /// reference to @c mPrograms and move-only GL members, so it is
        /// neither copyable nor assignable, and a container of them must not
        /// move them as it grows.
        std::vector<std::unique_ptr<NeonInstance>> mInstances;
    };
}

#endif
