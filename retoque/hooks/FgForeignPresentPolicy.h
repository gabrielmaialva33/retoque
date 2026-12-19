#pragma once

// FGHooks patches the FG swapchain class's present entries, so an old XeFG swapchain can reach
// FGPresent too. Foreign presents must not drive another dispatch, pacing or V-Sync override.
// Compare COM identity rather than interface pointers: the registered object may present through
// a different interface pointer. Adapted from ShyVortex a6d850b8 and 2bf350c0, from wilsjo2 f590c707.
namespace FgForeignPresentPolicy
{
struct AliasCache
{
    const void* registered = nullptr;
    const void* alias = nullptr;
};

// queryIdentity returns the object's IUnknown identity, or null on failure. It is called only for
// distinct, non-null pointers that are not the cached alias. A failed query never matches.
template <typename QueryIdentity>
bool SameObject(const void* presenting, const void* registered, AliasCache& cache, QueryIdentity&& queryIdentity,
                bool* newAlias = nullptr)
{
    if (newAlias != nullptr)
        *newAlias = false;

    if (presenting == registered)
        return true;

    if (presenting == nullptr || registered == nullptr)
        return false;

    if (cache.registered == registered && cache.alias == presenting)
        return true;

    const void* presentingIdentity = queryIdentity(presenting);
    const void* registeredIdentity = queryIdentity(registered);
    if (presentingIdentity == nullptr || presentingIdentity != registeredIdentity)
        return false;

    cache.registered = registered;
    cache.alias = presenting;
    if (newAlias != nullptr)
        *newAlias = true;

    return true;
}

constexpr bool PassThrough(bool shuttingDown, bool xefgOutput, bool registeredSwapchain)
{
    return shuttingDown || (xefgOutput && !registeredSwapchain);
}
} // namespace FgForeignPresentPolicy
