#include "renderer/renderer-registry.h"
#include "renderer/builtin-renderers.h"
#include "util/log-util.h"

namespace EdgeLighting
{

    RendererRegistry &RendererRegistry::Instance()
    {
        // Built on first use, so a host that registers from a static
        // initialiser cannot race it, and the built-ins are in before anyone
        // can ask.
        static RendererRegistry registry;
        static const bool builtinsRegistered = (RegisterBuiltinRenderers(registry), true);
        (void)builtinsRegistered;
        return registry;
    }

    const RendererRegistry::Entry *RendererRegistry::findLocked(RendererId id) const
    {
        for (const Entry &entry : mEntries)
        {
            if (entry.id == id)
            {
                return &entry;
            }
        }
        return nullptr;
    }

    bool RendererRegistry::nameTakenLocked(const std::string &name) const
    {
        for (const Entry &entry : mEntries)
        {
            if (entry.name == name)
            {
                return true;
            }
        }
        return false;
    }

    RendererId RendererRegistry::Register(const std::string &name, Factory factory)
    {
        if (!factory)
        {
            LOG_E("RendererRegistry: '%s' has no factory - not registered.", name.c_str());
            return RendererId::NONE;
        }
        const RendererId id = AllocateId(name);
        if (id == RendererId::NONE)
        {
            return RendererId::NONE;
        }
        std::lock_guard<std::mutex> lock(mMutex);
        for (Entry &entry : mEntries)
        {
            if (entry.id == id)
            {
                entry.factory = std::move(factory);
            }
        }
        return id;
    }

    RendererId RendererRegistry::AllocateId(const std::string &name)
    {
        if (name.empty())
        {
            LOG_E("RendererRegistry: an empty name - not registered.");
            return RendererId::NONE;
        }
        std::lock_guard<std::mutex> lock(mMutex);
        if (nameTakenLocked(name))
        {
            LOG_E("RendererRegistry: '%s' is already registered.", name.c_str());
            return RendererId::NONE;
        }
        // The counter must stay below bit 31 (which CUSTOM_ID_BIT supplies) and
        // never wrap to 0: either would mint an id equal to a layer flag or
        // NONE. A refusal is the only safe answer once it is spent.
        if (mNextCustom == 0 || (mNextCustom & CUSTOM_ID_BIT) != 0)
        {
            LOG_E("RendererRegistry: custom ids exhausted - '%s' not registered.", name.c_str());
            return RendererId::NONE;
        }
        const RendererId id = static_cast<RendererId>(CUSTOM_ID_BIT | mNextCustom++);
        mEntries.push_back(Entry{id, name, nullptr});
        return id;
    }

    bool RendererRegistry::RegisterBuiltin(RendererLayer layer, const std::string &name, Factory factory)
    {
        const RendererId id = ToId(layer);
        if (name.empty() || !factory)
        {
            LOG_E("RendererRegistry: built-in 0x%x needs a name and a factory.",
                  static_cast<unsigned>(id));
            return false;
        }
        std::lock_guard<std::mutex> lock(mMutex);
        if (findLocked(id) != nullptr || nameTakenLocked(name))
        {
            LOG_E("RendererRegistry: built-in '%s' (0x%x) is already registered.",
                  name.c_str(), static_cast<unsigned>(id));
            return false;
        }
        mEntries.push_back(Entry{id, name, std::move(factory)});
        mDefaultOrder.push_back(id);
        return true;
    }

    std::shared_ptr<BaseRenderer> RendererRegistry::Create(RendererId id) const
    {
        Factory factory;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            const Entry *entry = findLocked(id);
            if (entry == nullptr)
            {
                return nullptr;
            }
            factory = entry->factory;
        }
        // Outside the lock: a factory may itself consult the registry.
        return factory ? factory() : nullptr;
    }

    bool RendererRegistry::IsKnown(RendererId id) const
    {
        std::lock_guard<std::mutex> lock(mMutex);
        return findLocked(id) != nullptr;
    }

    std::string RendererRegistry::GetName(RendererId id) const
    {
        std::lock_guard<std::mutex> lock(mMutex);
        const Entry *entry = findLocked(id);
        return entry != nullptr ? entry->name : std::string();
    }

    RendererId RendererRegistry::Find(const std::string &name) const
    {
        std::lock_guard<std::mutex> lock(mMutex);
        for (const Entry &entry : mEntries)
        {
            if (entry.name == name)
            {
                return entry.id;
            }
        }
        return RendererId::NONE;
    }

    std::vector<RendererId> RendererRegistry::GetDefaultOrder() const
    {
        std::lock_guard<std::mutex> lock(mMutex);
        return mDefaultOrder;
    }

} // namespace EdgeLighting
