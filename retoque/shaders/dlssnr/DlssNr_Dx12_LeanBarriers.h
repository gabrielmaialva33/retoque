#pragma once

// Batched transition barriers for the NR D3D12 pass, behind [DlssNr] LeanBarriers
// (docs/dlssnr/design/lean-barriers.md).
//
// Ported from wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass, NR v0.10.2 (commit fbe0009f, GPL-3.0), where
// adjacent transitions went through DlssNr_Dx12::State::BarrierBatch and were issued as one
// ResourceBarrier(count, barriers) call. The transition list, its order and the state every consumer
// sees are unchanged; only the number of driver calls shrinks.
//
// lean == false (the default): each Transition records its own ResourceBarrier(1, ...) exactly as the
// previous single-call Barrier() did, so the default path is byte-identical.
//
// lean == true: transitions accumulate and are flushed together. A batch may only gather transitions
// that are adjacent in the command stream -- nothing may be recorded between them -- because the flush
// is emitted where the last gathered transition would have been. Transitions on the same resource in
// one batch stay in order, as they were in the stream. Never batch across a command that reads or
// writes a transitioned resource.

#include <d3d12.h>

namespace DlssNr::Dx12Internal
{
class BarrierBatch
{
  public:
    explicit BarrierBatch(ID3D12GraphicsCommandList* cmdList, bool lean) : _cmd(cmdList), _lean(lean) {}

    ~BarrierBatch() { Flush(); }

    BarrierBatch(const BarrierBatch&) = delete;
    BarrierBatch& operator=(const BarrierBatch&) = delete;

    void Transition(ID3D12Resource* res, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
    {
        // The legacy single-call path skipped a no-op transition without touching the command list.
        if (from == to)
            return;

        D3D12_RESOURCE_BARRIER b {};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = res;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = from;
        b.Transition.StateAfter = to;

        if (!_lean)
        {
            _cmd->ResourceBarrier(1, &b);
            return;
        }

        if (_count == kMaxBarriers)
            Flush();
        _pending[_count++] = b;
    }

    // Emits the accumulated transitions as one call at this point in the stream. Harmless to call
    // early (the destructor also flushes), and required where a command between two transitions
    // depends on the first one having been recorded.
    void Flush()
    {
        if (_count > 0 && _cmd != nullptr)
        {
            _cmd->ResourceBarrier(_count, _pending);
            _count = 0;
        }
    }

  private:
    static constexpr UINT kMaxBarriers = 16;

    ID3D12GraphicsCommandList* _cmd;
    bool _lean;
    D3D12_RESOURCE_BARRIER _pending[kMaxBarriers] {};
    UINT _count = 0;
};
} // namespace DlssNr::Dx12Internal
