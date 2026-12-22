#pragma once

// D3D12 compute pass that repeats the last model pass's change (docs/dlssnr/design/2026-12-22-reapply-pass.md).

#include <d3d12.h>
#include <d3dx/d3dx12.h>
#include <shaders/Shader_Dx12.h>
#include <shaders/Shader_Dx12Utils.h>

// Up to 5 runs per frame (MaxPasses = 10, a model pass before each) across 16 frames in flight without a fence.
#define DLSSNR_REAPPLY_HEAPS 80

class DlssNr_Reapply_Dx12 : public Shader_Dx12
{
  public:
    struct alignas(256) Constants
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        float Gain = 0.0f;
    };

  private:
    FrameDescriptorHeap _frameHeaps[DLSSNR_REAPPLY_HEAPS];
    ID3D12Resource* _constantBuffers[DLSSNR_REAPPLY_HEAPS] = {};
    void* _mappedConstants[DLSSNR_REAPPLY_HEAPS] = {};
    uint32_t _heapIndex = 0;

  public:
    static bool Available();

    DlssNr_Reapply_Dx12(std::string InName, ID3D12Device* InDevice);
    ~DlssNr_Reapply_Dx12();

    // InAnswer and InShown arrive in NON_PIXEL_SHADER_RESOURCE; OutResult arrives and stays in UNORDERED_ACCESS.
    // InGain is the run's: the passes it covers times the sanitized ReapplyGain.
    bool Dispatch(ID3D12GraphicsCommandList* InCmdList, ID3D12Resource* InAnswer, ID3D12Resource* InShown,
                  ID3D12Resource* OutResult, uint32_t InWidth, uint32_t InHeight, float InGain);
};
