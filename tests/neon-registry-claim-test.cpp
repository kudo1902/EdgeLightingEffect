// I121 follow-up: a neon the host keeps after its first effect died, and adds
// to a second effect, claims SharedBufferId::NEON in the SECOND effect's
// registry. CPU only: the claim is NeonRenderer::ClaimSharedSlot, the registry
// step of Initialize, called directly (the rest of Initialize compiles shaders).
#include "core/edge-lighting.h"
#include "buffer/shared-buffer-registry.h"
#include "renderer/base-renderer.h"
#include "renderer/neon/neon-renderer.h"
#include "renderer/renderer-registry.h"

#include <gtest/gtest.h>
#include <memory>

using namespace EdgeLighting;

namespace
{
    /// A reader: finds the neon's buffer in the registry its effect gave it.
    class ReaderProbe : public BaseRenderer
    {
    public:
        explicit ReaderProbe(RendererId id) : mId(id) {}
        bool Initialize() override { return true; }
        void Update(const FrameContext &) override {}
        void Render(const FrameContext &) override {}
        void OnConfigChanged(const Config &) override {}
        RendererId GetRendererId() const override { return mId; }
        bool FindsNeon() const
        {
            return GetSharedBufferRegistry() && GetSharedBufferRegistry()->Find(SharedBufferId::NEON) != nullptr;
        }

    private:
        RendererId mId;
    };

    RendererId ReaderId()
    {
        RendererRegistry &registry = RendererRegistry::Instance();
        const RendererId found = registry.Find("neon-claim-reader");
        return found != RendererId::NONE ? found : registry.AllocateId("neon-claim-reader");
    }
}

TEST(NeonRegistryClaimTest, ANeonMovedToASecondEffectClaimsTheNewRegistry)
{
    auto neon = std::make_shared<NeonRenderer>();
    auto readerA = std::make_shared<ReaderProbe>(ReaderId());
    {
        EdgeLightingEffect a;
        ASSERT_TRUE(a.AddRenderer(neon));
        ASSERT_TRUE(a.AddRenderer(readerA));
        neon->ClaimSharedSlot();
        EXPECT_TRUE(readerA->FindsNeon());
    } // a dies; the host still holds the neon

    EdgeLightingEffect b;
    auto readerB = std::make_shared<ReaderProbe>(ReaderId());
    ASSERT_TRUE(b.AddRenderer(neon));
    ASSERT_TRUE(b.AddRenderer(readerB));
    EXPECT_FALSE(readerB->FindsNeon()); // nothing claimed yet
    neon->ClaimSharedSlot();            // what Initialize does
    EXPECT_TRUE(readerB->FindsNeon());
}

TEST(NeonRegistryClaimTest, ClaimingTwiceInOneEffectChangesNothing)
{
    auto neon = std::make_shared<NeonRenderer>();
    auto reader = std::make_shared<ReaderProbe>(ReaderId());
    EdgeLightingEffect a;
    ASSERT_TRUE(a.AddRenderer(neon));
    ASSERT_TRUE(a.AddRenderer(reader));
    neon->ClaimSharedSlot();
    neon->ClaimSharedSlot();
    EXPECT_TRUE(reader->FindsNeon());
}
