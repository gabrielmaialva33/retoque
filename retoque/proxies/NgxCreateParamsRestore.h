#pragma once

// DLSS and Ray Reconstruction are created with FreeMemOnReleaseFeature=1 and without Streamline's allocator callbacks,
// in the game's own parameter block. The game can create its next feature with the same block (DLSS-G, another DLSS),
// which must not inherit them. NGX reads all five only while it creates the feature, so they go back right after.
// Idea from janblade/OptiScaler-F5-DLSSNR-Multipass, f3b21db7 (GPL-3.0).
#include <nvsdk_ngx_defs.h>
#include <nvsdk_ngx_params.h>

#include <array>
#include <cstddef>

class NgxCreateParamsRestore
{
    static constexpr std::array<const char*, 4> kCallbacks { NVSDK_NGX_Parameter_ResourceAllocCallback,
                                                             NVSDK_NGX_Parameter_BufferAllocCallback,
                                                             NVSDK_NGX_Parameter_Tex2DAllocCallback,
                                                             NVSDK_NGX_Parameter_ResourceReleaseCallback };

    NVSDK_NGX_Parameter* _params;
    std::array<void*, kCallbacks.size()> _callbacks {};
    int _freeMem = 0;

  public:
    // Before the parameters are changed. NGX can't remove a value, one the block didn't have ends as null or 0.
    explicit NgxCreateParamsRestore(NVSDK_NGX_Parameter* params) : _params(params)
    {
        for (size_t i = 0; i < kCallbacks.size(); i++)
        {
            if (_params->Get(kCallbacks[i], &_callbacks[i]) != NVSDK_NGX_Result_Success)
                _callbacks[i] = nullptr;
        }

        if (_params->Get(NVSDK_NGX_Parameter_FreeMemOnReleaseFeature, &_freeMem) != NVSDK_NGX_Result_Success)
            _freeMem = 0;
    }

    ~NgxCreateParamsRestore()
    {
        for (size_t i = 0; i < kCallbacks.size(); i++)
            _params->Set(kCallbacks[i], _callbacks[i]);

        _params->Set(NVSDK_NGX_Parameter_FreeMemOnReleaseFeature, _freeMem);
    }

    NgxCreateParamsRestore(const NgxCreateParamsRestore&) = delete;
    NgxCreateParamsRestore& operator=(const NgxCreateParamsRestore&) = delete;
};
