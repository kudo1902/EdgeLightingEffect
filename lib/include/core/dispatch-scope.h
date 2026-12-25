#ifndef _DISPATCH_SCOPE_H_
#define _DISPATCH_SCOPE_H_

// The effect's re-entry guard, shared by the files EdgeLightingEffect is
// defined in (lib/src/core/edge-lighting*.cpp).

namespace EdgeLighting
{
    /// Counts the calls into renderers (and host code) an effect has open. While
    /// it is above 0 the effect refuses every call that would change what it is
    /// walking.
    class DispatchScope
    {
    public:
        explicit DispatchScope(int &depth) : mDepth(depth) { ++mDepth; }
        ~DispatchScope() { --mDepth; }
        DispatchScope(const DispatchScope &) = delete;
        DispatchScope &operator=(const DispatchScope &) = delete;

    private:
        int &mDepth;
    };
} // namespace EdgeLighting

#endif // _DISPATCH_SCOPE_H_
