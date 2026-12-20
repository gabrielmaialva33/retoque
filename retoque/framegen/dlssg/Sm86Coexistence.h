#pragma once

#include <SysUtils.h>
#include <optional>

namespace Retoque::Sm86
{
bool IsProxy(HMODULE module);
bool BackendLoaded();

// nullopt keeps OptiScaler's normal provider selection. A native failure is final, not a request to create twice.
std::optional<NVSDK_NGX_Result> TryCreateNativeRR(ID3D12GraphicsCommandList* cmdList, NVSDK_NGX_Parameter* params,
                                                  NVSDK_NGX_Handle** out);
} // namespace Retoque::Sm86
