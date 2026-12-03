#pragma once
// Host stub for tests/nr-lean-barriers only. The real D3D12 interfaces are compiled by the Windows
// Release build; this stub exists so the barrier-batch logic can run and be compared on the host.
#include <cstdint>
#include <vector>

using UINT = unsigned int;
using D3D12_RESOURCE_STATES = int;

struct ID3D12Resource
{
};

enum D3D12_RESOURCE_BARRIER_TYPE : int
{
    D3D12_RESOURCE_BARRIER_TYPE_TRANSITION = 0
};
enum D3D12_RESOURCE_BARRIER_FLAGS : int
{
    D3D12_RESOURCE_BARRIER_FLAG_NONE = 0
};
constexpr UINT D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES = 0xFFFFFFFFu;

struct D3D12_RESOURCE_TRANSITION_BARRIER
{
    ID3D12Resource* pResource;
    UINT Subresource;
    D3D12_RESOURCE_STATES StateBefore;
    D3D12_RESOURCE_STATES StateAfter;
};

struct D3D12_RESOURCE_BARRIER
{
    D3D12_RESOURCE_BARRIER_TYPE Type;
    D3D12_RESOURCE_BARRIER_FLAGS Flags;
    D3D12_RESOURCE_TRANSITION_BARRIER Transition;
};

struct RecordedBarrier
{
    ID3D12Resource* resource;
    int from;
    int to;

    bool operator==(const RecordedBarrier& other) const
    {
        return resource == other.resource && from == other.from && to == other.to;
    }
};

// Records each ResourceBarrier call as one inner vector, barriers in call order.
struct ID3D12GraphicsCommandList
{
    std::vector<std::vector<RecordedBarrier>> calls;

    void ResourceBarrier(UINT count, const D3D12_RESOURCE_BARRIER* barriers)
    {
        std::vector<RecordedBarrier> call;
        for (UINT i = 0; i < count; ++i)
            call.push_back({ barriers[i].Transition.pResource, barriers[i].Transition.StateBefore,
                             barriers[i].Transition.StateAfter });
        calls.push_back(std::move(call));
    }
};
