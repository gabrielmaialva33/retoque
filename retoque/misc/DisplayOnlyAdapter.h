#pragma once

// DXGI can list a virtual display before its render GPU with the same name and PCI IDs but a
// different LUID. Only exclude a confirmed non-rendering indirect display; keep unknown adapters.

#include <windows.h>
#include <d3dkmthk.h>

namespace DisplayOnlyAdapter
{

// True only when the kernel says the adapter is an indirect display that does not render
template <typename Open, typename Query, typename Close>
bool Is(LUID luid, Open openAdapter, Query queryAdapterInfo, Close closeAdapter)
{
    if (openAdapter == nullptr || queryAdapterInfo == nullptr || closeAdapter == nullptr)
        return false;

    D3DKMT_OPENADAPTERFROMLUID open {};
    open.AdapterLuid = luid;

    if (openAdapter(&open) != 0)
        return false;

    D3DKMT_ADAPTERTYPE type {};
    D3DKMT_QUERYADAPTERINFO query {};
    query.hAdapter = open.hAdapter;
    query.Type = KMTQAITYPE_ADAPTERTYPE;
    query.pPrivateDriverData = &type;
    query.PrivateDriverDataSize = sizeof(type);

    const bool known = queryAdapterInfo(&query) == 0;

    D3DKMT_CLOSEADAPTER close {};
    close.hAdapter = open.hAdapter;
    closeAdapter(&close);

    return known && type.IndirectDisplayDevice && !type.RenderSupported;
}

} // namespace DisplayOnlyAdapter
