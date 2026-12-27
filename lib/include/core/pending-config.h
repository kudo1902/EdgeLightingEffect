#ifndef _EDGE_LIGHTING_PENDING_CONFIG_H_
#define _EDGE_LIGHTING_PENDING_CONFIG_H_

#include "config/config.h"
#include <mutex>
#include <optional>
#include <utility>

namespace EdgeLighting
{
    /// @brief Hands a @ref Config from any thread to the one that owns the effect.
    ///
    /// An effect belongs to one thread, and calling @c SetConfig from another is a
    /// data race. A host whose settings live elsewhere (a UI thread) posts them
    /// here instead, and the effect's thread takes them once a frame:
    /// @code
    /// pendingConfig.Post(config);                // any thread
    ///
    /// if (auto config = pendingConfig.Take())    // the effect's thread
    /// {
    ///     effect.SetConfig(*config);
    /// }
    /// effect.Update(deltaTime);
    /// @endcode
    ///
    /// It holds ONE config, the newest: a post replaces one not taken yet, since a
    /// config is the whole state and nobody needs the one before it. So post a
    /// complete config, never only the fields that changed, and let one thread
    /// own the copy being edited: of two threads posting their own, the later wins.
    class PendingConfig
    {
    public:
        PendingConfig() = default;
        PendingConfig(const PendingConfig &) = delete;
        PendingConfig &operator=(const PendingConfig &) = delete;

        /// @brief Leave @p config for the next @ref Take. Any thread.
        /// @param config The whole configuration. Move it in to save a copy.
        void Post(Config config)
        {
            std::optional<Config> slot(std::move(config));
            {
                std::lock_guard<std::mutex> lock(mMutex);
                mPending.swap(slot);
            }
            // The replaced config is freed here, after the lock is released.
        }

        /// @brief The newest config posted since the last call, or nothing.
        /// Empties the slot, so call it where @c SetConfig is allowed: a config
        /// taken inside a renderer's or an animation's callback is refused there,
        /// and lost.
        std::optional<Config> Take()
        {
            std::optional<Config> taken;
            {
                std::lock_guard<std::mutex> lock(mMutex);
                taken.swap(mPending);
            }
            return taken;
        }

    private:
        std::mutex mMutex; ///< Guards @ref mPending; held for a move, never a copy or a free.
        std::optional<Config> mPending;
    };
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_PENDING_CONFIG_H_
