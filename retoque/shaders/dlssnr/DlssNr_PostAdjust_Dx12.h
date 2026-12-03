#pragma once

// D3D12 compute pass for the post-NR picture adjustments ([DlssNr] PostExposure..PostSaturation,
// docs/dlssnr/design/post-adjust.md): a display colour grade over the composed output. One read, one
// write, no sampler. The caller dispatches it only while some control is off neutral, so the off path
// records nothing; the graded result lands in a same-format scratch the caller copies back over the
// output (a shader cannot read and write one resource in one dispatch).

#include <d3d12.h>
#include <d3dx/d3dx12.h>
#include <shaders/Shader_Dx12.h>
#include <shaders/Shader_Dx12Utils.h>

#include <dlssnr/DlssNr_PostAdjust.h>

// One dispatch per frame across 16 frames in flight without a fence.
#define DLSSNR_POST_ADJUST_HEAPS 16

class DlssNr_PostAdjust_Dx12 : public Shader_Dx12
{
  public:
    // The Params cbuffer of dlssnr_post_adjust.hlsl, in order. Append only (nr-invariants holds this
    // struct to the cbuffer).
    struct alignas(256) Constants
    {
        uint32_t Width = 0;
        uint32_t Height = 0;
        uint32_t LinearHdr = 0;
        float WhitePoint = 1.0f;
        float Exposure = 0.0f;
        float Brightness = 0.0f;
        float Gamma = 0.0f;
        float Blacks = 0.0f;
        float Whites = 0.0f;
        float Contrast = 0.0f;
        float Temperature = 0.0f;
        float Saturation = 0.0f;
    };

  private:
    FrameDescriptorHeap _frameHeaps[DLSSNR_POST_ADJUST_HEAPS];
    ID3D12Resource* _constantBuffers[DLSSNR_POST_ADJUST_HEAPS] = {};
    void* _mappedConstants[DLSSNR_POST_ADJUST_HEAPS] = {};
    uint32_t _heapIndex = 0;

  public:
    static bool Available();

    DlssNr_PostAdjust_Dx12(std::string InName, ID3D12Device* InDevice);
    ~DlssNr_PostAdjust_Dx12();

    // InOutput arrives in NON_PIXEL_SHADER_RESOURCE; OutScratch arrives and stays in UNORDERED_ACCESS.
    // The caller copies OutScratch back over InOutput afterwards.
    bool Dispatch(ID3D12GraphicsCommandList* InCmdList, ID3D12Resource* InOutput, ID3D12Resource* OutScratch,
                  uint32_t InWidth, uint32_t InHeight, bool InLinearHdr, float InWhitePoint,
                  const DlssNr::PostAdjust::Params& InParams);
};