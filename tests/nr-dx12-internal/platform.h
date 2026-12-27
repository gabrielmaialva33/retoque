#pragma once
// Identity/link fixture only: platform/domain behavior is deliberately not simulated.
#include <cstdint>
#include <cstddef>
#include <cassert>
#define __cdecl
class Config;
// Declared only: the diagnostics helpers (split step 6) take and return these by reference or value.
struct DlssNrPassSnapshot;
constexpr uint32_t kDlssNrMeterGrid = 64; // DlssNr_Common.h, for the meter sizes the header defines
namespace DlssNr::GpuTiming
{
struct Metadata;
}
namespace DlssNr::PassConfig
{
inline constexpr uint32_t MaxPasses = 10; // DlssNr_PassSettings.h; g_nr sizes its per-pass state by it (run.py checks)
}
namespace DlssNr::FormatTwin
{
struct Transfer // DlssNr_FormatTwin.h; g_nr holds one by value
{
};
} // namespace DlssNr::FormatTwin
namespace DlssNr::Dejitter
{
struct State // DlssNr_Dejitter.h; g_nr holds one by value
{
};
} // namespace DlssNr::Dejitter
using HMODULE = void*;
using HANDLE = void*;
using UINT64 = uint64_t;
using D3D12_RESOURCE_STATES = int;
enum DXGI_FORMAT
{
    DXGI_FORMAT_UNKNOWN
};
enum D3D12_RESOURCE_FLAGS
{
    D3D12_RESOURCE_FLAG_NONE
};
enum class Scaler
{
    Count
};
struct ID3D12Device
{
    unsigned refs = 1;
    unsigned AddRef() { return ++refs; }
    unsigned Release()
    {
        assert(refs != 0);
        return --refs;
    }
};
struct IDXGISwapChain3;
struct ID3D12DeviceChild
{
};
struct D3D12_RESOURCE_DESC;
struct ID3D12CommandQueue;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;
struct ID3D12CommandAllocator;
struct ID3D12Fence;
struct NVSDK_NGX_Parameter;
struct DlssNrResolvedPassSettings
{
};
struct DlssNrFrameInfo
{
};
class DlssNr_Dx12
{
};
class DlssNr_DetailStats_Dx12;
class DlssNr_Pulse_Dx12;
constexpr unsigned DLSSNR_DETAIL_STATS_SLOTS = 4;
constexpr unsigned DLSSNR_PULSE_SLOTS = 4;
namespace capture
{
struct FrameCapture
{
};
} // namespace capture
namespace DlssNr
{
struct PeripheryState
{
};
struct DetailMeasureStatus
{
};
struct PulseStatus
{
};
class SynthMotionGuide;
enum class PresentColour
{
    Declined
};
namespace Detail
{
struct StageCoverage
{
};
struct CoverageTotals
{
};
struct StableExtent
{
};
struct CreationFrameGate
{
};
} // namespace Detail
namespace Exposure
{
struct PlausibilityLatch
{
};
} // namespace Exposure
namespace ExposureGovernor
{
struct State
{
};
} // namespace ExposureGovernor
namespace LightLimit
{
struct Gate
{
};
} // namespace LightLimit
namespace DetailStability
{
struct Gate
{
};
} // namespace DetailStability
namespace FrameBreaks
{
struct SkipTracker
{
};
struct ResetRate
{
};
} // namespace FrameBreaks
namespace Submission
{
namespace Detail
{
enum class Admission;
}
struct Usage
{
};
inline uint64_t Clock() { return 0; }
} // namespace Submission
namespace Chain
{
class RecordingLease;
struct RecordingGate
{
};
struct Schedule
{
};
} // namespace Chain
namespace Cadence
{
struct Decision;
struct Scheduler
{
};
enum class Reason
{
    Off
};
inline const char* Describe(Reason, int) { return "off"; }
namespace Adaptive
{
struct Sample;
struct Controller
{
};
} // namespace Adaptive
} // namespace Cadence
namespace DetailStats
{
struct Accumulator
{
};
} // namespace DetailStats
namespace Pulse
{
enum class Kind
{
    Every
};
struct Tracker
{
};
struct LogGate
{
};
} // namespace Pulse
namespace Effect
{
enum class Verdict
{
    Measuring
};
struct Reading
{
};
struct Meter
{
};
} // namespace Effect
namespace PrivateSr
{
struct Feature
{
};
} // namespace PrivateSr
namespace Enlarge
{
struct Decision;
constexpr uint32_t kTransferMatched = 1;
enum class Why
{
    NotYet
};
} // namespace Enlarge
namespace PresentGuides
{
constexpr unsigned kRingSize = 8;
struct Ring
{
};
} // namespace PresentGuides
namespace PresentGuideIdentity
{
struct Decision
{
};
struct Present
{
};
struct Status
{
};
enum class Outcome
{
};
enum class Source
{
};
struct Tracker
{
};
struct Consumer
{
    const char* name;
};
struct SourceHistory
{
};
struct StatusWindow
{
};
struct Producer
{
};
enum class Fallback
{
    Zero
};
} // namespace PresentGuideIdentity
} // namespace DlssNr
