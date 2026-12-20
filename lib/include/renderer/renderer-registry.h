#ifndef _EDGE_LIGHTING_RENDERER_REGISTRY_H_
#define _EDGE_LIGHTING_RENDERER_REGISTRY_H_

#include "renderer/renderer-id.h"
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace EdgeLighting
{

    class BaseRenderer;

    /// The directory of renderers the effect can create by id, and the one
    /// place that knows which concrete classes exist.
    ///
    /// @ref EdgeLightingEffect names no renderer class: @c AddRenderer(id)
    /// asks the registry for one. The library's own five are listed in
    /// @c RegisterBuiltinRenderers (renderer/builtin-renderers.cpp), called
    /// once from @ref Instance - an explicit table rather than a static
    /// registrar per translation unit, because an object file of a static
    /// library that nothing references is dropped by the linker, registrar
    /// and all. A host registers its own with @ref Register, from its own
    /// code (a static registrar in a host EXECUTABLE works, in a host static
    /// library it has the same dropping problem).
    ///
    /// Names and ids are PROCESS-WIDE and never forgotten (there is no
    /// Unregister: an id may still be held by an effect). A host registers
    /// each renderer ONCE and reuses the id for every effect it builds -
    /// @ref Find with the name first; registering the same name again is
    /// refused with @ref RendererId::NONE, it does not return the old id.
    ///
    /// Each copy of the library has its own registry: the C dylib's, and the
    /// static library a C++ host links. A renderer registered in one is
    /// invisible to the other, which is right - C has no way to name one.
    class RendererRegistry
    {
    public:
        /// Builds a renderer. Runs where the host calls
        /// @ref EdgeLightingEffect::AddRenderer. No renderer's constructor
        /// calls GL (I115): the library's own make their GL objects on first
        /// use, in @c Initialize and the frame, so a built-in may be created
        /// before glad is loaded; a host's own factory is its own business.
        using Factory = std::function<std::shared_ptr<BaseRenderer>()>;

        /// An EMPTY registry (tests build their own); @ref Instance is the
        /// process-wide one with the built-ins in it.
        RendererRegistry() = default;

        /// Starts the custom-id counter at @p firstCustom instead of 1. Only a
        /// test uses it, to reach the counter's limit without 2^31 calls.
        explicit RendererRegistry(uint32_t firstCustom) : mNextCustom(firstCustom) {}

        /// The process-wide registry, the built-ins registered on first use.
        static RendererRegistry &Instance();

        /// Registers a host's renderer under a fresh id (bit 31 set).
        /// @return the id, or @ref RendererId::NONE for an empty or already
        ///         used name, a null factory, or when the custom ids (bit 31
        ///         set, 2^31 - 1 of them) are exhausted.
        RendererId Register(const std::string &name, Factory factory);

        /// Reserves an id and a name with no factory, for a renderer a host
        /// builds itself and adds by pointer (a probe holding state): the
        /// effect refuses a renderer whose id is not known.
        RendererId AllocateId(const std::string &name);

        /// Registers a library layer under its fixed id (the layer's bit) and
        /// appends it to the default order. Used by the built-in table only.
        /// @return false for an id or name already used, an empty name or a
        ///         null factory.
        [[nodiscard]] bool RegisterBuiltin(RendererLayer layer, const std::string &name, Factory factory);

        /// A new renderer for @p id, or nullptr if it is unknown or was
        /// reserved without a factory.
        std::shared_ptr<BaseRenderer> Create(RendererId id) const;

        bool IsKnown(RendererId id) const;

        /// The registered name, or an empty string for an unknown id (by
        /// value: the registry may grow while the caller holds it).
        std::string GetName(RendererId id) const;

        /// The id registered under @p name, or @ref RendererId::NONE.
        RendererId Find(const std::string &name) const;

        /// The built-ins in @ref RegisterBuiltin order: the default
        /// compositing order, bottom first. Customs never enter it.
        std::vector<RendererId> GetDefaultOrder() const;

    private:
        typedef struct Entry
        {
            RendererId id;
            std::string name;
            Factory factory;
        } Entry;

        const Entry *findLocked(RendererId id) const;
        bool nameTakenLocked(const std::string &name) const;

        mutable std::mutex mMutex;
        std::vector<Entry> mEntries;
        std::vector<RendererId> mDefaultOrder;
        uint32_t mNextCustom = 1;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_RENDERER_REGISTRY_H_
