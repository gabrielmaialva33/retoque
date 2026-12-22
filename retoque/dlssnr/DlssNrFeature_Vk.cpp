#include "pch.h"

#include "DlssNrFeature_Vk.h"
#include "DlssNr_VkActivity.h"
#include "DlssNr_PairCaptureVk.h"
#include "DlssNr_VkPreRuntime.h"

#include <Config.h>
#include <State.h>
#include <Util.h>
#include <NVNGX_Parameter.h>
#include <proxies/Nvngx_Proxy.h>
#include <dlssnr/DlssNr_Consumers.h>
#include <dlssnr/DlssNr_DriverGate.h>
#include <dlssnr/DlssNr_DriverInitGate.h>
#include <dlssnr/DlssNrFeature_Dx12.h>
#include <dlssnr/DlssNr_VkModelOwner.h>
#include <dlssnr/DlssNr_VkRecording.h>
#include <dlssnr/DlssNr_VkPresentHost.h>
#include <dlssnr/DlssNr_VkMeterReadback.h>
#include <dlssnr/DlssNr_VkMotionProbe.h>
#include <dlssnr/DlssNr_VkPresentBuild.h>
#include <dlssnr/DlssNr_VkPresentModel.h>
#include <dlssnr/DlssNr_Enlarge.h>
#include <dlssnr/DlssNr_Exposure.h>
#include <dlssnr/DlssNr_ModelFileFind.h>
#include <dlssnr/DlssNr_ModelLog.h>
#include <dlssnr/DlssNr_ModelStats.h>
#include <dlssnr/DlssNr_PictureGate.h>
#include <dlssnr/DlssNr_Session.h>
#include <dlssnr/DlssNr_RenderSize.h>
#include <dlssnr/DlssNr_SlNativeNr.h>
#include <dlssnr/DlssNr_SlTagInventory.h>
#include <dlssnr/DlssNr_MaskInspection.h>
#include <misc/DeferredRelease.h>
#include <dlssnr/DlssNr_Reapply.h>
#include <dlssnr/DlssNr_WorkingScale.h>

#include <shaders/dlssnr/DlssNr_Vk.h>
#include <shaders/dlssnr/DlssNr_GuideMatch.h>
#include <shaders/dlssnr/DlssNr_GuideMatch_Vk.h>
#include <shaders/dlssnr/DlssNr_MotionProbe_Vk.h>
#include <shaders/dlssnr/DlssNr_Reapply_Vk.h>
#include <shaders/dlssnr/DlssNr_Scaler_Vk.h>
#include <shaders/synth_motion/SynthMotion_Vk.h>
#include <shaders/dlssnr/DlssNr_PresentHdr_Vk.h>
#include "DlssNr_PresentHdr.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace DlssNr
{

namespace
{

VkActivity::State g_nativeActivity;

// One cache per route owner. The properties advertised to the game may describe a different GPU.
struct VkRenderAdapter
{
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    RenderAdapter adapter;

    RenderAdapter For(VkPhysicalDevice pd, VkDevice logical)
    {
        if (!pd || !logical)
            return { 1.0f, "the Vulkan render device is unavailable" };
        if (pd != physical || logical != device)
        {
            VkPhysicalDeviceProperties props {};
            {
                ScopedSkipSpoofingThread realProperties;
                vkGetPhysicalDeviceProperties(pd, &props);
            }
            adapter = ResolveAdapter(props.vendorID, props.deviceID, props.deviceName);
            device = logical;
            physical = pd;
        }
        return adapter;
    }
};

VkRenderAdapter g_nativeAdapter; // under g_vkMutex

// The forwarder's Vulkan surface. The model checks its caller's module path and requires nvngx.dll in
// it, whichever API is being used, so these calls go through the same shim the D3D12 path does.
using PFN_VkProbe = int(__cdecl*)(const wchar_t*);
using PFN_VkInit = int(__cdecl*)(const wchar_t*, const wchar_t*, void*, void*, void*, int);
using PFN_VkCreate = void*(__cdecl*) (void*, void*, unsigned int, unsigned int, int, float, int, float, float, float,
                                      int, int);
using PFN_VkEvaluate = int(__cdecl*)(void*, void*, void*, void*, void*, void*, void*, unsigned int, unsigned int,
                                     unsigned int, unsigned int, unsigned int, unsigned int, unsigned int, unsigned int,
                                     unsigned int, unsigned int, int, int, float, int, float, float, float, int, float,
                                     float);
using PFN_VkRelease = void(__cdecl*)(void*);
using PFN_NrSetFloatSlot = void(__cdecl*)(int);
using PFN_NrProbeFloat = void(__cdecl*)(void*, const char*, float, int);

// One image this pass owns: the storage, the view, and the NGX wrapper that describes it. Kept
// together because they are created, resized and destroyed as one thing.
struct OwnedImage
{
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    NVSDK_NGX_Resource_VK ngx {};
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    uint32_t width = 0;
    uint32_t height = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;

    bool Valid() const { return image != VK_NULL_HANDLE && view != VK_NULL_HANDLE; }
};

// The forwarder, once per process: one DLL, one snippet inside it, one fault record and one float slot, whichever
// route calls it -- the after-upscale route below, or the Vulkan present host's model (VkPresentModel). Loaded under
// its own lock, because the two are called from different threads under different locks.
struct Forwarder
{
    std::mutex mutex;
    bool tried = false;
    const char* failure = nullptr; // why it is not usable, latched for the process

    HMODULE module = nullptr;
    PFN_VkProbe probe = nullptr;
    PFN_VkInit init = nullptr;
    PFN_VkCreate create = nullptr;
    const int* lastCreate = nullptr;
    PFN_VkEvaluate evaluate = nullptr;
    PFN_VkRelease release = nullptr;

    // The model's own VRAM count (dlssnr_vk_query_stats) and the callback's last answer. Optional: null on a forwarder
    // that predates the Vulkan query, which only costs the figure.
    int (*queryStats)(void*, unsigned long long*) = nullptr;
    const int* lastStatsResult = nullptr;

    // The forwarder's record of a fault caught inside the model. Null on a forwarder that predates it.
    int (*faultState)(unsigned long*, void**) = nullptr;

    // Where a parameter block keeps floats, and the forwarder calls that find out. Optional: an older
    // forwarder lacks them and the floats go to the header's slot, as they always did here.
    PFN_NrSetFloatSlot setFloatSlot = nullptr;
    PFN_NrProbeFloat probeFloat = nullptr;

    // NGX's shutdown on one device (NVSDK_NGX_VULKAN_Shutdown1), so the forwarder forgets the device it initialised.
    // Absent from a forwarder older than the present host's stage 3.
    int(__cdecl* shutdown)(void*) = nullptr;
};

Forwarder g_fwd;
VkPre::Placement g_nativePlacement;

struct VkState
{
    bool failed = false;
    // The menu reads without the route lock. Publish only strings that live for the process.
    std::atomic<const char*> reason { "" };

    // Whether the float slot was found for this owner's parameter block (the forwarder's slot is one, the blocks may
    // differ).
    bool floatSlotKnown = false;

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;

    bool ngxInitialised = false;
    void* feature = nullptr;
    NVSDK_NGX_Parameter* capabilityParams = nullptr;

    // The model's own count of the VRAM its features hold, asked after this route's feature build; ~0 (unknown) until
    // it gives one, and forgotten with the feature (model-vram-stats.md). Atomic: written under g_vkMutex on the
    // route's thread, read by the menu and the diagnostic export on the presenting thread without it.
    std::atomic<uint64_t> modelVramBytes { DlssNr::ModelStats::kUnknown };

    // What the model writes, the proxy it is shown, and the frame as the upscaler left it.
    OwnedImage output;
    OwnedImage proxy;
    OwnedImage keep;
    OwnedImage preScratch;
    std::optional<VkPre::FeatureIdentity> preSource;
    VkPre::Ticket preLastRecording {};
    VkFormat preFormat = VK_FORMAT_UNDEFINED;
    int prePreset = -1;
    uint32_t preFamily = ~0u;

    // The proxy at the model's working size, when that is below the frame. The model -- 98% of the
    // cost -- then runs on this instead of the full proxy, which is the whole point of the working
    // scale slider. Unused (and never created) at scale 1, so the default path is unchanged.
    OwnedImage proxySmall;

    // Supersampling (working scale > 1): the model runs above native, superUp enlarges the proxy to
    // that size and superDown averages the answer (output) back into outputNative at native for a 1:1
    // composite. nrScaler is the filter both were built with, so a changed DlssNrScalingDownscaler
    // rebuilds them. Unused and never created at scale <= 1.
    OwnedImage outputNative;
    std::unique_ptr<DlssNr_Scaler_Vk> superUp;
    std::unique_ptr<DlssNr_Scaler_Vk> superDown;
    Scaler nrScaler = Scaler::Count;

    // Below the frame's size, depth and motion point-resampled to the working size when either is larger than the
    // model (docs/dlssnr/design/reduced-scale-guides-vk.md): the pass, made once per device, and its two images, made
    // at the working size. None of it exists at or above native, or with guides no larger than the model.
    DlssNr_GuideMatch_Vk guideMatch;
    OwnedImage depthMatched;
    OwnedImage motionMatched;

    // The pair of the working size before the last resize, kept alive across one resize: an evaluate recorded at that
    // size and not yet submitted still names it. The next resize hands it to DeferredRelease.
    OwnedImage depthRetired;
    OwnedImage motionRetired;

    // Why the resample cannot run: on this device (tried again after a device change or a hand-back), and at this
    // working size (tried again after the next resize). Empty when nothing stops it.
    std::string guideMatchDeviceFailure;
    std::string guideMatchSizeFailure;

    // A failure that trying again may cure (an allocation, a pass not made for want of memory): its reason, the time
    // it is tried again from (OwnerNowMs), and how many times it has failed in a row, which doubles the wait up to
    // kGuideRetryMaxMs. Empty when nothing transient stops the resample.
    std::string guideMatchTransient;
    uint64_t guideMatchRetryMs = 0;
    uint32_t guideMatchFailures = 0;

    // The frames the route last refused its guides for, by what is known before it asks for the model: while frames of
    // that shape keep coming and the refusal stands (a transient one until its retry is due), the route does not ask
    // for the model, so it stops renewing its hold and the Vulkan present host can take the model back after
    // kAfterUpscaleIdleMs through the ordinary hand-back. Survives a hand-back: it is the frames' record, not
    // the device's objects.
    struct GuideRefusal
    {
        bool active = false;
        bool transient = false;
        uint64_t retryMs = 0;
        VkDevice device = VK_NULL_HANDLE;
        uint32_t shape[8] = {};
        VkFormat depthFormat = VK_FORMAT_UNDEFINED;
        VkFormat motionFormat = VK_FORMAT_UNDEFINED;
    } guideRefusal;

    // Refusals in a row for a reason of the frame's own (its geometry, a region, a view): each waits twice as long
    // before the route asks again, from kGuideRetryFirstMs to kGuideRetryMaxMs.
    uint32_t frameRefusals = 0;

    // The passes right after the first that repeat its change (2026-12-22-reapply-pass.md): the pass, made once per
    // device, and what it writes, at the working size. Neither exists until such a pass is set.
    DlssNr_Reapply_Vk reapply;
    OwnedImage reapplied;
    uint64_t reapplyRetryMs = 0;

    std::unique_ptr<DlssNr_Vk> pass;
    // All route-owned GPU objects share this generation. Recorded work pins it until reset/free.
    std::shared_ptr<void> recording = std::make_shared<uint8_t>(0);

    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t workWidth = 0;
    uint32_t workHeight = 0;
    bool reset = true;
    unsigned long long frames = 0;

    // Timing. A pair of timestamps per frame across a ring, read back three frames later: a query
    // read the frame it was written stalls the CPU on the GPU, which would cost more than the pass
    // it is measuring. Vulkan reports ticks, and timestampPeriod is how many nanoseconds a tick is.
    VkQueryPool queryPool = VK_NULL_HANDLE;
    float timestampPeriod = 0.0f;
    unsigned long long timedFrames = 0;
    std::optional<double> lastGpuTime;

    // Whether the game hands over an exposure texture, and what it said when it did.
    bool exposureOffered = false;

    // The game's own exposure, read off its 1x1 texture, and the scale it multiplied its buffer by.
    //
    // gameExposure holds its last good value rather than resetting when a frame arrives without a
    // texture: GTA V dropped it three times in one session on the D3D12 path, and falling back to a
    // default on those frames is a flicker, not a fallback.
    float gameExposure = 0.0f;
    float gamePreExposure = 1.0f;
    DlssNr::Exposure::PlausibilityLatch exposureLatch;
    bool exposureSettingWasOn = false;

    // The exposure's courier: an 8x8 R32_FLOAT image the meter writes, and a ring of host-visible
    // buffers it is copied into. Only texel (0,0) is ever read -- the rest of the grid belongs to the
    // frame-statistics meter that was removed from the shared shader, and 8x8 is here only so that a
    // single 8x8 thread group lands entirely inside the image.
    OwnedImage meter;
    VkBuffer meterReadback[VkMeterReadback::Ring::SlotCount] = {};
    VkDeviceMemory meterReadbackMemory[VkMeterReadback::Ring::SlotCount] = {};
    void* meterMapped[VkMeterReadback::Ring::SlotCount] = {};
    unsigned long long meterFrames = 0; // Diagnostic count, never a completion or reuse condition.
    VkMeterReadback::Ring meterPending;
    uint64_t meterAcceptedSerial = 0;

    // Zero-motion detection (docs/dlssnr/design/zero-motion-detection.md, "Vulkan"), only with ZeroGuideReset on: the
    // probe's pass, made once per device; per readback slot a 32x32 grid and a host-visible buffer, both exclusive to
    // the recording that reserved the slot; and what the route keeps between evaluates (DlssNr_VkMotionProbe.h). With
    // the key off none of it is made, pinned or recorded.
    struct MotionProbeState
    {
        DlssNr_MotionProbe_Vk pass;
        OwnedImage grid[VkMotionProbe::kSlots];
        VkBuffer readback[VkMotionProbe::kSlots] = {};
        VkDeviceMemory memory[VkMotionProbe::kSlots] = {};
        void* mapped[VkMotionProbe::kSlots] = {};
        VkMotionProbe::Readbacks readbacks;

        uint64_t evaluates = 0;    // evaluates the probe was asked about: its sequence, and what Due() counts
        bool on = false;           // ZeroGuideReset at the last evaluate with NR on
        std::string deviceFailure; // why the pass or its objects cannot be made on this device
        uint64_t refused = 0;      // evaluates the probe could not observe
        uint64_t policyResets = 0; // history dropped on the verdict
    } motionProbe;
};

// The grid the meter writes, and the size of one readback. 8 * 8 * sizeof(float).
constexpr uint32_t kMeterSide = 8;
constexpr VkDeviceSize kMeterBytes = kMeterSide * kMeterSide * sizeof(float);

// A bounded pool of recording-owned samples. Retirement, not elapsed frames, permits CPU access.
constexpr uint32_t kMeterSlots = VkMeterReadback::Ring::SlotCount;

// Four frames of pairs. Three would do, four keeps the modulo cheap and the slot being written well
// clear of the slot being read.
constexpr uint32_t kTimingSlots = 4;

VkState g_vk;
std::mutex g_vkMutex;

// The driver-init gate's lines (DlssNr_DriverInitGate.h) go to the log, from whichever thread waited; set once, at
// load.
void ReportDriverInitGate(const std::string& line, bool warning)
{
    if (warning)
        LOG_WARN("{}", line);
    else
        LOG_INFO("{}", line);
}
const bool g_driverInitGateReported = (DlssNr::DriverInitGate::SetReporter(&ReportDriverInitGate), true);

// Frames the after-upscale route refused below kDlssNrMinExtent, and when it last said so. Under g_vkMutex.
uint64_t g_vkTooSmall = 0;
uint64_t g_vkTooSmallSaidMs = 0;

// Called with g_vkMutex held. A recording pin covers unsubmitted and resubmittable work too.
bool RouteRecordingBusy() { return g_vk.recording.use_count() > 1; }

// Set whenever an evaluate finds the pass switched off, taken under the lock by the next one that
// runs, so switching NR back on starts the model's history over instead of resuming the one from
// before. Same rule as g_resetOnReturn on the D3D12 side.
std::atomic<bool> g_vkResetOnReturn { false };
// The picture epoch the Vulkan model's history belongs to (DlssNr_Pictures.h). Under g_vkMutex.
DlssNr::Pictures::EpochGate g_vkPictureEpoch;

// Whether the last evaluate's buffer was linear HDR. For the menu, which offers highlight recovery only where it
// can act; the same as g_lastLinearHdr on the D3D12 side.
std::atomic<bool> g_vkLinearHdr { false };

// One owner of the model in the process: the after-upscale route above, or the Vulkan present host's model.
std::mutex g_ownerMutex;
VkModelOwner::Arbiter g_owner;

uint64_t OwnerNowMs()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

// The after-upscale route, at an evaluate it is about to run on `device`, with g_vkMutex held. False while the present
// host holds the model.
bool ClaimModelForAfterUpscale(VkDevice device)
{
    VkModelOwner::Verdict verdict;
    bool held = false;
    {
        std::lock_guard<std::mutex> lock(g_ownerMutex);
        held = g_owner.Owner() == VkModelOwner::Who::AfterUpscale;
        verdict = g_owner.AfterUpscale(reinterpret_cast<uint64_t>(device), OwnerNowMs());
    }

    // Said at each change, not each frame: the model changes hands at most once per kAfterUpscaleIdleMs each way.
    static bool waiting = false;
    static bool everHeld = false;

    if (!verdict.granted)
    {
        if (!waiting)
            LOG_INFO("DLSS-NR Vulkan: this route waits: {}", verdict.reason);
        waiting = true;
        return false;
    }

    if (!held)
    {
        // The forwarder keeps one float slot for the process and the present host's parameter block may keep floats
        // elsewhere than this route's: found again for this route's block before anything is written to it.
        g_vk.floatSlotKnown = false;

        if (everHeld || waiting)
            LOG_INFO("DLSS-NR Vulkan: this route has the model again{}",
                     waiting ? " (the present host stood down)" : " (after handing it back)");
    }

    everHeld = true;
    waiting = false;
    return true;
}

// The Vulkan create ABI returns a handle, not the NGX result. Older forwarders may omit the export.
const char* VkCreateFailure()
{
    if (g_fwd.lastCreate && DriverGate::NoteNgxResult(static_cast<unsigned int>(*g_fwd.lastCreate)))
        return DriverGate::kOutOfDateReason;
    return "the model would not build a feature on this device";
}

void Fail(const char* why)
{
    g_nativeActivity.Clear();
    if (g_vk.failed)
        return;

    g_vk.failed = true;
    g_vk.reason = why;
    LOG_ERROR("DLSS-NR Vulkan unavailable: {}", why);
    SessionGuardOff(); // not running any more
}

bool ModelFaulted(std::string* description);

// Whether the forwarder has caught a fault inside the model; if so, says where once and fails the
// session with that reason. Called before the generic "refused" failures, because a faulted call comes
// back as an ordinary failed result and would otherwise be reported as one.
bool NoteModelFault()
{
    std::string description;

    if (!ModelFaulted(&description))
        return false;

    if (!g_vk.failed)
        LOG_ERROR("DLSS-NR Vulkan: {}", description);

    Fail("the model faulted inside its own code; off for this session");
    return true;
}

// What the model says its features hold in VRAM, asked once after a successful Vulkan feature build, on the block that
// build used (model-vram-stats.md). One INFO line with the figure, naming the route; without one, a single DEBUG line
// for the process. The figure covers every feature the model holds, D3D12 or Vulkan, on either route. Returns it, or
// kUnknown. A fault inside the callback is sticky in the forwarder like any other: the caller reports it as its route
// reports a fault.
uint64_t AskModelVramVk(NVSDK_NGX_Parameter* params, const char* route)
{
    namespace MS = DlssNr::ModelStats;
    static std::atomic<bool> asked { false };
    static std::atomic<bool> unreportedLogged { false };

    unsigned long long bytes = MS::kUnknown;
    const int rc = g_fwd.queryStats == nullptr ? MS::kNoQuery
                   : params == nullptr         ? 0
                                               : g_fwd.queryStats(params, &bytes);
    const bool first = !asked.exchange(true);

    if (rc == 1 && MS::Known(bytes))
    {
        LOG_INFO("{} [Vulkan, {}]", MS::InfoLine(bytes, first), route);
        return bytes;
    }

    const int last = rc != MS::kNoQuery && g_fwd.lastStatsResult != nullptr ? *g_fwd.lastStatsResult : 0;

    if (!unreportedLogged.exchange(true))
        LOG_DEBUG("{} [Vulkan, {}]", MS::Unreported(rc, last), route);

    return MS::kUnknown;
}

// ---------------------------------------------------------------------------------------------
// Images this pass owns
// ---------------------------------------------------------------------------------------------

void DestroyImageOn(VkDevice device, OwnedImage& img)
{
    if (device == VK_NULL_HANDLE)
        return;

    if (img.view != VK_NULL_HANDLE)
        vkDestroyImageView(device, img.view, nullptr);

    if (img.image != VK_NULL_HANDLE)
        vkDestroyImage(device, img.image, nullptr);

    if (img.memory != VK_NULL_HANDLE)
        vkFreeMemory(device, img.memory, nullptr);

    img = OwnedImage {};
}

void DestroyImage(OwnedImage& img) { DestroyImageOn(g_vk.device, img); }

uint32_t FindMemoryTypeIndexOn(VkPhysicalDevice physicalDevice, uint32_t typeBits, VkMemoryPropertyFlags properties)
{
    VkPhysicalDeviceMemoryProperties memProps {};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProps);

    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i)
    {
        if ((typeBits & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties)
            return i;
    }

    return UINT32_MAX;
}

uint32_t FindMemoryTypeIndex(uint32_t typeBits, VkMemoryPropertyFlags properties)
{
    return FindMemoryTypeIndexOn(g_vk.physicalDevice, typeBits, properties);
}

// STORAGE and SAMPLED both, because every one of these is written by one dispatch and read by the
// next; TRANSFER_SRC so a capture can copy it out without a second surface.
// Build the OS_Vk resample descriptor for one of our own images. OS_Vk reads Width/Height/Format from
// this (the NR override makes it size from the images, not the current feature).
static VkImageInfo ImageInfoOf(const OwnedImage& img)
{
    VkImageInfo info {};
    info.ImageView = img.view;
    info.Image = img.image;
    info.SubresourceRange = VkImageSubresourceRange { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    info.Format = img.format;
    info.Width = img.width;
    info.Height = img.height;
    return info;
}

bool CreateImageOn(VkDevice device, VkPhysicalDevice physicalDevice, OwnedImage& img, uint32_t width, uint32_t height,
                   VkFormat format, bool readWrite, bool* lost = nullptr, bool storage = true)
{
    DestroyImageOn(device, img);
    const auto failed = [lost](VkResult result)
    {
        if (lost && result == VK_ERROR_DEVICE_LOST)
            *lost = true;
        return result != VK_SUCCESS;
    };

    VkImageCreateInfo info {};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = { width, height, 1 };
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = (storage ? VK_IMAGE_USAGE_STORAGE_BIT : 0) | VK_IMAGE_USAGE_SAMPLED_BIT |
                 VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (failed(vkCreateImage(device, &info, nullptr, &img.image)))
    {
        LOG_ERROR("DLSS-NR Vulkan: could not create a {}x{} image", width, height);
        return false;
    }

    VkMemoryRequirements req {};
    vkGetImageMemoryRequirements(device, img.image, &req);

    VkMemoryAllocateInfo alloc {};
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex =
        FindMemoryTypeIndexOn(physicalDevice, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (alloc.memoryTypeIndex == UINT32_MAX || failed(vkAllocateMemory(device, &alloc, nullptr, &img.memory)) ||
        failed(vkBindImageMemory(device, img.image, img.memory, 0)))
    {
        LOG_ERROR("DLSS-NR Vulkan: could not back a {}x{} image", width, height);
        if (!lost || !*lost)
            DestroyImageOn(device, img);
        return false;
    }

    VkImageViewCreateInfo view {};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = img.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    if (failed(vkCreateImageView(device, &view, nullptr, &img.view)))
    {
        LOG_ERROR("DLSS-NR Vulkan: could not view a {}x{} image", width, height);
        if (!lost || !*lost)
            DestroyImageOn(device, img);
        return false;
    }

    img.width = width;
    img.height = height;
    img.format = format;
    img.layout = VK_IMAGE_LAYOUT_UNDEFINED;

    // The NGX wrapper. Filled once, because none of it changes until the image is recreated.
    img.ngx.Type = NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW;
    img.ngx.Resource.ImageViewInfo.ImageView = img.view;
    img.ngx.Resource.ImageViewInfo.Image = img.image;
    img.ngx.Resource.ImageViewInfo.SubresourceRange = view.subresourceRange;
    img.ngx.Resource.ImageViewInfo.Format = format;
    img.ngx.Resource.ImageViewInfo.Width = width;
    img.ngx.Resource.ImageViewInfo.Height = height;
    img.ngx.ReadWrite = readWrite;

    return true;
}

bool CreateImage(OwnedImage& img, uint32_t width, uint32_t height, VkFormat format, bool readWrite)
{
    return CreateImageOn(g_vk.device, g_vk.physicalDevice, img, width, height, format, readWrite);
}

// Permanently mapped, coherent readback slots. Mapping alone does not establish completion;
// consumption additionally requires retirement of the recording that owns the sample.
bool MeterReadbackReady(unsigned long long slot)
{
    return g_vk.meterReadback[slot] != VK_NULL_HANDLE && g_vk.meterReadbackMemory[slot] != VK_NULL_HANDLE &&
           g_vk.meterMapped[slot] != nullptr;
}

bool CreateMeterReadback()
{
    for (unsigned long long i = 0; i < kMeterSlots; ++i)
    {
        if (MeterReadbackReady(i))
            continue;

        // Publish only a fully bound, mapped slot. A failed attempt owns only these
        // locals, so a retry can complete the ring without disturbing earlier slots.
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mapped = nullptr;

        VkBufferCreateInfo info {};
        info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        info.size = kMeterBytes;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (vkCreateBuffer(g_vk.device, &info, nullptr, &buffer) != VK_SUCCESS)
        {
            LOG_WARN("DLSS-NR Vulkan: could not create the exposure readback buffer");
            return false;
        }

        VkMemoryRequirements req {};
        vkGetBufferMemoryRequirements(g_vk.device, buffer, &req);

        VkMemoryAllocateInfo alloc {};
        alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc.allocationSize = req.size;
        alloc.memoryTypeIndex = FindMemoryTypeIndex(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

        if (alloc.memoryTypeIndex == UINT32_MAX ||
            vkAllocateMemory(g_vk.device, &alloc, nullptr, &memory) != VK_SUCCESS)
        {
            // Allocation failure transfers no ownership; its output is unspecified.
            LOG_WARN("DLSS-NR Vulkan: could not back the exposure readback buffer");
            vkDestroyBuffer(g_vk.device, buffer, nullptr);
            return false;
        }

        if (vkBindBufferMemory(g_vk.device, buffer, memory, 0) != VK_SUCCESS ||
            vkMapMemory(g_vk.device, memory, 0, kMeterBytes, 0, &mapped) != VK_SUCCESS)
        {
            LOG_WARN("DLSS-NR Vulkan: could not back the exposure readback buffer");
            vkDestroyBuffer(g_vk.device, buffer, nullptr);
            vkFreeMemory(g_vk.device, memory, nullptr);
            return false;
        }

        g_vk.meterReadback[i] = buffer;
        g_vk.meterReadbackMemory[i] = memory;
        g_vk.meterMapped[i] = mapped;
    }

    return true;
}

void DestroyMeterReadback()
{
    for (unsigned long long i = 0; i < kMeterSlots; ++i)
    {
        if (g_vk.meterReadbackMemory[i] != VK_NULL_HANDLE && g_vk.meterMapped[i] != nullptr)
            vkUnmapMemory(g_vk.device, g_vk.meterReadbackMemory[i]);

        if (g_vk.meterReadback[i] != VK_NULL_HANDLE)
            vkDestroyBuffer(g_vk.device, g_vk.meterReadback[i], nullptr);

        if (g_vk.meterReadbackMemory[i] != VK_NULL_HANDLE)
            vkFreeMemory(g_vk.device, g_vk.meterReadbackMemory[i], nullptr);

        g_vk.meterMapped[i] = nullptr;
        g_vk.meterReadbackMemory[i] = VK_NULL_HANDLE;
        g_vk.meterReadback[i] = VK_NULL_HANDLE;
    }

    g_vk.meterFrames = 0;
}

std::optional<VkMeterReadback::Reservation> ReserveMeterReadback(const VkRecording::Ticket& recording)
{
    uint32_t readyMask = 0;
    for (uint32_t slot = 0; slot < kMeterSlots; ++slot)
        if (MeterReadbackReady(slot))
            readyMask |= uint32_t { 1 } << slot;

    auto reservation = g_vk.meterPending.Reserve(readyMask);
    if (!reservation)
        return std::nullopt;
    try
    {
        if (!VkRecording::Recordings().Pin(recording, { reservation->pin }))
        {
            g_vk.meterPending.Cancel(*reservation);
            return std::nullopt;
        }
    }
    catch (const std::bad_alloc&)
    {
        g_vk.meterPending.Cancel(*reservation);
        return std::nullopt;
    }

    // This slot is exclusively CPU-owned until the new recording can be submitted.
    // A discarded recording leaves zero, which the exposure validity gate rejects.
    const float unwritten = 0.0f;
    std::memcpy(g_vk.meterMapped[reservation->slot], &unwritten, sizeof(unwritten));
    return reservation;
}

void ConsumeMeterReadback()
{
    float newest = 0.0f;
    uint64_t newestSerial = g_vk.meterAcceptedSerial;
    for (uint32_t slot = 0; slot < kMeterSlots; ++slot)
    {
        const auto sample = g_vk.meterPending.TakeRetired(slot);
        if (!sample || !sample->usable || sample->serial <= newestSerial || !MeterReadbackReady(slot))
            continue;

        // TakeRetired acquires the reset/free thread's retirement publication. Legal retirement
        // proves the old recording is no longer pending and cannot be submitted again. The
        // executed copy's transfer-to-host barrier supplies visibility in this coherent mapping.
        float measured = 0.0f;
        std::memcpy(&measured, g_vk.meterMapped[slot], sizeof(measured));
        if (DlssNr::Exposure::ValidSample(measured))
        {
            newest = measured;
            newestSerial = sample->serial;
        }
    }
    if (newestSerial == g_vk.meterAcceptedSerial)
        return;

    g_vk.meterAcceptedSerial = newestSerial;
    g_vk.gameExposure = newest;
    const float implied = DlssNr::Exposure::PreExposure(g_vk.gamePreExposure) / newest;
    if (g_vk.exposureLatch.Observe(implied))
    {
        LOG_WARN("DLSS-NR Vulkan: the game's exposure is not usable (implied white point as low as {:.4f} "
                 "and as high as {:.1f}; {} readings below 0.02, {} above 512); using paper white for "
                 "the rest of the session",
                 g_vk.exposureLatch.Lowest(), g_vk.exposureLatch.Highest(), g_vk.exposureLatch.LowCount(),
                 g_vk.exposureLatch.HighCount());
    }
}

void ForgetMeterReadback()
{
    // ForgetDevice is not completion evidence. Drop all pending samples and mapped handles
    // before its pin destruction can publish retirement. This path never calls the dead device.
    g_vk.meterPending.Abandon();
    for (uint32_t slot = 0; slot < kMeterSlots; ++slot)
    {
        g_vk.meterReadback[slot] = VK_NULL_HANDLE;
        g_vk.meterReadbackMemory[slot] = VK_NULL_HANDLE;
        g_vk.meterMapped[slot] = nullptr;
    }
    g_vk.meterAcceptedSerial = 0;
    g_vk.meterFrames = 0;
}

// A layout transition with the access masks that go with it. Vulkan has no equivalent of D3D12's
// state promotion, so every read and every write says which layout it needs and this is how it gets
// there. Tracked per image so a no-op transition is not recorded.
void Transition(VkCommandBuffer cmd, OwnedImage& img, VkImageLayout to)
{
    if (img.image == VK_NULL_HANDLE || img.layout == to)
        return;

    VkImageMemoryBarrier barrier {};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = img.layout;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = img.image;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &barrier);

    img.layout = to;
}

// Only images whose contents are fully replaced by this frame. A discarded command buffer never executed its
// transitions, so no layout recorded by an earlier frame is evidence for this one.
void BeginRouteRecording()
{
    for (OwnedImage* image : { &g_vk.proxy, &g_vk.keep, &g_vk.proxySmall, &g_vk.output, &g_vk.outputNative, &g_vk.meter,
                               &g_vk.depthMatched, &g_vk.motionMatched, &g_vk.reapplied })
        image->layout = VK_IMAGE_LAYOUT_UNDEFINED;
}

// A resource the game owns. Its layout is the game's business, so this records the transition and
// puts it back exactly as it was rather than tracking it.
void TransitionForeign(VkCommandBuffer cmd, VkImage image, VkImageSubresourceRange range, VkImageLayout from,
                       VkImageLayout to)
{
    if (image == VK_NULL_HANDLE || from == to)
        return;

    VkImageMemoryBarrier barrier {};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = range;
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &barrier);
}

// Merged layout transitions, behind [DlssNr] LeanBarriers (docs/dlssnr/design/lean-barriers.md).
// Ported from wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass, NR v0.10.2 (commit fbe0009f, GPL-3.0), where
// adjacent transitions were issued as one vkCmdPipelineBarrier call. The barriers, their order, stages
// and access masks are exactly what the single Transition() calls would have recorded; only the number
// of driver calls shrinks. Off (the default), each entry is recorded by Transition() as before.
//
// Entries must be adjacent in the command stream: the merged call is recorded where the last entry's
// single call would have been. Every Transition() barrier uses ALL_COMMANDS stages and the same
// read/write masks on both sides, so one call with the same ordered array is equivalent.
struct TransitionBatchItem
{
    OwnedImage* image;
    VkImageLayout to;
};

void TransitionBatch(VkCommandBuffer cmd, bool lean, std::initializer_list<TransitionBatchItem> items)
{
    if (!lean)
    {
        for (const auto& item : items)
            Transition(cmd, *item.image, item.to);
        return;
    }

    VkImageMemoryBarrier barriers[8] {};
    uint32_t count = 0;
    for (const auto& item : items)
    {
        OwnedImage& img = *item.image;
        if (img.image == VK_NULL_HANDLE || img.layout == item.to)
            continue;

        VkImageMemoryBarrier& barrier = barriers[count++];
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = img.layout;
        barrier.newLayout = item.to;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = img.image;
        barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;

        img.layout = item.to;
    }

    if (count > 0)
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr,
                             0, nullptr, count, barriers);
}

// ---------------------------------------------------------------------------------------------
// Bring-up
// ---------------------------------------------------------------------------------------------

// nullptr when the forwarder is loaded and usable, otherwise why not. Tried once per process: a forwarder that is
// missing or from another build stays so.
const char* LoadForwarderShared()
{
    std::lock_guard<std::mutex> lock(g_fwd.mutex);

    if (g_fwd.tried)
        return g_fwd.failure;

    g_fwd.tried = true;

    // Before the forwarder is loaded: another producer in the process gets NR for the session
    // (DlssNr_Consumers.h), and NR is now off as with the toggle key.
    if (DlssNr::Consumers::HandOverIfCompeting())
        return g_fwd.failure = "Neural Rendering is handed to another add-on in this process ([DlssNr] YieldToAddons)";

    auto path = Util::FindFilePath(Util::DllPath().remove_filename(), "nvngx.dll_dlssnr.dll");

    if (!path.has_value())
        path = Util::FindFilePath(Util::ExePath().remove_filename(), "nvngx.dll_dlssnr.dll");

    if (!path.has_value())
        return g_fwd.failure = "nvngx.dll_dlssnr.dll was not found beside OptiScaler or the game";

    g_fwd.module = LoadLibraryW(path->wstring().c_str());

    if (g_fwd.module == nullptr)
        return g_fwd.failure = "the forwarder would not load";

    g_fwd.probe = (PFN_VkProbe) GetProcAddress(g_fwd.module, "dlssnr_vk_probe");
    g_fwd.init = (PFN_VkInit) GetProcAddress(g_fwd.module, "dlssnr_vk_init");
    g_fwd.create = (PFN_VkCreate) GetProcAddress(g_fwd.module, "dlssnr_vk_create");
    g_fwd.lastCreate = (const int*) GetProcAddress(g_fwd.module, "dlssnr_vk_last_create");
    g_fwd.evaluate = (PFN_VkEvaluate) GetProcAddress(g_fwd.module, "dlssnr_vk_evaluate");
    g_fwd.release = (PFN_VkRelease) GetProcAddress(g_fwd.module, "dlssnr_vk_release");
    g_fwd.faultState = (int (*)(unsigned long*, void**)) GetProcAddress(g_fwd.module, "dlssnr_fault_state");
    // Optional, and shared with the D3D12 path: one global slot inside the forwarder.
    g_fwd.setFloatSlot = (PFN_NrSetFloatSlot) GetProcAddress(g_fwd.module, "dlssnr_call_set_float_slot");
    g_fwd.probeFloat = (PFN_NrProbeFloat) GetProcAddress(g_fwd.module, "dlssnr_call_probe_float");
    g_fwd.shutdown = (int(__cdecl*)(void*)) GetProcAddress(g_fwd.module, "dlssnr_vk_shutdown");
    g_fwd.queryStats = (int (*)(void*, unsigned long long*)) GetProcAddress(g_fwd.module, "dlssnr_vk_query_stats");
    g_fwd.lastStatsResult = (const int*) GetProcAddress(g_fwd.module, "dlssnr_last_stats_result");

    if (g_fwd.init == nullptr || g_fwd.create == nullptr || g_fwd.evaluate == nullptr)
        return g_fwd.failure = "the forwarder is missing its Vulkan entry points";

    // The same refusal the D3D12 loader makes, for the same reason: the export names have outlived
    // several argument lists, so an old forwarder resolves and then misreads every argument past the
    // fourth. See kDlssNrForwarderAbi.
    const auto* forwarderAbi = (const int*) GetProcAddress(g_fwd.module, "dlssnr_abi_version");

    if (forwarderAbi == nullptr || *forwarderAbi != kDlssNrForwarderAbi)
    {
        LOG_ERROR("nvngx.dll_dlssnr.dll is version {} and this build needs {}; copy the forwarder from "
                  "the same build as OptiScaler",
                  forwarderAbi == nullptr ? 1 : *forwarderAbi, kDlssNrForwarderAbi);
        return g_fwd.failure = "nvngx.dll_dlssnr.dll is from a different build";
    }

    // The same announcement the D3D12 loader makes; a host too old to make it is refused by the
    // forwarder rather than mismatching its arguments in silence.
    if (const auto setHostAbi = (void(__cdecl*)(int)) GetProcAddress(g_fwd.module, "dlssnr_set_host_abi"))
        setHostAbi(kDlssNrForwarderAbi);

    // Same check the D3D12 loader makes, once per process either way.
    DlssNr::Consumers::WarnIfCompeting();

    return nullptr;
}

bool LoadForwarder()
{
    if (const char* why = LoadForwarderShared())
    {
        Fail(why);
        return false;
    }

    return true;
}

// Whether the forwarder has caught a fault inside the model, and the description of it. Shared by both owners: the
// forwarder refuses every call after the first fault, whoever made it.
bool ModelFaulted(std::string* description)
{
    unsigned long code = 0;
    void* address = nullptr;

    if (g_fwd.faultState == nullptr || g_fwd.faultState(&code, &address) == 0)
        return false;

    if (description != nullptr)
        *description = DlssNr::ModelLog::DescribeFault(code, address);

    return true;
}

// Where this parameter block keeps floats. The same probe as DlssNr_Dx12's DiscoverFloatSlot, for
// the reason documented there: the header's slot is not where the driver's own block keeps them.
// This path never ran it, so every float the model was given went into a slot that discards it.
void DiscoverFloatSlotFor(bool& known, NVSDK_NGX_Parameter* params)
{
    if (known || params == nullptr || g_fwd.probeFloat == nullptr || g_fwd.setFloatSlot == nullptr)
        return;

    known = true;

    static const char* kProbeKey = "DLSSNR.OptiScalerFloatProbe";
    static const int kCandidates[] = { 1, 2, 5, 6, 7, 4, 3, 0 };
    const float expected = 0.375f; // exact in binary, so the round trip is exact or it is wrong

    for (int slot : kCandidates)
    {
        float readBack = 0.0f;
        g_fwd.probeFloat(params, kProbeKey, expected, slot);

        if (params->Get(kProbeKey, &readBack) == NVSDK_NGX_Result_Success && readBack == expected)
        {
            g_fwd.setFloatSlot(slot);
            LOG_INFO("DLSS-NR Vulkan: float parameters go through vtable slot {}", slot);
            return;
        }
    }

    LOG_ERROR("DLSS-NR Vulkan could not find the float setter: the motion vector scale, intensity, "
              "local structure, local tone and skin structure will have no effect. The uint "
              "parameters still apply.");
}

void DiscoverFloatSlot(NVSDK_NGX_Parameter* params) { DiscoverFloatSlotFor(g_vk.floatSlotKnown, params); }

// Whether a format can hold linear, open-ended light. A frame the game already tone mapped has white
// at 1 and must not be encoded a second time; an 8-bit or normalised format cannot be scene-referred
// whatever the game says. The D3D12 path asks the same question of DXGI formats.
bool FormatCanHoldLinearHdr(VkFormat format)
{
    switch (format)
    {
    case VK_FORMAT_R16G16B16A16_SFLOAT:
    case VK_FORMAT_R32G32B32A32_SFLOAT:
    case VK_FORMAT_R16G16B16_SFLOAT:
    case VK_FORMAT_R32G32B32_SFLOAT:
    case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
    case VK_FORMAT_E5B9G9R9_UFLOAT_PACK32:
        return true;
    default:
        return false;
    }
}

// The create flags the game gave its own upscaler, which is where HDR and inverted depth are stated.
// Read from the parameter block rather than configured, because they describe the game's buffers and
// getting either wrong is silent: an encoded frame encoded twice, or depth read backwards.
unsigned int GameCreateFlags(NVSDK_NGX_Parameter* params)
{
    unsigned int flags = 0;

    if (params != nullptr)
        params->Get(NVSDK_NGX_Parameter_DLSS_Feature_Create_Flags, &flags);

    return flags;
}

// Whether the guide resample can run on this frame (reduced-scale-guides-vk.md): the regions non-empty, the pass made
// on the device, its two images at the working size, and the game's views ones the shader may read. nullptr if so,
// otherwise why not. Records nothing: called before the frame's first command, so a refusal leaves the command buffer
// as the route found it.
// The first wait after a transient failure, and the longest: one second doubling to a minute, so memory pressure that
// passes is tried again without a resize, and one that does not costs a try a minute.
constexpr uint64_t kGuideRetryFirstMs = 1000;
constexpr uint64_t kGuideRetryMaxMs = 60000;

// A transient failure: said by the caller, tried again once the backoff has passed.
const char* GuideMatchTransient(std::string why)
{
    const uint64_t wait =
        std::min<uint64_t>(kGuideRetryMaxMs, kGuideRetryFirstMs << std::min(g_vk.guideMatchFailures, 6u));
    ++g_vk.guideMatchFailures;
    g_vk.guideMatchTransient = std::move(why) + " (tried again in " + std::to_string(wait / 1000) + " s)";
    g_vk.guideMatchRetryMs = OwnerNowMs() + wait;
    return g_vk.guideMatchTransient.c_str();
}

// Transfer an already unreferenced route image to DeferredRelease. Recording quiescence is the lifetime proof;
// the existing time/present delay is only additional deferral. Device teardown drains or abandons its callbacks.
void RetireImage(OwnedImage& img)
{
    const VkDevice device = g_vk.device;

    if (device != VK_NULL_HANDLE &&
        (img.image != VK_NULL_HANDLE || img.view != VK_NULL_HANDLE || img.memory != VK_NULL_HANDLE))
    {
        DeferredRelease::Enqueue(
            [device, view = img.view, image = img.image, memory = img.memory]()
            {
                if (view != VK_NULL_HANDLE)
                    vkDestroyImageView(device, view, nullptr);
                if (image != VK_NULL_HANDLE)
                    vkDestroyImage(device, image, nullptr);
                if (memory != VK_NULL_HANDLE)
                    vkFreeMemory(device, memory, nullptr);
            },
            (uint64_t) device);
    }

    img = OwnedImage {};
}

// How many passes repeat the model's change on this frame, their pass and image made. Records nothing. One model runs
// on this route, so only the passes right after the first count. A failure leaves the plain answer, and an allocation
// is tried again after a minute.
uint32_t PrepareReapply(uint32_t workWidth, uint32_t workHeight)
{
    const auto& cfg = *Config::Instance();
    const uint32_t run =
        cfg.DlssNrPasses.value_or_default() > 1 ? DlssNr::Reapply::Run(cfg.GetDlssNrPassSnapshot(), 1) : 0;

    static uint32_t said = 0;
    if (run != said)
    {
        said = run;
        LOG_INFO("DLSS-NR Vulkan: {} passes repeat the model's change", run);
    }

    if (run == 0 || (g_vk.reapply.Ready() && g_vk.reapplied.Valid()))
        return run;

    if (OwnerNowMs() < g_vk.reapplyRetryMs)
        return 0;

    std::string why;
    bool lost = false;
    const VkResult made = g_vk.reapply.Create(g_vk.device, why);
    if (made == VK_SUCCESS)
    {
        if (CreateImageOn(g_vk.device, g_vk.physicalDevice, g_vk.reapplied, workWidth, workHeight,
                          DlssNr_Reapply_Vk::kFormat, true, &lost))
            return run;

        why = "its image could not be allocated";
        // Never recorded, so a half-made image is freed at once, unless the device took it along
        if (lost)
            g_vk.reapplied = OwnedImage {};
        else
            DestroyImage(g_vk.reapplied);
    }

    const bool permanent = lost || made == VK_ERROR_DEVICE_LOST || made == VK_ERROR_EXTENSION_NOT_PRESENT;
    g_vk.reapplyRetryMs = permanent ? UINT64_MAX : OwnerNowMs() + 60000;
    LOG_WARN("DLSS-NR Vulkan: the change is not repeated: {}", why);
    return 0;
}

// The model's change once more for each pass in the run, into the texture it returns, readable by whatever comes next.
OwnedImage* RecordReapply(VkCommandBuffer cmd, OwnedImage& shown, uint32_t run)
{
    const auto& cfg = *Config::Instance();

    TransitionBatch(cmd, cfg.DlssNrLeanBarriers.value_or_default(),
                    { { &shown, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                      { &g_vk.output, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                      { &g_vk.reapplied, VK_IMAGE_LAYOUT_GENERAL } });

    const float gain = DlssNr::Reapply::SanitizeGain(cfg.DlssNrReapplyGain.value_or_default());
    g_vk.reapply.Record(cmd, g_vk.output.view, shown.view, g_vk.reapplied.view,
                        { g_vk.workWidth, g_vk.workHeight, static_cast<float>(run) * gain });

    Transition(cmd, g_vk.reapplied, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return &g_vk.reapplied;
}

const char* PrepareGuideMatch(const NVSDK_NGX_Resource_VK& depth, const NVSDK_NGX_Resource_VK& motion,
                              DlssNr::RenderSizeSource geometry, const DlssNr::GuideMatch::Region& depthRegion,
                              const DlssNr::GuideMatch::Region& motionRegion, uint32_t workWidth, uint32_t workHeight)
{
    if (const char* why = DlssNr::GuideMatch::Vk::RegionRefusal(depthRegion, motionRegion))
        return why;

    if (const char* why = DlssNr::GuideMatch::GeometryRefusal(geometry == DlssNr::RenderSizeSource::Incomplete,
                                                              geometry == DlssNr::RenderSizeSource::Stale))
        return why;

    if (!g_vk.guideMatchDeviceFailure.empty())
        return g_vk.guideMatchDeviceFailure.c_str();

    // A transient failure waits out its backoff, then is tried again from scratch.
    if (!g_vk.guideMatchTransient.empty())
    {
        if (OwnerNowMs() < g_vk.guideMatchRetryMs)
            return g_vk.guideMatchTransient.c_str();

        g_vk.guideMatchTransient.clear();
    }

    // The outputs' support depends on the working size too (an image's largest extent), so a refusal here is tried
    // again after the next resize, as an allocation failure is.
    if (!g_vk.guideMatchSizeFailure.empty())
        return g_vk.guideMatchSizeFailure.c_str();

    if (const char* why = DlssNr_GuideMatch_Vk::Unsupported(g_vk.physicalDevice, workWidth, workHeight))
    {
        g_vk.guideMatchSizeFailure = why;
        return g_vk.guideMatchSizeFailure.c_str();
    }

    if (!g_vk.guideMatch.Ready())
    {
        std::string why;
        bool stable = false;
        if (!g_vk.guideMatch.Create(g_vk.device, g_vk.physicalDevice, why, &stable))
        {
            // Lost, or a device without push descriptors: nothing to try again on this device. Otherwise an
            // allocation, which may pass.
            if (!stable && !g_vk.guideMatch.Lost())
                return GuideMatchTransient("the pass could not be made: " + why);

            g_vk.guideMatchDeviceFailure =
                "the pass could not be made: " + why + (g_vk.guideMatch.Lost() ? " (the device is lost)" : "");
            return g_vk.guideMatchDeviceFailure.c_str();
        }

        LOG_INFO("DLSS-NR Vulkan: the guide resample is up (push constants {} bytes, {} push descriptors)",
                 sizeof(DlssNr::GuideMatch::Vk::Push), DlssNr::GuideMatch::Vk::kPushDescriptors);
    }

    if (!g_vk.depthMatched.Valid() || !g_vk.motionMatched.Valid())
    {
        // Created readable only: they are the model's inputs. Never recorded yet, so a half-made pair is freed at once
        // -- unless the device was lost on the way, which abandons it as every other object of a lost device is.
        bool lost = false;
        if (!CreateImageOn(g_vk.device, g_vk.physicalDevice, g_vk.depthMatched, workWidth, workHeight,
                           DlssNr::GuideMatch::Vk::kDepthFormat, false, &lost) ||
            !CreateImageOn(g_vk.device, g_vk.physicalDevice, g_vk.motionMatched, workWidth, workHeight,
                           DlssNr::GuideMatch::Vk::kMotionFormat, false, &lost))
        {
            if (lost)
            {
                g_vk.depthMatched = OwnedImage {};
                g_vk.motionMatched = OwnedImage {};
                g_vk.guideMatchDeviceFailure = "the device was lost while the working-size guides were allocated";
                return g_vk.guideMatchDeviceFailure.c_str();
            }

            DestroyImage(g_vk.depthMatched);
            DestroyImage(g_vk.motionMatched);
            return GuideMatchTransient("its working-size images could not be allocated");
        }
    }

    g_vk.guideMatchFailures = 0;

    if (depth.Type != NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW ||
        motion.Type != NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW ||
        depth.Resource.ImageViewInfo.ImageView == VK_NULL_HANDLE ||
        motion.Resource.ImageViewInfo.ImageView == VK_NULL_HANDLE)
        return "the game's depth or motion is not an image view";

    return g_vk.guideMatch.InputRefusal(
        depth.Resource.ImageViewInfo.Format, depth.Resource.ImageViewInfo.SubresourceRange,
        motion.Resource.ImageViewInfo.Format, motion.Resource.ImageViewInfo.SubresourceRange);
}

// When a refusal for a reason of the frame's own is looked at again: soon at first, then less and less often, so a
// condition that lasts lets the present host have the model in between (the gaps grow past kAfterUpscaleIdleMs).
uint64_t FrameRefusalRetryMs()
{
    const uint64_t wait = std::min<uint64_t>(kGuideRetryMaxMs, kGuideRetryFirstMs << std::min(g_vk.frameRefusals, 6u));
    ++g_vk.frameRefusals;
    return OwnerNowMs() + wait;
}

// What identifies the frames a refusal was for, before the route asks for the model: the device, the frame and
// working sizes, the game's guide images and their formats.
void GuideRefusalShape(uint32_t (&shape)[8], uint32_t width, uint32_t height, uint32_t workWidth, uint32_t workHeight,
                       const NVSDK_NGX_Resource_VK& depth, const NVSDK_NGX_Resource_VK& motion)
{
    const uint32_t values[8] = { width,
                                 height,
                                 workWidth,
                                 workHeight,
                                 depth.Resource.ImageViewInfo.Width,
                                 depth.Resource.ImageViewInfo.Height,
                                 motion.Resource.ImageViewInfo.Width,
                                 motion.Resource.ImageViewInfo.Height };
    std::copy(std::begin(values), std::end(values), std::begin(shape));
}

void NoteGuideRefusal(VkDevice device, uint32_t width, uint32_t height, uint32_t workWidth, uint32_t workHeight,
                      const NVSDK_NGX_Resource_VK& depth, const NVSDK_NGX_Resource_VK& motion, bool transient,
                      uint64_t retryMs)
{
    auto& r = g_vk.guideRefusal;
    r.active = true;
    r.transient = transient;
    r.retryMs = retryMs;
    r.device = device;
    GuideRefusalShape(r.shape, width, height, workWidth, workHeight, depth, motion);
    r.depthFormat = depth.Resource.ImageViewInfo.Format;
    r.motionFormat = motion.Resource.ImageViewInfo.Format;
}

// Whether a refusal is looked at again by itself (an allocation, or a reason of the frame's own) or stands until the
// frames change (a device without push descriptors, outputs the device cannot hold at this size).
bool GuideRefusalRetries(const char* why)
{
    return why != g_vk.guideMatchDeviceFailure.c_str() && why != g_vk.guideMatchSizeFailure.c_str();
}

uint64_t GuideRefusalRetryMs(const char* why)
{
    return why == g_vk.guideMatchTransient.c_str() ? g_vk.guideMatchRetryMs : FrameRefusalRetryMs();
}

// Whether this evaluate is one more frame of a refusal that stands: then the route returns before asking for the
// model. A changed shape, MatchGuides switched off, or a transient refusal's retry falling due asks again.
bool GuideRefusalStandsDown(VkDevice device, uint32_t width, uint32_t height, uint32_t workWidth, uint32_t workHeight,
                            const NVSDK_NGX_Resource_VK& depth, const NVSDK_NGX_Resource_VK& motion)
{
    const auto& r = g_vk.guideRefusal;
    if (!r.active || !Config::Instance()->DlssNrMatchGuides.value_or_default())
        return false;

    uint32_t shape[8] {};
    GuideRefusalShape(shape, width, height, workWidth, workHeight, depth, motion);
    if (r.device != device || !std::equal(std::begin(shape), std::end(shape), std::begin(r.shape)) ||
        r.depthFormat != depth.Resource.ImageViewInfo.Format || r.motionFormat != motion.Resource.ImageViewInfo.Format)
        return false;

    return !r.transient || OwnerNowMs() < r.retryMs;
}

// Said once per reason for the session, not per frame: a refusal can hold for the whole session, and two reasons can
// alternate (a game handing over two kinds of view).
void SayGuideRefusal(const char* why, uint32_t workWidth, uint32_t workHeight)
{
    static std::vector<std::string> said;

    if (why == nullptr || std::find(said.begin(), said.end(), why) != said.end())
        return;

    said.emplace_back(why);
    LOG_WARN(
        "DLSS-NR Vulkan guides: larger than the {}x{} model and the resample cannot run ({}); the model is not run "
        "on these frames rather than handed frame-size guides (WorkingScale=1 or MatchGuides=false runs it)",
        workWidth, workHeight, why);
}

// ---------------------------------------------------------------------------------------------
// Zero-motion detection (docs/dlssnr/design/zero-motion-detection.md, "Vulkan"). Reached only with ZeroGuideReset on,
// except the three that end the probe's objects with the route's (ForgetMotionProbe, AbandonMotionProbeReadbacks,
// DestroyMotionProbe), which find nothing to do when the key never was. All under g_vkMutex; none waits for the GPU.
// ---------------------------------------------------------------------------------------------

// A slot is usable once its grid, buffer, memory and mapping all exist. Mapping proves nothing about completion: a slot
// is read only once its recording retired (DlssNr_VkMotionProbe.h).
bool MotionProbeSlotReady(uint32_t slot)
{
    const auto& probe = g_vk.motionProbe;
    return probe.grid[slot].Valid() && probe.readback[slot] != VK_NULL_HANDLE && probe.memory[slot] != VK_NULL_HANDLE &&
           probe.mapped[slot] != nullptr;
}

uint32_t MotionProbeReadyMask()
{
    uint32_t mask = 0;
    for (uint32_t slot = 0; slot < VkMotionProbe::kSlots; ++slot)
        if (MotionProbeSlotReady(slot))
            mask |= uint32_t { 1 } << slot;
    return mask;
}

// The verdict loses its authority (DlssNr_VkMotionProbe.h, Lose); said when it held.
void LoseMotionVerdict(const char* why)
{
    if (g_vk.motionProbe.readbacks.Lose())
        LOG_INFO(
            "DLSS-NR Vulkan motion probe: the verdict on the game's motion vectors is dropped ({}); the model keeps "
            "its history until new probes find them all zero again",
            why);
}

// An evaluate the probe cannot observe: counted, the verdict dropped (it would otherwise go on acting on a field nobody
// is looking at), and each reason said once for the session.
void RefuseMotionProbe(const char* why)
{
    static std::vector<std::string> said;

    ++g_vk.motionProbe.refused;
    LoseMotionVerdict("the probe cannot observe these frames");

    if (std::find(said.begin(), said.end(), why) != said.end())
        return;

    said.emplace_back(why);
    LOG_INFO("DLSS-NR Vulkan motion probe: {}; the game's motion vectors are not checked on these frames", why);
}

// One slot's grid and readback buffer on this device. Never recorded yet, so what a failed attempt made is freed at
// once, unless the device was lost on the way, which abandons it as every other object of a lost device is. Only a
// whole slot is published.
bool CreateMotionProbeSlot(uint32_t slot, bool& lost)
{
    auto& probe = g_vk.motionProbe;

    if (!probe.grid[slot].Valid() &&
        !CreateImageOn(g_vk.device, g_vk.physicalDevice, probe.grid[slot], DlssNr::MotionProbe::kGrid,
                       DlssNr::MotionProbe::kGrid, DlssNr::MotionProbe::Vk::kGridFormat, true, &lost))
    {
        if (lost)
            probe.grid[slot] = OwnedImage {};
        return false;
    }

    if (probe.readback[slot] != VK_NULL_HANDLE)
        return true;

    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;

    VkBufferCreateInfo info {};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = DlssNr::MotionProbe::Vk::kReadbackBytes;
    info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VkResult result = vkCreateBuffer(g_vk.device, &info, nullptr, &buffer);
    if (result != VK_SUCCESS)
    {
        lost = result == VK_ERROR_DEVICE_LOST;
        return false;
    }

    VkMemoryRequirements req {};
    vkGetBufferMemoryRequirements(g_vk.device, buffer, &req);

    // 16 KB read on the CPU per probe: a cached type where the device has one. Coherent always, as the meter's: the
    // copy's transfer-to-host barrier is the whole visibility argument, with no invalidate.
    VkMemoryAllocateInfo alloc {};
    alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    alloc.allocationSize = req.size;
    alloc.memoryTypeIndex = FindMemoryTypeIndex(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                                        VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
    if (alloc.memoryTypeIndex == UINT32_MAX)
        alloc.memoryTypeIndex = FindMemoryTypeIndex(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    result = alloc.memoryTypeIndex == UINT32_MAX ? VK_ERROR_FEATURE_NOT_PRESENT
                                                 : vkAllocateMemory(g_vk.device, &alloc, nullptr, &memory);
    // A failed allocation transfers no ownership; its output is unspecified and never freed.
    const bool allocated = result == VK_SUCCESS;
    if (result == VK_SUCCESS)
        result = vkBindBufferMemory(g_vk.device, buffer, memory, 0);
    if (result == VK_SUCCESS)
        result = vkMapMemory(g_vk.device, memory, 0, DlssNr::MotionProbe::Vk::kReadbackBytes, 0, &mapped);

    if (result != VK_SUCCESS)
    {
        lost = result == VK_ERROR_DEVICE_LOST;
        if (!lost)
        {
            if (allocated)
                vkFreeMemory(g_vk.device, memory, nullptr);
            vkDestroyBuffer(g_vk.device, buffer, nullptr);
        }
        return false;
    }

    probe.readback[slot] = buffer;
    probe.memory[slot] = memory;
    probe.mapped[slot] = mapped;
    return true;
}

// The pass and every slot on this device: nullptr when they are up, otherwise why not. A failure stands for the device
// (tried again after a device change or a hand-back), as the D3D12 probe keeps a failed pass rather than rebuild it on
// every frame.
const char* MakeMotionProbe()
{
    auto& probe = g_vk.motionProbe;

    if (!probe.deviceFailure.empty())
        return probe.deviceFailure.c_str();

    if (!probe.pass.Ready())
    {
        std::string why;
        if (const char* unsupported = DlssNr_MotionProbe_Vk::Unsupported(g_vk.physicalDevice))
            why = unsupported;
        else if (!probe.pass.Create(g_vk.device, g_vk.physicalDevice, why) && probe.pass.Lost())
            why += " (the device is lost)";

        if (!probe.pass.Ready())
        {
            probe.deviceFailure = "the probe could not be built on this device: " + why;
            return probe.deviceFailure.c_str();
        }

        LOG_INFO(
            "DLSS-NR Vulkan motion probe: up (push constants {} bytes, {} push descriptors, {} readback slots of {} "
            "bytes)",
            sizeof(DlssNr::MotionProbe::Vk::Push), DlssNr::MotionProbe::Vk::kPushDescriptors, VkMotionProbe::kSlots,
            DlssNr::MotionProbe::Vk::kReadbackBytes);
    }

    for (uint32_t slot = 0; slot < VkMotionProbe::kSlots; ++slot)
    {
        if (MotionProbeSlotReady(slot))
            continue;

        bool lost = false;
        if (!CreateMotionProbeSlot(slot, lost))
        {
            probe.deviceFailure = lost ? "the device was lost while the probe's readbacks were allocated"
                                       : "the probe's grids or readback buffers could not be allocated on this device";
            return probe.deviceFailure.c_str();
        }
    }

    return nullptr;
}

// What the probe does with this evaluate, decided before the frame's first command.
struct MotionProbePlan
{
    bool observable = false; // the probe can read this frame's guides; without that the verdict does not act
    bool due = false;        // a probe is recorded on this evaluate if a slot is free
    uint64_t seq = 0;        // this evaluate in the probe's count
    DlssNr::MotionProbe::Shape shape {};
};

// CPU only, every fallible step of the probe's: the bytecode, the recording (one execution at a time), the regions, the
// game's views, the pass and slots made on this device. Anything that stops it is a refusal, which drops the verdict.
// Never refuses NR.
MotionProbePlan PrepareMotionProbe(const VkRecording::Ticket& recording, const NVSDK_NGX_Resource_VK& depth,
                                   const NVSDK_NGX_Resource_VK& motion, const DlssNr::GuideMatch::Region& depthRegion,
                                   const DlssNr::GuideMatch::Region& motionRegion, bool motionLowResolution)
{
    auto& probe = g_vk.motionProbe;
    MotionProbePlan plan;
    plan.seq = probe.evaluates++;

    const char* why = [&]() -> const char*
    {
        if (!DlssNr_MotionProbe_Vk::Available())
            return "this build carries no probe shader";
        if (const char* refusal = VkMotionProbe::RecordingRefusal(recording.reuse))
            return refusal;
        if (const char* refusal = DlssNr::GuideMatch::Vk::RegionRefusal(depthRegion, motionRegion))
            return refusal;
        if (depth.Type != NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW ||
            motion.Type != NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW ||
            depth.Resource.ImageViewInfo.ImageView == VK_NULL_HANDLE ||
            motion.Resource.ImageViewInfo.ImageView == VK_NULL_HANDLE)
            return "the game's depth or motion is not an image view";
        if (const char* failure = MakeMotionProbe())
            return failure;
        return probe.pass.InputRefusal(
            depth.Resource.ImageViewInfo.Format, depth.Resource.ImageViewInfo.SubresourceRange,
            motion.Resource.ImageViewInfo.Format, motion.Resource.ImageViewInfo.SubresourceRange);
    }();

    if (why != nullptr)
    {
        RefuseMotionProbe(why);
        return plan;
    }

    plan.observable = true;

    if (probe.readbacks.Stale(plan.seq))
        LoseMotionVerdict("no probe has been read back for a while: the game holds every readback");

    plan.due = DlssNr::MotionProbe::Due(plan.seq);
    plan.shape = DlssNr::MotionProbe::Vk::ShapeOf(depthRegion, motionRegion, motionLowResolution);
    return plan;
}

// Whether this evaluate drops the model's history for the game's dead motion vectors: DlssNr_MotionProbe.h's rule, with
// the verdict only while the probe observes these frames and the verdict was formed on this device, recently.
bool MotionProbePolicyReset(VkDevice device, const MotionProbePlan& plan, bool zeroGuideReset, bool gameAskedReset)
{
    return plan.observable &&
           g_vk.motionProbe.readbacks.PolicyReset((uint64_t) device, plan.seq, zeroGuideReset, gameAskedReset);
}

// Admission, after the generation pin and before the frame's first command: a slot pinned to this recording, its
// buffer set to the sentinel. Every slot still held skips this probe; never a wait.
std::optional<VkMeterReadback::Reservation> ReserveMotionProbe(const VkRecording::Ticket& recording,
                                                               const MotionProbePlan& plan)
{
    auto& probe = g_vk.motionProbe;
    auto reservation = probe.readbacks.Reserve(recording, MotionProbeReadyMask(), probe.mapped, plan.seq, plan.shape);

    static bool saidHeld = false;
    if (!reservation && !saidHeld)
    {
        saidHeld = true;
        LOG_INFO(
            "DLSS-NR Vulkan motion probe: every readback is still held by a command buffer the game has not reset; "
            "probes are skipped until one is");
    }

    return reservation;
}

// The slots whose recordings retired, fed to the detector in recording order (same device only: the caller checks).
void ConsumeMotionProbe(bool zeroGuideReset)
{
    auto& probe = g_vk.motionProbe;
    probe.readbacks.Consume(
        (uint64_t) g_vk.device, probe.mapped, MotionProbeReadyMask(),
        [zeroGuideReset](DlssNr::MotionProbe::Event event, const DlssNr::MotionProbe::Reading& reading)
        { LOG_INFO("{}", DlssNr::MotionProbe::EventLine(event, reading, zeroGuideReset)); });
}

// The device is gone, or nothing proves its work done: every handle forgotten without a call, the pending slots with
// them (ForgetDevice is not completion evidence), and the verdict with the device it was read on.
void ForgetMotionProbe()
{
    auto& probe = g_vk.motionProbe;
    probe.readbacks.Abandon();
    for (uint32_t slot = 0; slot < VkMotionProbe::kSlots; ++slot)
    {
        probe.grid[slot] = OwnedImage {};
        probe.readback[slot] = VK_NULL_HANDLE;
        probe.memory[slot] = VK_NULL_HANDLE;
        probe.mapped[slot] = nullptr;
    }
    probe.pass.Abandon();
    probe.deviceFailure.clear();
    LoseMotionVerdict("the device it was read on is gone");
}

// A drained teardown is about to free the slots: their metadata goes first, so a pin retired by the registry forgetting
// the device is never taken for a completed probe.
void AbandonMotionProbeReadbacks() { g_vk.motionProbe.readbacks.Abandon(); }

// On a live device, once nothing the GPU runs can still use them (FreeRouteObjects' callers prove it, and every probe
// pin sits on a ticket that also pins the generation): the buffers freed, the grids and the pass through
// DeferredRelease as the guide resample's are, the verdict dropped with the objects it was read through.
void DestroyMotionProbe()
{
    auto& probe = g_vk.motionProbe;
    probe.readbacks.Abandon();
    for (uint32_t slot = 0; slot < VkMotionProbe::kSlots; ++slot)
    {
        if (g_vk.device != VK_NULL_HANDLE)
        {
            if (probe.memory[slot] != VK_NULL_HANDLE && probe.mapped[slot] != nullptr)
                vkUnmapMemory(g_vk.device, probe.memory[slot]);
            if (probe.readback[slot] != VK_NULL_HANDLE)
                vkDestroyBuffer(g_vk.device, probe.readback[slot], nullptr);
            if (probe.memory[slot] != VK_NULL_HANDLE)
                vkFreeMemory(g_vk.device, probe.memory[slot], nullptr);
        }
        probe.readback[slot] = VK_NULL_HANDLE;
        probe.memory[slot] = VK_NULL_HANDLE;
        probe.mapped[slot] = nullptr;
        RetireImage(probe.grid[slot]);
    }
    if (probe.pass.Ready() && probe.pass.Device() != VK_NULL_HANDLE)
    {
        const VkDevice owner = probe.pass.Device();
        DeferredRelease::Enqueue([retired = probe.pass]() mutable { retired.Destroy(); }, (uint64_t) owner);
    }
    probe.pass.Abandon();
    probe.deviceFailure.clear();
    LoseMotionVerdict("the route freed its objects on the device");
}

// Mask inspection, slice 0 (DlssNr_MaskInspection.h) has no producer on Vulkan: with [DlssNr] MaskInspection=log a
// Vulkan route says so once per process and observes nothing. Off, this is the config test.
DlssNr::MaskInspection::RouteNotice g_vkMaskInspectionNotice;

void SayMaskInspectionUnavailable(const Config& cfg)
{
    if (g_vkMaskInspectionNotice.Take(DlssNr::MaskInspection::Requested(cfg)))
        LOG_INFO("{}", DlssNr::MaskInspection::kVulkanUnavailable);
}

// Both Vulkan routes set the encode's Transfer here. Transfer 2's private DLSS is D3D12 only: sent as is, the shader
// would decode this path's plain answer as the carrier that DLSS writes; it runs matched residual instead
// (docs/dlssnr/design/dlss-enlargement.md).
void SetVulkanTransfer(DlssNrConstants& encode, const Config& cfg)
{
    encode.Transfer = Enlarge::VulkanTransfer(cfg.DlssNrTransfer.value_or_default());

    // The one statement all three Vulkan routes (after the upscaler, before it, the present host) run for each frame
    // they encode, so the mask inspection notice is said from here rather than from each route's body.
    SayMaskInspectionUnavailable(cfg);
}

// [DlssNr] ModelFile, or the default search as always (DlssNr_ModelFileFind.h).
std::optional<std::filesystem::path> FindSnippet()
{
    return DlssNr::ModelFile::Find(Util::DllPath().remove_filename());
}

} // namespace

// ---------------------------------------------------------------------------------------------

bool IsRunningVk() { return g_nativeActivity.Running(OwnerNowMs()); }

const char* FailureReasonVk() { return g_vk.reason.load(); }

unsigned long long FramesVk() { return g_vk.frames; }

std::optional<unsigned long long> ModelVramBytesVk()
{
    const uint64_t bytes = g_vk.modelVramBytes.load();
    if (!DlssNr::ModelStats::Known(bytes) || !IsRunningVk())
        return std::nullopt;
    return bytes;
}

bool ExposureOfferedVk() { return g_vk.exposureOffered; }

bool ExposureLatchedVk() { return g_vk.exposureLatch.Latched(); }

bool LinearHdrVk() { return g_vkLinearHdr.load(); }

std::optional<double> LastGpuTimeVk() { return g_vk.lastGpuTime; }

std::mutex& PairCaptureVkMutex() { return g_vkMutex; }

void EvaluateAfterUpscaleVk(VkCommandBuffer cmdBuffer, NVSDK_NGX_Parameter* params, VkInstance instance,
                            VkPhysicalDevice physicalDevice, VkDevice device)
{
    auto& cfg = *Config::Instance();

    if (!cfg.DlssNrEnabled.value_or_default())
    {
        g_vkResetOnReturn = true;
        SessionGuardOff();
        return;
    }

    if (cmdBuffer == VK_NULL_HANDLE || params == nullptr || device == VK_NULL_HANDLE ||
        physicalDevice == VK_NULL_HANDLE)
        return;

    // Another of the game's DLSS pictures (DlssNr_PictureGate.h): left as it is before the recordings, the meter or the
    // model see it. Without this a preview's refused evaluate could reset the world's history on every frame.
    const auto pictureColour = [params]
    {
        NVSDK_NGX_Resource_VK* input = nullptr;
        params->Get(NVSDK_NGX_Parameter_Color, (void**) &input);
        return input != nullptr ? (uintptr_t) input->Resource.ImageViewInfo.Image : uintptr_t(0);
    };
    if (DlssNr::Pictures::Ask(params, pictureColour).role == DlssNr::Pictures::Role::Aside)
        return;

    std::lock_guard<std::mutex> lock(g_vkMutex);
    PairCapture::PollVkLocked();

    const auto adapter = g_nativeAdapter.For(physicalDevice, device);
    if (adapter.Activate())
    {
        g_vkResetOnReturn = true;
        return;
    }

    const auto recording = VkRecording::Recordings().Current((uint64_t) device, (uint64_t) cmdBuffer);
    if (!recording)
    {
        static bool saidUnknownRecording = false;
        if (!saidUnknownRecording)
        {
            saidUnknownRecording = true;
            LOG_WARN("DLSS-NR Vulkan: NR waits for an observed command-buffer allocation and recording");
        }
        return;
    }

    // Admission preflight only until the independent chain generation is integrated. A refused
    // device keeps the existing one/master route; one model pass never calls this observer.
    if (DlssNr::Reapply::ChainRequested(cfg))
        VkPresentHost::ChainRecordingAllowed(device, *recording);

    if (g_vk.failed)
        return;

    // The game's own NR through Streamline (DlssNr_SlNativeNr.h): stood down before the model is asked for, so this
    // route's hold on it lapses as on any other stand-down; the history starts over when the game's NR stops.
    {
        std::vector<std::string> lines;
        const char* why =
            DlssNr::SlNativeNr::AskInto(DlssNr::SlNativeNr::Instance(), lines, DlssNr::SlNativeNr::NowMs());
        for (const auto& line : lines)
            LOG_INFO("{}", line);
        // Which buffers the game tags for Streamline, said when that changes (DlssNr_SlTagInventory.h; log only).
        if (std::string tags; DlssNr::SlTagInventory::Instance().TakeLine(tags, DlssNr::SlTagInventory::NowMs()))
            LOG_INFO("{}", tags);
        if (why != nullptr)
        {
            g_vkResetOnReturn = true;
            return;
        }
    }

    if (g_vkResetOnReturn.exchange(false))
        g_vk.reset = true;

    // Which of the game's DLSS pictures this is (DlssNr_Pictures.h), decided under g_vkMutex from the evaluate's epoch:
    // a newer picture starts the history and the exposure meter over, one since replaced is refused.
    switch (g_vkPictureEpoch.Consume(DlssNr::Pictures::EvaluateEpoch(params)))
    {
    case DlssNr::Pictures::Consumed::Stale:
        return;
    case DlssNr::Pictures::Consumed::Restart:
        g_vk.reset = true;
        g_vk.gameExposure = 0.0f;
        g_vk.meterFrames = 0;
        g_vk.meterPending.Invalidate();
        g_vk.exposureLatch.Reset();
        break;
    default:
        break;
    }

    const uint32_t wpSource = cfg.DlssNrWhitePointSource.value_or_default();
    if (DlssNr::Exposure::InvalidateOnSourceChange(g_vk.exposureSettingWasOn, wpSource))
    {
        g_vk.gameExposure = 0.0f;
        g_vk.meterFrames = 0;
        g_vk.meterPending.Invalidate();
        g_vk.exposureLatch.Reset();
    }
    else if (g_vk.exposureSettingWasOn && wpSource != 1)
    {
        g_vk.gameExposure = 0.0f;
        g_vk.meterFrames = 0;
        g_vk.meterPending.Invalidate();
        g_vk.exposureLatch.Reset();
    }
    g_vk.exposureSettingWasOn = (wpSource == 1);

    // A fault the forwarder caught inside the model ends the session's NR; see dlssnr_fault_state.
    if (NoteModelFault())
        return;

    // The game's own resources, already wrapped: NGX hands Vulkan resources over as
    // NVSDK_NGX_Resource_VK, so only this pass's own images need building.
    NVSDK_NGX_Resource_VK* colour = nullptr;
    NVSDK_NGX_Resource_VK* depth = nullptr;
    NVSDK_NGX_Resource_VK* motion = nullptr;

    params->Get(NVSDK_NGX_Parameter_Output, (void**) &colour);
    params->Get(NVSDK_NGX_Parameter_Depth, (void**) &depth);
    params->Get(NVSDK_NGX_Parameter_MotionVectors, (void**) &motion);

    // NGX supplies no exposure layout. FSR2Feature_Vk and the D3D12 bridge assume SHADER_READ_ONLY_OPTIMAL.
    // Bind the conventional layout without transitioning a resource the route does not own.
    // Sample plausibility filters exposure values; it does not establish correctness of that layout.
    NVSDK_NGX_Resource_VK* exposure = nullptr;
    float preExposure = 1.0f;
    const bool havePre = params->Get(NVSDK_NGX_Parameter_DLSS_Pre_Exposure, &preExposure) == NVSDK_NGX_Result_Success;

    params->Get(NVSDK_NGX_Parameter_ExposureTexture, (void**) &exposure);

    static bool saidExposure = false;

    if (!saidExposure)
    {
        saidExposure = true;
        LOG_INFO("DLSS-NR Vulkan: exposure from the game: DLSS.Pre.Exposure {}, ExposureTexture {}",
                 havePre ? std::to_string(preExposure) : std::string("not supplied"),
                 exposure != nullptr ? "supplied" : "not supplied");
    }

    g_vk.exposureOffered = exposure != nullptr;

    if (havePre && std::isfinite(preExposure) && preExposure > 0.0f)
        g_vk.gamePreExposure = preExposure;

    // A new device must abandon the old mappings before any read. On the same device, only
    // synchronized recording retirement permits consumption; elapsed frames do not prove completion.
    if (g_vk.device == device)
        ConsumeMeterReadback();

    // Zero-motion detection (zero-motion-detection.md, "Vulkan"): with ZeroGuideReset off nothing of the probe runs, as
    // on D3D12. Switched on again, a probe from before is not compared with a new one: the verdict starts over.
    const bool zeroGuideReset = cfg.DlssNrZeroGuideReset.value_or_default();
    if (zeroGuideReset != g_vk.motionProbe.on)
    {
        g_vk.motionProbe.on = zeroGuideReset;
        if (zeroGuideReset)
        {
            g_vk.motionProbe.readbacks.Invalidate();
            LoseMotionVerdict("ZeroGuideReset was off in between");
        }
    }

    // The same rule as the meter's: only slots of the same device, only once their recordings retired.
    if (zeroGuideReset && g_vk.device == device)
        ConsumeMotionProbe(zeroGuideReset);

    // Said when it moves by more than a fiftieth, not every frame. Enough to see in a log that the
    // number is the game's and that it tracks the scene, without a line per frame.
    static float loggedExposure = -1.0f;

    if (g_vk.gameExposure > 1e-6f &&
        std::abs(loggedExposure - g_vk.gameExposure) > std::max(0.02f * g_vk.gameExposure, 1e-5f))
    {
        loggedExposure = g_vk.gameExposure;
        LOG_INFO("DLSS-NR Vulkan: the game's exposure is {}, pre-exposure {}, so white point {}", g_vk.gameExposure,
                 g_vk.gamePreExposure, g_vk.gamePreExposure / g_vk.gameExposure);
    }

    if (colour == nullptr || depth == nullptr || motion == nullptr)
    {
        static bool said = false;

        if (!said)
        {
            said = true;
            LOG_INFO("DLSS-NR Vulkan: the parameter block carried no {}",
                     colour == nullptr ? "output" : (depth == nullptr ? "depth" : "motion vectors"));
        }

        return;
    }

    if (!VkStorage::Allows(
            device, { colour->Resource.ImageViewInfo.Format, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32_SFLOAT }))
        return;

    const uint32_t width = colour->Resource.ImageViewInfo.Width;
    const uint32_t height = colour->Resource.ImageViewInfo.Height;
    uint32_t guideWidth = depth->Resource.ImageViewInfo.Width;
    uint32_t guideHeight = depth->Resource.ImageViewInfo.Height;
    const uint32_t motionAllocationWidth = motion->Resource.ImageViewInfo.Width;
    const uint32_t motionAllocationHeight = motion->Resource.ImageViewInfo.Height;

    if (width == 0 || height == 0)
        return;

    // Above 1 the model supersamples; superDown averages the result back to the frame size.
    const float workScale = std::clamp(DlssNr::WorkingScale(adapter.automatic), 0.25f, 2.0f);
    const uint32_t workWidth = (uint32_t) (width * workScale + 0.5f);
    const uint32_t workHeight = (uint32_t) (height * workScale + 0.5f);
    const bool reduced = workWidth != width || workHeight != height;

    const bool generationChange = g_vk.width != width || g_vk.height != height || g_vk.workWidth != workWidth ||
                                  g_vk.workHeight != workHeight ||
                                  (workScale > 1.0f && g_vk.nrScaler != cfg.DlssNrScalingDownscaler.value_or_default());
    if (g_vk.device == device && generationChange && RouteRecordingBusy())
    {
        static uint64_t lastRefusal = 0;
        const uint64_t now = OwnerNowMs();
        if (now - lastRefusal >= 5000)
        {
            lastRefusal = now;
            LOG_INFO("DLSS-NR Vulkan: resize/filter change waits for old command-buffer recordings to reset or free");
        }
        g_vk.reset = true;
        return; // Do not acquire another generation pin while waiting for quiescence.
    }

    // See kDlssNrMinExtent: a probe-sized swapchain must never get a model built for it. Every such frame is counted;
    // the first is said, then at most one line every ten seconds while they go on.
    if (DlssNr::BelowMinExtent(width, height, workWidth, workHeight))
    {
        ++g_vkTooSmall;
        const uint64_t now = OwnerNowMs();

        if (g_vkTooSmall == 1 || now - g_vkTooSmallSaidMs >= 10000)
        {
            g_vkTooSmallSaidMs = now;
            LOG_INFO("DLSS-NR Vulkan did not run: {}x{} (working {}x{}) is below {} pixels; the model is not "
                     "built that small ({} frames refused for it so far)",
                     width, height, workWidth, workHeight, kDlssNrMinExtent, g_vkTooSmall);
        }

        return;
    }

    // One owner of the model in the process (DlssNr_VkModelOwner.h): this route wins, but not on a frame the Vulkan
    // present host may still have in flight; asking is what makes it stand down at its next present. Never refused
    // when the present host is off, so the route is what it was.
    // A route that keeps refusing its guides does not keep the model (reduced-scale-guides-vk.md "When it cannot
    // run"): the frames of a refusal that stands return before asking, so its hold lapses and the present host can take
    // the model back. Nothing is recorded or freed here.
    if (GuideRefusalStandsDown(device, width, height, workWidth, workHeight, *depth, *motion))
    {
        static bool said = false;
        if (!said)
        {
            said = true;
            LOG_INFO("DLSS-NR Vulkan: this route stands down while its guides are refused; it stops asking for the "
                     "model until the frames change or a transient failure is tried again");
        }

        g_vk.reset = true;
        return;
    }

    if (!ClaimModelForAfterUpscale(device))
        return;

    // Whatever this evaluate records, the present host's hand-back counts the route's quiet from its end, not from the
    // ask above: a cold feature build inside it can take a while (DlssNr_VkModelOwner.h, "The way back").
    struct RecordingDone
    {
        ~RecordingDone()
        {
            std::lock_guard<std::mutex> lock(g_ownerMutex);
            g_owner.AfterUpscaleDone(OwnerNowMs());
        }
    } recordingDone;

    g_vk.instance = instance;
    g_vk.physicalDevice = physicalDevice;

    // A device change invalidates everything. The OLD device is presumed dead here -- the game
    // destroyed it, which already freed every resource made on it -- so abandon those handles rather
    // than call vkDestroy*/wait-idle on a dead device (that would be use-after-free). Rebuild fresh.
    if (g_vk.device != device)
    {
        ShutdownVk(false);
        g_vk.device = device;
        g_vk.instance = instance;
        g_vk.physicalDevice = physicalDevice;
    }

    if (!LoadForwarder())
        return;

    // Initialise NGX on this device, once. The snippet path is the model itself; the forwarder loads
    // it so the caller gate sees a module named nvngx.dll.
    if (!g_vk.ngxInitialised)
    {
        auto snippet = FindSnippet();

        if (!snippet.has_value())
        {
            Fail(DlssNr::ModelFile::NotFoundReason());
            return;
        }

        // Before init and the first build, so the model's own account of them is in the log.
        DlssNr::ModelLog::Install(*snippet);

        const int probe = g_fwd.probe != nullptr ? g_fwd.probe(snippet->wstring().c_str()) : 0;

        // Four bits, one per entry point. Anything short of fifteen means the model's Vulkan surface
        // is not entirely reachable and there is no point going further.
        if (probe != 15)
        {
            LOG_ERROR("DLSS-NR Vulkan: the model's Vulkan surface is incomplete (probe {})", probe);
            Fail("the model does not expose a complete Vulkan surface");
            return;
        }

        int result = 0;
        {
            // Never at the same moment as a vkCreateDevice (DlssNr_DriverInitGate.h): g_vkMutex -> the gate.
            DlssNr::DriverInitGate::Scope gate(DlssNr::DriverInitGate::Hold::Ngx, true,
                                               "the model's NGX initialisation (Vulkan, after upscale)");
            result = g_fwd.init(snippet->wstring().c_str(), State::Instance().NVNGX_ApplicationDataPath.c_str(),
                                (void*) instance, (void*) physicalDevice, (void*) device, 0x0000015);
        }

        if (result != 1)
        {
            LOG_ERROR("DLSS-NR Vulkan: NVSDK_NGX_VULKAN_Init_Ext returned {}", result);
            NoteModelFault();
            Fail(DriverGate::NoteNgxResult(static_cast<unsigned int>(result))
                     ? DriverGate::kOutOfDateReason
                     : "the model would not initialise on this Vulkan device");
            return;
        }

        g_vk.ngxInitialised = true;
        LOG_INFO("DLSS-NR Vulkan: the model initialised on this device");
    }

    if (g_vk.capabilityParams == nullptr)
    {
        if (NVSDK_NGX_VULKAN_AllocateParameters(&g_vk.capabilityParams) != NVSDK_NGX_Result_Success ||
            g_vk.capabilityParams == nullptr)
        {
            Fail("a parameter block could not be allocated");
            return;
        }
    }

    // Before anything is written to it, work out where this block keeps floats.
    DiscoverFloatSlot(g_vk.capabilityParams);

    if (g_vk.queryPool == VK_NULL_HANDLE)
    {
        VkPhysicalDeviceProperties props {};
        vkGetPhysicalDeviceProperties(physicalDevice, &props);

        // A period of zero means the device does not support timestamps on this queue. The pass runs
        // regardless; it simply reports no cost, which is what the D3D12 path does when its heap is
        // unavailable.
        g_vk.timestampPeriod = props.limits.timestampPeriod;

        if (g_vk.timestampPeriod > 0.0f)
        {
            VkQueryPoolCreateInfo info {};
            info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
            info.queryType = VK_QUERY_TYPE_TIMESTAMP;
            info.queryCount = kTimingSlots * 2;

            if (vkCreateQueryPool(device, &info, nullptr, &g_vk.queryPool) != VK_SUCCESS)
            {
                g_vk.queryPool = VK_NULL_HANDLE;
                LOG_INFO("DLSS-NR Vulkan: no timestamp pool, the pass will not report its cost");
            }
        }
    }

    if (g_vk.pass == nullptr)
    {
        // Before anything is written to it, work out where this block keeps floats.
        DiscoverFloatSlot(g_vk.capabilityParams);

        g_vk.pass = std::make_unique<DlssNr_Vk>("Neural Rendering", device, physicalDevice);

        if (!g_vk.pass->IsInit())
        {
            g_vk.pass.reset();
            Fail("the composition pass could not be created");
            return;
        }
    }

    // Resize. The feature is built for a size and has to be rebuilt when the frame OR the working
    // size changes -- moving the slider is a rebuild, which is why it is compared here.
    if (g_vk.width != width || g_vk.height != height || g_vk.workWidth != workWidth || g_vk.workHeight != workHeight)
    {
        // This block releases the feature and frees the surfaces below IMMEDIATELY. A frame-size
        // change is already fenced by the game -- it recreates the swapchain around it -- but moving
        // the working-scale slider is not: the game is mid-flight and previous frames' command
        // buffers still reference the feature and images about to be destroyed. Freeing a Vulkan
        // resource that in-flight GPU work still touches is device removal (ERR_GFX_STATE, reproduced
        // on RDR2 and Enshrouded by dragging the model-resolution slider). Drain the device first.
        // Only the rare resize path reaches here, so the CPU stall is a one-off hitch, not per-frame.
        //
        // The recording-generation gate above also covers work never submitted or legally resubmitted.
        // Keep the existing device drain/failure handling before rebuilding the now-unreferenced objects.
        if (g_vk.device != VK_NULL_HANDLE)
        {
            const VkResult idle = vkDeviceWaitIdle(g_vk.device);

            if (idle == VK_ERROR_DEVICE_LOST)
            {
                LOG_ERROR("DLSS-NR Vulkan: the device was lost while draining it for a resize; its objects are "
                          "abandoned");
                ShutdownVk(false);
                Fail("the device was lost");
                return;
            }

            if (idle != VK_SUCCESS)
            {
                static bool said = false;
                if (!said)
                {
                    said = true;
                    LOG_WARN("DLSS-NR Vulkan: the drain before a resize failed (VkResult {}); nothing is freed and the "
                             "resize is tried again at the next evaluate",
                             (int) idle);
                }
                return;
            }
        }

        if (g_vk.feature != nullptr && g_fwd.release != nullptr)
        {
            g_fwd.release(g_vk.feature);
            g_vk.feature = nullptr;
        }
        g_vk.modelVramBytes = DlssNr::ModelStats::kUnknown;

        const VkFormat working = VK_FORMAT_R16G16B16A16_SFLOAT;

        // The meter is a fixed 8x8 whatever the frame is, so it is only built the once -- but it is
        // built alongside the rest so that a failure here is caught by the same check.
        const bool meterReady =
            (g_vk.meter.Valid() || CreateImage(g_vk.meter, kMeterSide, kMeterSide, VK_FORMAT_R32_SFLOAT, true)) &&
            CreateMeterReadback();

        if (!meterReady)
            LOG_WARN("DLSS-NR Vulkan: no exposure meter; the white point stays on the slider");

        DestroyImage(g_vk.proxySmall);
        DestroyImage(g_vk.outputNative);
        DestroyImage(g_vk.reapplied);
        g_vk.reapplyRetryMs = 0;

        // The old generation is quiescent. Keep the existing bounded retired pair as an extra delay;
        // recording pins, not elapsed time or the next resize, prove these resources may retire.
        RetireImage(g_vk.depthRetired);
        RetireImage(g_vk.motionRetired);
        g_vk.depthRetired = g_vk.depthMatched;
        g_vk.motionRetired = g_vk.motionMatched;
        g_vk.depthMatched = OwnedImage {};
        g_vk.motionMatched = OwnedImage {};
        g_vk.guideMatchSizeFailure.clear();
        g_vk.guideMatchTransient.clear();
        g_vk.guideMatchFailures = 0;

        // output is the model's target, so it is the working size. proxy and keep are full: proxy is
        // the source the downsample reads, keep is the untouched frame the resolve composites onto.
        // outputNative is the native buffer the supersample down-leg averages the answer into.
        const bool ok = CreateImage(g_vk.output, workWidth, workHeight, working, true) &&
                        CreateImage(g_vk.proxy, width, height, working, true) &&
                        CreateImage(g_vk.keep, width, height, working, true) &&
                        (!reduced || CreateImage(g_vk.proxySmall, workWidth, workHeight, working, true)) &&
                        (workScale <= 1.0f || CreateImage(g_vk.outputNative, width, height, working, true));

        if (!ok)
        {
            Fail("the pass could not allocate its own surfaces");
            return;
        }

        g_vk.width = width;
        g_vk.height = height;
        g_vk.workWidth = workWidth;
        g_vk.workHeight = workHeight;
        g_vk.reset = true;
    }

    // Scaler replacement also changes generation-owned objects, even without a size change.
    // Prepare it before any commands; the old path did this after the encode had already recorded.
    if (workScale > 1.0f)
    {
        const Scaler wantScaler = cfg.DlssNrScalingDownscaler.value_or_default();
        if (g_vk.nrScaler != wantScaler)
        {
            const VkResult idle = vkDeviceWaitIdle(device);
            if (idle != VK_SUCCESS)
            {
                if (idle == VK_ERROR_DEVICE_LOST)
                {
                    ShutdownVk(false);
                    Fail("the device was lost while changing the scaler");
                }
                return;
            }
            g_vk.superUp.reset();
            g_vk.superDown.reset();
            g_vk.nrScaler = wantScaler;
        }
        if (!g_vk.superUp)
            g_vk.superUp = std::make_unique<DlssNr_Scaler_Vk>("DLSS-NR VK supersample up", device, physicalDevice, true,
                                                              wantScaler);
        if (!g_vk.superDown)
            g_vk.superDown = std::make_unique<DlssNr_Scaler_Vk>("DLSS-NR VK supersample down", device, physicalDevice,
                                                                false, wantScaler);
    }

    // -----------------------------------------------------------------------------------------
    // Encode: the frame the upscaler wrote -> a display-referred proxy, plus an untouched copy
    // -----------------------------------------------------------------------------------------

    const unsigned int createFlags = GameCreateFlags(params);
    const bool gameSaysHdr = (createFlags & NVSDK_NGX_DLSS_Feature_Flags_IsHDR) != 0;
    const bool depthInverted = (createFlags & NVSDK_NGX_DLSS_Feature_Flags_DepthInverted) != 0;
    const bool lowResolutionMotion = (createFlags & NVSDK_NGX_DLSS_Feature_Flags_MVLowRes) != 0;

    // Everything below mirrors the D3D12 path deliberately. The two are one behaviour reached through
    // two APIs, and the last time they were written independently they disagreed about which frame
    // the model was being shown.
    uint32_t guideAllocWidth = guideWidth;
    uint32_t guideAllocHeight = guideHeight;

    if (guideAllocWidth == 0 || guideAllocHeight == 0)
    {
        guideAllocWidth = width;
        guideAllocHeight = height;
    }

    guideWidth = guideAllocWidth;
    guideHeight = guideAllocHeight;

    const DlssNr::RenderSizeResult geometry = DlssNr::ResolveRenderSize(params);
    const auto [renderWidth, renderHeight] = geometry.size;

    uint32_t depthBaseX = 0, depthBaseY = 0, motionBaseX = 0, motionBaseY = 0;
    params->Get(NVSDK_NGX_Parameter_DLSS_Input_Depth_Subrect_Base_X, &depthBaseX);
    params->Get(NVSDK_NGX_Parameter_DLSS_Input_Depth_Subrect_Base_Y, &depthBaseY);
    params->Get(NVSDK_NGX_Parameter_DLSS_Input_MV_SubrectBase_X, &motionBaseX);
    params->Get(NVSDK_NGX_Parameter_DLSS_Input_MV_SubrectBase_Y, &motionBaseY);

    // Zero is the game declining to answer, not a zero-sized frame: the block leaves the value alone
    // when the key is absent, and a game is free to publish it as zero. Taking it literally would
    // hand the model an empty depth subrect, which is why the D3D12 path has always guarded it.
    if (renderWidth != 0 && renderHeight != 0)
    {
        guideWidth = std::min(renderWidth, guideWidth);
        guideHeight = std::min(renderHeight, guideHeight);
    }

    depthBaseX = std::min(depthBaseX, guideAllocWidth);
    depthBaseY = std::min(depthBaseY, guideAllocHeight);
    guideWidth = std::min(guideWidth, guideAllocWidth - depthBaseX);
    guideHeight = std::min(guideHeight, guideAllocHeight - depthBaseY);

    // MVLowRes decides whether the vectors cover the render or the display frame, so the motion
    // subrect is derived from the flag rather than shared with depth. Its size and its units are the
    // render size's, not what depth's own allocation left of it (render-geometry.md): a short depth
    // allocation clips depth alone, as on D3D12.
    const bool renderKnown = renderWidth != 0 && renderHeight != 0;
    const uint32_t renderReferenceWidth = renderKnown ? renderWidth : guideWidth;
    const uint32_t renderReferenceHeight = renderKnown ? renderHeight : guideHeight;
    const uint32_t wantedMotionWidth = lowResolutionMotion ? renderReferenceWidth : width;
    const uint32_t wantedMotionHeight = lowResolutionMotion ? renderReferenceHeight : height;

    uint32_t motionAllocWidth = motionAllocationWidth;
    uint32_t motionAllocHeight = motionAllocationHeight;

    if (motionAllocWidth == 0 || motionAllocHeight == 0)
    {
        motionAllocWidth = wantedMotionWidth;
        motionAllocHeight = wantedMotionHeight;
    }

    motionBaseX = std::min(motionBaseX, motionAllocWidth);
    motionBaseY = std::min(motionBaseY, motionAllocHeight);
    const uint32_t motionWidth = std::min(wantedMotionWidth, motionAllocWidth - motionBaseX);
    const uint32_t motionHeight = std::min(wantedMotionHeight, motionAllocHeight - motionBaseY);

    // The only account of what the model was shown on this path. The Vulkan half of the subrect work
    // has no test that reaches it -- vulkan-overlay instruments the menu, not the evaluate -- and the
    // marker leaves it inert on the D3D12 test target, so this line is the evidence.
    {
        static uint32_t said[6] = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u };
        const uint32_t now[6] = { guideWidth, guideHeight, depthBaseX, depthBaseY, motionWidth, motionHeight };

        if (!std::equal(std::begin(now), std::end(now), std::begin(said)))
        {
            std::copy(std::begin(now), std::end(now), std::begin(said));
            LOG_INFO("DLSS-NR Vulkan guides: depth {}x{} at ({},{}), motion vectors {}x{} at ({},{}) in a "
                     "{}x{} image, {}",
                     guideWidth, guideHeight, depthBaseX, depthBaseY, motionWidth, motionHeight, motionBaseX,
                     motionBaseY, motionAllocWidth, motionAllocHeight,
                     lowResolutionMotion ? "render resolution" : "display resolution");
        }
    }

    float mvScaleX = 1.0f, mvScaleY = 1.0f;
    params->Get(NVSDK_NGX_Parameter_MV_Scale_X, &mvScaleX);
    params->Get(NVSDK_NGX_Parameter_MV_Scale_Y, &mvScaleY);

    // Zero or not finite is as good as absent, as on D3D12.
    if (!std::isfinite(mvScaleX) || mvScaleX == 0.0f)
        mvScaleX = 1.0f;

    if (!std::isfinite(mvScaleY) || mvScaleY == 0.0f)
        mvScaleY = 1.0f;

    // The game asking the upscaler to forget its history -- a cut, a teleport, a load. Same omission
    // as the D3D12 path had: the model's history was only ever reset by things that happened to us,
    // never by anything that happened in the game.
    // Kept for the motion probe's rule below, which leaves a reset the game asked for to the game.
    unsigned int gameReset = 0;
    const bool gameAskedReset =
        params->Get(NVSDK_NGX_Parameter_Reset, &gameReset) == NVSDK_NGX_Result_Success && gameReset != 0;

    if (gameAskedReset)
    {
        g_vk.reset = true;

        static unsigned long long resets = 0;
        ++resets;

        if (resets <= 3 || resets % 100 == 0)
            LOG_INFO("DLSS-NR Vulkan: the game asked for a history reset ({} so far)", resets);
    }

    // The guides the model is handed, and the motion-vector scale with them (reduced-scale-guides-vk.md; fix 1 and fix
    // 2 of reduced-scale-guides.md, both jlrouzies-fr's, from v0.8.92 of wilsjo2's fork). The D3D12 rules: below the
    // frame's size, when either guide is larger than the model, depth and motion are point-resampled to the working
    // size and handed over as a full zero-origin region; the scale is the game's re-expressed for the motion texture
    // handed over. Decided here, before the frame's first command: when the resample is wanted and cannot run, the
    // model is not run on this frame -- this route never hands it frame-size guides for a smaller colour, which is the
    // fault being fixed -- and nothing has been recorded. MatchGuides=false is the A/B arm, the game's regions.
    //
    // Only below native, unlike D3D12, which also resamples at or above it when a guide is larger than the frame (a
    // game publishing no render size over a larger depth allocation). Here that case keeps the route's behaviour from
    // before: a refusal at native would stop NR where it ran.
    const DlssNr::GuideMatch::Region depthRegion { depthBaseX, depthBaseY, guideWidth, guideHeight };
    const DlssNr::GuideMatch::Region motionRegion { motionBaseX, motionBaseY, motionWidth, motionHeight };
    const bool belowNative = workWidth < width || workHeight < height;
    const bool wanted =
        belowNative && DlssNr::GuideMatch::Wanted(cfg.DlssNrMatchGuides.value_or_default(), true, workWidth, workHeight,
                                                  guideWidth, guideHeight, motionWidth, motionHeight);
    const char* cannotResample =
        wanted ? PrepareGuideMatch(*depth, *motion, geometry.source, depthRegion, motionRegion, workWidth, workHeight)
               : nullptr;
    const DlssNr::GuideMatch::Guides guides = DlssNr::GuideMatch::Choose(wanted, cannotResample == nullptr);

    if (guides == DlssNr::GuideMatch::Guides::Refused)
    {
        SayGuideRefusal(cannotResample, workWidth, workHeight);
        NoteGuideRefusal(device, width, height, workWidth, workHeight, *depth, *motion,
                         GuideRefusalRetries(cannotResample), GuideRefusalRetryMs(cannotResample));
        g_vk.reset = true;
        return;
    }

    g_vk.guideRefusal.active = false;
    g_vk.frameRefusals = 0;

    const uint32_t motionReferenceWidth =
        DlssNr::GuideMatch::MotionReference(lowResolutionMotion, renderReferenceWidth, width);
    const uint32_t motionReferenceHeight =
        DlssNr::GuideMatch::MotionReference(lowResolutionMotion, renderReferenceHeight, height);
    const bool renderMotionScale = cfg.DlssNrRenderMotionScale.value_or_default();
    const DlssNr::GuideMatch::Handed handed = DlssNr::GuideMatch::ForModel(
        guides == DlssNr::GuideMatch::Guides::Matched, renderMotionScale, depthRegion, motionRegion, workWidth,
        workHeight, width, height, motionReferenceWidth, motionReferenceHeight, mvScaleX, mvScaleY);

    // Both have to agree. A game can set the HDR flag on a buffer that cannot hold open-ended light,
    // and encoding an already tone-mapped frame a second time looks washed out and banded.
    const bool linearHdr = gameSaysHdr && FormatCanHoldLinearHdr(colour->Resource.ImageViewInfo.Format);
    g_vkLinearHdr.store(linearHdr);

    // The same rule as the D3D12 path, deliberately spelled the same way: the game divides its frame
    // by preExposure and multiplies by exposure, so undoing that is the divisor this pass wants, and
    // the slider becomes a trim on top rather than the answer.
    //
    // The trim is bounded here, at the point of use, rather than at the slider. Someone who found 64
    // by hand on the manual path and then switches the exposure source on keeps that 64 in their ini;
    // bounding it in the menu would leave the picture wrong for a reason the menu no longer showed.
    // Their value stays in the config untouched, so switching back to manual restores it.
    float whitePoint = cfg.DlssNrWhitePointScale.value_or_default();

    if (cfg.DlssNrWhitePointSource.value_or_default() == 1 && !g_vk.exposureLatch.Latched() &&
        g_vk.gameExposure > 1e-6f)
    {
        const float trim = std::clamp(cfg.DlssNrWhitePointTrim.value_or_default(), 0.01f, 4.0f);
        whitePoint = std::clamp(g_vk.gamePreExposure / g_vk.gameExposure * trim, 0.01f, 4096.0f);
    }

    static bool saidEncoding = false;

    if (!saidEncoding)
    {
        saidEncoding = true;
        LOG_INFO("DLSS-NR Vulkan: the game's buffer is {} (flag {}, format {}), depth {}",
                 linearHdr ? "linear HDR" : "already tone-mapped", gameSaysHdr ? "set" : "clear",
                 (int) colour->Resource.ImageViewInfo.Format, depthInverted ? "inverted" : "normal");
    }

    DlssNrConstants encode {};
    encode.Mode = DlssNrMode_Encode;
    encode.Width = width;
    encode.Height = height;
    encode.WhitePoint = whitePoint;
    encode.Passthrough = linearHdr ? 0u : 1u;
    encode.ReversibleMode = cfg.DlssNrReversibleMode.value_or_default();
    encode.ApplyModel = cfg.DlssNrApplyModel.value_or_default() ? 1u : 0u;
    encode.TransferStrength = cfg.DlssNrTransferStrength.value_or_default();
    encode.ColourStrength = cfg.DlssNrColourStrength.value_or_default();
    encode.MaxRatio = cfg.DlssNrMaxRatio.value_or_default();
    SetVulkanTransfer(encode, cfg);
    encode.DebugScale = cfg.DlssNrWhitePointScale.value_or_default();
    encode.GuideWidth = guideWidth;
    encode.GuideHeight = guideHeight;
    // Read by the resolve, which takes a copy of these constants. Linear HDR only, as on D3D12
    // (docs/dlssnr/design/hdr-highlight-recovery.md).
    encode.HighlightRecovery = linearHdr && cfg.DlssNrHighlightRecovery.value_or_default() ? 1u : 0u;
    // The residual limit, as on D3D12 (docs/dlssnr/design/residual-limit.md); the shared shader reads it in the
    // resolve.
    encode.ResidualLimit = DlssNr::ResidualLimitStops(cfg.DlssNrResidualLimit.value_or_default());
    encode.MinRatio = DlssNr::MinimumRatio(cfg.DlssNrMinRatio.value_or_default());

    // This path has no composition summary, so the settings a screenshot cannot show are said when they change. Both
    // start at off, so a session that never turns them on logs nothing about them.
    static uint32_t saidRecovery = 0u;
    static float saidResidualLimit = 0.0f;

    if (encode.HighlightRecovery != saidRecovery)
    {
        saidRecovery = encode.HighlightRecovery;
        LOG_INFO("DLSS-NR Vulkan: highlight recovery {}", saidRecovery != 0 ? "on" : "off");
    }

    if (encode.ResidualLimit != saidResidualLimit)
    {
        saidResidualLimit = encode.ResidualLimit;
        if (saidResidualLimit > 0.0f)
            LOG_INFO("DLSS-NR Vulkan: residual limit {:.2f} stops", saidResidualLimit);
        else
            LOG_INFO("DLSS-NR Vulkan: residual limit off");
    }

    // Zero-motion detection: what the probe does with this frame, decided before its first command, and the verdict
    // applied as ZeroGuideReset applies to zero guides -- only while the probe observes these frames and the verdict
    // was formed on this device (DlssNr_VkMotionProbe.h). The game's regions, not the resampled copies. A reset the
    // game asked for this frame stays the game's, and its counter above never counts this one.
    MotionProbePlan probePlan;
    if (zeroGuideReset)
    {
        probePlan = PrepareMotionProbe(*recording, *depth, *motion, depthRegion, motionRegion, lowResolutionMotion);

        const bool deadMotionReset = MotionProbePolicyReset(device, probePlan, zeroGuideReset, gameAskedReset);
        if (deadMotionReset)
        {
            g_vk.reset = true;

            const uint64_t count = ++g_vk.motionProbe.policyResets;
            if (count <= 3 || count % 100 == 0)
                LOG_INFO(
                    "DLSS-NR Vulkan: model history dropped on the game's all-zero motion vectors, as ZeroGuideReset "
                    "asks ({} so far)",
                    count);
        }
    }

    // Encode + optional resample fallback + optional exposure meter + resolve. Reserve all four
    // before feature creation, which may itself record GPU work into this command buffer.
    auto composition = g_vk.pass->Reserve(cmdBuffer, 4);
    if (!composition)
    {
        static uint64_t lastRefusal = 0;
        const uint64_t now = OwnerNowMs();
        if (now - lastRefusal >= 5000)
        {
            lastRefusal = now;
            LOG_INFO("DLSS-NR Vulkan: composition waits for free recording slots");
        }
        g_vk.reset = true;
        return;
    }
    std::optional<DlssNr_Scaler_Vk::Batch> superUpBatch;
    std::optional<DlssNr_Scaler_Vk::Batch> superDownBatch;
    if (workScale > 1.0f)
    {
        if (reduced && g_vk.proxySmall.Valid() && g_vk.superUp && g_vk.superUp->IsInit())
        {
            superUpBatch = g_vk.superUp->Reserve(cmdBuffer, 1);
            if (!superUpBatch)
            {
                g_vk.reset = true;
                return;
            }
        }
        if (g_vk.outputNative.Valid() && g_vk.superDown && g_vk.superDown->IsInit())
        {
            superDownBatch = g_vk.superDown->Reserve(cmdBuffer, 1);
            if (!superDownBatch)
            {
                g_vk.reset = true;
                return;
            }
        }
    }

    try
    {
        if (!VkRecording::Recordings().Pin(*recording, { g_vk.recording }))
            return;
    }
    catch (const std::bad_alloc&)
    {
        return;
    }

    // Optional meter admission is also complete before the frame's first GPU command.
    // Saturation skips only this sample and retains the last valid exposure.
    std::optional<VkMeterReadback::Reservation> meterRecording;
    if (wpSource == 1 && exposure != nullptr && exposure->Type == NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW &&
        exposure->Resource.ImageViewInfo.ImageView != VK_NULL_HANDLE && g_vk.meter.Valid())
        meterRecording = ReserveMeterReadback(*recording);

    // The motion probe's admission, on the same ticket as the generation pin: no probe pin outlives the generation's.
    std::optional<VkMeterReadback::Reservation> probeRecording;
    if (zeroGuideReset && probePlan.due)
        probeRecording = ReserveMotionProbe(*recording, probePlan);

    const uint32_t reapplyRun = PrepareReapply(workWidth, workHeight);

    BeginRouteRecording();

    if (g_vk.feature == nullptr)
    {
        {
            DlssNr::DriverInitGate::Scope gate(DlssNr::DriverInitGate::Hold::Ngx, true,
                                               "the model's feature creation (Vulkan, after upscale)");
            g_vk.feature =
                g_fwd.create((void*) cmdBuffer, g_vk.capabilityParams, workWidth, workHeight,
                             (int) cfg.DlssNrPreset.value_or_default(), cfg.DlssNrIntensity.value_or_default(),
                             (int) cfg.DlssNrStyle.value_or_default(), cfg.DlssNrLocalStructure.value_or_default(),
                             cfg.DlssNrLocalTone.value_or_default(), cfg.DlssNrSkinStructure.value_or_default(),
                             cfg.DlssNrAutoMask.value_or_default() ? 1 : 0, 1);
        }

        if (g_vk.feature == nullptr)
        {
            NoteModelFault();
            Fail(VkCreateFailure());
            return;
        }

        LOG_INFO("DLSS-NR Vulkan: feature up at {}x{} (frame {}x{})", workWidth, workHeight, width, height);
        g_vk.reset = true;

        g_vk.modelVramBytes = AskModelVramVk(g_vk.capabilityParams, "after upscale");
        if (NoteModelFault())
            return;
    }

    const VkImageSubresourceRange colourRange = colour->Resource.ImageViewInfo.SubresourceRange;

    // Opt-in only. The first snapshot samples the actual foreign view before encode (no FP16 keep intermediate).
    // Every later return cancels the attempt; no executed end marker exists until resolve has succeeded.
    struct CaptureScope
    {
        bool active = false;
        ~CaptureScope()
        {
            if (active)
                PairCapture::CancelVkLocked();
        }
    } capture;
    if (PairCapture::WantedVk())
    {
        try
        {
            PairCapture::VkFrame f;
            f.device = device;
            f.physical = physicalDevice;
            f.cmd = cmdBuffer;
            f.image = colour->Resource.ImageViewInfo.Image;
            f.view = colour->Resource.ImageViewInfo.ImageView;
            f.range = colourRange;
            f.format = colour->Resource.ImageViewInfo.Format;
            f.recording = *recording;
            f.facts.route = "vulkan-after-upscale";
            f.facts.surface = "upscaler-output";
            f.facts.hookMethod = cfg.DlssNrHookMethod.value_or_default();
            f.facts.width = width;
            f.facts.height = height;
            f.facts.linearHdr = linearHdr;
            f.facts.whitePoint = encode.WhitePoint;
            f.facts.frame = g_vk.frames + 1;
            f.facts.present = State::Instance().frameCount;
            f.facts.settings = std::format(
                "stage=vulkan-after-upscale render={}x{} compose={}x{} model={}x{} scale={} passes=1 reapplied={} "
                "preset={} style={} intensity={} structure={} tone={} skin={} mask={} "
                "apply={} white_source={} white_point={} detail={} colour={} max_ratio={} min_ratio={} "
                "transfer={} reversible={} highlight_recovery={} residual_limit={} debug={} compare={}",
                guideWidth, guideHeight, width, height, workWidth, workHeight, workScale, reapplyRun,
                cfg.DlssNrPreset.value_or_default(), cfg.DlssNrStyle.value_or_default(),
                cfg.DlssNrIntensity.value_or_default(), cfg.DlssNrLocalStructure.value_or_default(),
                cfg.DlssNrLocalTone.value_or_default(), cfg.DlssNrSkinStructure.value_or_default(),
                cfg.DlssNrAutoMask.value_or_default(), encode.ApplyModel, wpSource, encode.WhitePoint,
                encode.TransferStrength, encode.ColourStrength, encode.MaxRatio, encode.MinRatio, encode.Transfer,
                encode.ReversibleMode, encode.HighlightRecovery, encode.ResidualLimit,
                cfg.DlssNrDebugView.value_or_default(), cfg.DlssNrCompare.value_or_default());
            if (cfg.DlssNrUseProxy.value_or_default())
                f.refusal = PairCapture::kReasonProxy;
            else if (cfg.DlssNrCompare.value_or_default())
                f.refusal = PairCapture::kReasonCompare;
            else if (cfg.DlssNrDebugView.value_or_default())
                f.refusal = PairCapture::kReasonDebugView;
            capture.active = PairCapture::BeginVkLocked(std::move(f));
        }
        catch (...)
        {
            PairCapture::CancelVkLocked();
        }
    }

    // Open the measurement. Reset immediately before writing: a query pool slot must be reset before
    // it is written again, and doing it here rather than at the end keeps the two in one place.
    const uint32_t timingSlot = (uint32_t) (g_vk.timedFrames % kTimingSlots);

    if (g_vk.queryPool != VK_NULL_HANDLE)
    {
        vkCmdResetQueryPool(cmdBuffer, g_vk.queryPool, timingSlot * 2, 2);
        vkCmdWriteTimestamp(cmdBuffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_vk.queryPool, timingSlot * 2);
    }

    // The game's colour is read here and written at the end. Its layout on arrival is GENERAL, which
    // is what NGX requires of a resource it is handed, so it is left alone.
    TransitionBatch(cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
                    { { &g_vk.proxy, VK_IMAGE_LAYOUT_GENERAL }, { &g_vk.keep, VK_IMAGE_LAYOUT_GENERAL } });

    // Override the sampled descriptor's default: the resolve writes this image as storage
    // without an intervening transition, so both uses must declare GENERAL.
    if (!g_vk.pass->Dispatch(cmdBuffer, *composition, encode, width, height, colour->Resource.ImageViewInfo.ImageView,
                             VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, g_vk.proxy.view, g_vk.keep.view,
                             VK_IMAGE_LAYOUT_GENERAL))
    {
        Fail("the encode dispatch failed");
        return;
    }

    // The model's input: the full proxy, or a downsampled copy of it when the working scale is below
    // the frame. Mirrors the D3D12 path -- the encode always writes a full proxy, and a separate
    // downsample makes the small one the model actually reads.
    OwnedImage* modelInput = &g_vk.proxy;

    if (reduced && g_vk.proxySmall.Valid())
    {
        bool built = false;

        if (workScale > 1.0f)
        {
            // Both scalers were prepared before the generation was pinned and before the frame's first command.

            TransitionBatch(cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
                            { { &g_vk.proxy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                              { &g_vk.proxySmall, VK_IMAGE_LAYOUT_GENERAL } });

            VkImageInfo upin = ImageInfoOf(g_vk.proxy);
            VkImageInfo upout = ImageInfoOf(g_vk.proxySmall);

            if (superUpBatch && g_vk.superUp->Dispatch(cmdBuffer, *superUpBatch, upin, upout))
                built = true;
            else
            {
                static bool warnedVkSuper = false;
                if (!warnedVkSuper)
                {
                    warnedVkSuper = true;
                    LOG_WARN("DLSS-NR Vulkan supersample: upscaler unavailable, falling back to box enlarge.");
                }
            }
        }

        if (!built)
        {
            DlssNrConstants down = encode;
            down.Mode = DlssNrMode_Downsample;
            down.Width = workWidth;
            down.Height = workHeight;

            TransitionBatch(cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
                            { { &g_vk.proxy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                              { &g_vk.proxySmall, VK_IMAGE_LAYOUT_GENERAL } });

            if (!g_vk.pass->Dispatch(cmdBuffer, *composition, down, workWidth, workHeight, g_vk.proxy.view,
                                     VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, g_vk.proxySmall.view,
                                     VK_NULL_HANDLE, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
            {
                Fail("the downsample dispatch failed");
                return;
            }
        }

        modelInput = &g_vk.proxySmall;
    }

    // -----------------------------------------------------------------------------------------
    // The meter: the game's 1x1 exposure -> texel (0,0) of the grid -> a buffer the CPU can read
    // -----------------------------------------------------------------------------------------

    // The motion slot carries it, because the meter has no use for motion vectors and the shader is
    // one shader with a fixed set of bindings. The source slot is left empty and gets the dummy.
    //
    // Gated on the setting that consumes the answer, which is not merely tidy. Besides the guide resample's
    // read of depth and motion (which DLSS's own contract puts in the read state, the layout every Vulkan input
    // path in this tree binds them in), this is the only place the pass binds a resource it does not own on a
    // guess about its layout, and the guess is good but it is still a guess. A user who has not asked for the exposure
    // source never has the game's image touched at all, so if some engine does leave it somewhere unexpected, the blast
    // radius is people who turned the thing on rather than everyone on Vulkan.
    if (meterRecording)
    {
        const uint32_t slot = meterRecording->slot;
        DlssNrConstants meter = encode;
        meter.Mode = DlssNrMode_Meter;
        meter.Width = kMeterSide;
        meter.Height = kMeterSide;

        Transition(cmdBuffer, g_vk.meter, VK_IMAGE_LAYOUT_GENERAL);

        if (g_vk.pass->Dispatch(cmdBuffer, *composition, meter, kMeterSide, kMeterSide, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                VK_NULL_HANDLE, exposure->Resource.ImageViewInfo.ImageView, g_vk.meter.view,
                                VK_NULL_HANDLE, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
        {
            Transition(cmdBuffer, g_vk.meter, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

            VkBufferImageCopy region {};
            region.bufferOffset = 0;
            region.bufferRowLength = 0;
            region.bufferImageHeight = 0;
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageOffset = { 0, 0, 0 };
            region.imageExtent = { kMeterSide, kMeterSide, 1 };

            vkCmdCopyImageToBuffer(cmdBuffer, g_vk.meter.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   g_vk.meterReadback[slot], 1, &region);

            // The copy has to be visible to a host read, and only the host will read it.
            VkBufferMemoryBarrier toHost {};
            toHost.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
            toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            toHost.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toHost.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toHost.buffer = g_vk.meterReadback[slot];
            toHost.offset = 0;
            toHost.size = kMeterBytes;

            vkCmdPipelineBarrier(cmdBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr,
                                 1, &toHost, 0, nullptr);

            g_vk.meterFrames++;
        }
    }

    // The motion probe: the game's depth and motion, in their regions and before anything of ours resamples them, read
    // into this recording's own slot and copied to its buffer, read once the recording retires. Bound in
    // SHADER_READ_ONLY_OPTIMAL, as the guide resample binds them at the same point; only users of ZeroGuideReset rely
    // on that layout here. A frame whose encode failed above records no probe: its slot retires holding the sentinel.
    if (probeRecording)
    {
        auto& probe = g_vk.motionProbe;
        const uint32_t slot = probeRecording->slot;
        probe.pass.Record(cmdBuffer, depth->Resource.ImageViewInfo.ImageView, motion->Resource.ImageViewInfo.ImageView,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depthRegion, motionRegion, probe.grid[slot].image,
                          probe.grid[slot].view, probe.readback[slot]);
    }

    // -----------------------------------------------------------------------------------------
    // The model
    // -----------------------------------------------------------------------------------------

    Transition(cmdBuffer, g_vk.output, VK_IMAGE_LAYOUT_GENERAL);

    // The matched pair, recorded right before the model reads it: the game's views read as NGX takes them, in
    // SHADER_READ_ONLY_OPTIMAL, and left so; ours written in GENERAL and read there by the model, as its colour input
    // is.
    NVSDK_NGX_Resource_VK* depthForModel = depth;
    NVSDK_NGX_Resource_VK* motionForModel = motion;

    if (handed.matched)
    {
        g_vk.guideMatch.Record(cmdBuffer, depth->Resource.ImageViewInfo.ImageView,
                               motion->Resource.ImageViewInfo.ImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               depthRegion, motionRegion, g_vk.depthMatched.image, g_vk.depthMatched.view,
                               g_vk.motionMatched.image, g_vk.motionMatched.view, workWidth, workHeight);
        g_vk.depthMatched.layout = VK_IMAGE_LAYOUT_GENERAL;
        g_vk.motionMatched.layout = VK_IMAGE_LAYOUT_GENERAL;
        depthForModel = &g_vk.depthMatched.ngx;
        motionForModel = &g_vk.motionMatched.ngx;
    }

    // Said once per change: which guides the model got, and the scale it was given for them.
    {
        static float saidScale[2] = { -1.0f, -1.0f };
        static int saidMatched = -1;
        static uint32_t saidShape[2] = { ~0u, ~0u };
        static bool saidOff = false;
        const uint32_t shapeNow[2] = { workWidth, workHeight };

        if (saidMatched != (handed.matched ? 1 : 0) || saidShape[0] != shapeNow[0] || saidShape[1] != shapeNow[1])
        {
            saidMatched = handed.matched ? 1 : 0;
            saidShape[0] = shapeNow[0];
            saidShape[1] = shapeNow[1];

            if (handed.matched)
                LOG_INFO("DLSS-NR Vulkan guides matched to the working size: depth and motion {}x{} for a {}x{} model "
                         "(the frame's guides are {}x{} and {}x{})",
                         workWidth, workHeight, workWidth, workHeight, guideWidth, guideHeight, motionWidth,
                         motionHeight);
        }

        if (saidScale[0] != handed.scaleX || saidScale[1] != handed.scaleY)
        {
            saidScale[0] = handed.scaleX;
            saidScale[1] = handed.scaleY;
            LOG_INFO("DLSS-NR Vulkan model motion scale {:.1f} x {:.1f}: game scale {:.1f} x {:.1f} measured against "
                     "{}x{} ({}), motion texture {}x{} ({}), model {}x{}{}",
                     handed.scaleX, handed.scaleY, mvScaleX, mvScaleY, motionReferenceWidth, motionReferenceHeight,
                     lowResolutionMotion ? "render size, low-resolution vectors" : "output size", handed.motion.width,
                     handed.motion.height, handed.matched ? "matched to the working size" : "the game's region",
                     workWidth, workHeight, renderMotionScale ? "" : " -- legacy working/frame conversion");
        }

        // The A/B arm: below native, guides larger than the model, handed over as they are because MatchGuides is off.
        if (!saidOff && belowNative && !cfg.DlssNrMatchGuides.value_or_default() &&
            DlssNr::GuideMatch::Wanted(true, true, workWidth, workHeight, guideWidth, guideHeight, motionWidth,
                                       motionHeight))
        {
            saidOff = true;
            LOG_INFO("DLSS-NR Vulkan guides: larger than the {}x{} model and not resampled (MatchGuides is off); the "
                     "model gets the frame-size guides",
                     workWidth, workHeight);
        }
    }
    const int evaluated = g_fwd.evaluate(
        (void*) cmdBuffer, g_vk.feature, g_vk.capabilityParams, &modelInput->ngx, depthForModel, motionForModel,
        &g_vk.output.ngx, workWidth, workHeight, handed.depth.width, handed.depth.height, handed.motion.width,
        handed.motion.height, handed.depth.baseX, handed.depth.baseY, handed.motion.baseX, handed.motion.baseY,
        depthInverted ? 1 : 0, g_vk.reset ? 1 : 0, cfg.DlssNrIntensity.value_or_default(),
        (int) cfg.DlssNrStyle.value_or_default(), cfg.DlssNrLocalStructure.value_or_default(),
        cfg.DlssNrLocalTone.value_or_default(), cfg.DlssNrSkinStructure.value_or_default(),
        cfg.DlssNrAutoMask.value_or_default() ? 1 : 0, handed.scaleX, handed.scaleY);

    g_vk.reset = false;
    g_vk.frames++;

    if (evaluated != 1)
    {
        LOG_ERROR("DLSS-NR Vulkan: evaluate returned {}", evaluated);
        NoteModelFault();
        Fail("the model refused to evaluate");
        return;
    }

    SessionGuardEvaluated();

    // -----------------------------------------------------------------------------------------
    // Resolve: proxy + the model's answer + the untouched copy -> the frame
    // -----------------------------------------------------------------------------------------

    DlssNrConstants resolve = encode;
    resolve.Mode = DlssNrMode_Resolve;

    // Supersampling down-leg (Vulkan). Average the Nx model answer back to native with the chosen
    // filter so the resolve composites a native answer against the native proxy 1:1 -- not the single
    // bilinear tap the Nx answer would otherwise get, which aliases the model's detail into noise. On
    // failure it falls back to the Nx pair (modelInput + output), the old behaviour.
    OwnedImage* resolveProxy = modelInput;
    OwnedImage* answer = reapplyRun ? RecordReapply(cmdBuffer, *modelInput, reapplyRun) : &g_vk.output;
    OwnedImage* resolveAnswer = answer;

    if (superDownBatch)
    {
        TransitionBatch(
            cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
            { { answer, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL }, { &g_vk.outputNative, VK_IMAGE_LAYOUT_GENERAL } });

        VkImageInfo dsin = ImageInfoOf(*answer);
        VkImageInfo dsout = ImageInfoOf(g_vk.outputNative);

        if (g_vk.superDown->Dispatch(cmdBuffer, *superDownBatch, dsin, dsout))
        {
            resolveProxy = &g_vk.proxy;
            resolveAnswer = &g_vk.outputNative;
        }
    }

    TransitionBatch(cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
                    { { resolveProxy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                      { resolveAnswer, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                      { &g_vk.keep, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL } });

    if (!g_vk.pass->Dispatch(cmdBuffer, *composition, resolve, width, height, resolveProxy->view, resolveAnswer->view,
                             g_vk.keep.view, VK_NULL_HANDLE, colour->Resource.ImageViewInfo.ImageView, VK_NULL_HANDLE,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
    {
        Fail("the resolve dispatch failed");
        return;
    }

    if (capture.active)
    {
        PairCapture::CommitVkLocked(cmdBuffer);
        capture.active = false;
    }

    // Close it, and read the pair from three frames ago -- retired by now, so the read does not wait.
    if (g_vk.queryPool != VK_NULL_HANDLE)
    {
        vkCmdWriteTimestamp(cmdBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_vk.queryPool, timingSlot * 2 + 1);
        g_vk.timedFrames++;

        if (g_vk.timedFrames > kTimingSlots)
        {
            const uint32_t readSlot = (uint32_t) (g_vk.timedFrames % kTimingSlots);
            uint64_t ticks[2] = {};

            // Without WAIT: a slot this old is retired, and if it somehow is not, NOT_READY is the
            // right answer rather than a stall.
            if (vkGetQueryPoolResults(device, g_vk.queryPool, readSlot * 2, 2, sizeof(ticks), ticks, sizeof(uint64_t),
                                      VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
                ticks[1] > ticks[0])
            {
                const double ms = (double) (ticks[1] - ticks[0]) * (double) g_vk.timestampPeriod / 1e6;

                // A pass that appears to have taken over a second did not; the queue was reset under
                // it or the pair straddled a device change.
                if (ms > 0.0 && ms < 1000.0)
                    g_vk.lastGpuTime = ms;
            }
        }
    }

    g_nativeActivity.Recorded(OwnerNowMs());

    static bool reported = false;

    if (!reported && g_vk.frames > 2)
    {
        reported = true;
        LOG_INFO("DLSS-NR Vulkan: running natively at {}x{}, guides {}x{}", width, height, guideWidth, guideHeight);
    }
}

// The pre-stage keeps its recording sequence separate while the Stage-0 body stays hash-guarded.
// Resource admission and the nonblocking CPU loan are established by ScopedPreUpscaleVk before this call.
static bool RecordPreUpscaleVk(VkCommandBuffer cmdBuffer, NVSDK_NGX_Parameter* params, VkInstance instance,
                               VkPhysicalDevice physicalDevice, VkDevice device, const VkPre::FeatureIdentity& source,
                               uint32_t displayWidth, uint32_t displayHeight, uint32_t family, bool& emitted)
{
    auto& cfg = *Config::Instance();

    if (!cfg.DlssNrEnabled.value_or_default())
    {
        g_vkResetOnReturn = true;
        SessionGuardOff();
        return false;
    }

    if (cmdBuffer == VK_NULL_HANDLE || params == nullptr || device == VK_NULL_HANDLE ||
        physicalDevice == VK_NULL_HANDLE)
        return false;
    const auto pictureColour = [params]
    {
        NVSDK_NGX_Resource_VK* input = nullptr;
        params->Get(NVSDK_NGX_Parameter_Color, (void**) &input);
        return input != nullptr ? (uintptr_t) input->Resource.ImageViewInfo.Image : uintptr_t(0);
    };
    if (DlssNr::Pictures::Ask(params, pictureColour).role == DlssNr::Pictures::Role::Aside)
        return false;

    std::unique_lock<std::mutex> lock(g_vkMutex, std::try_to_lock);
    if (!lock.owns_lock())
        return false;
    const auto adapter = g_nativeAdapter.For(physicalDevice, device);
    if (adapter.Activate())
        return false;
    if (!g_nativePlacement.TryPre())
        return false; // Startup opt-in only after any Post caller has claimed this process; restart to switch.

    const auto recording = VkRecording::Recordings().Current((uint64_t) device, (uint64_t) cmdBuffer);
    if (!recording)
    {
        static bool saidUnknownRecording = false;
        if (!saidUnknownRecording)
        {
            saidUnknownRecording = true;
            LOG_WARN("DLSS-NR Vulkan: NR waits for an observed command-buffer allocation and recording");
        }
        return false;
    }

    if (g_vk.failed)
        return false;
    if (RouteRecordingBusy() || VkPre::SameTicket(g_vk.preLastRecording, *recording))
        return false;
    if (g_vk.device != VK_NULL_HANDLE &&
        (g_vk.device != device || !g_vk.preSource || *g_vk.preSource != source || g_vk.preFamily != family))
        return false;
    {
        std::vector<std::string> lines;
        const char* why =
            DlssNr::SlNativeNr::AskInto(DlssNr::SlNativeNr::Instance(), lines, DlssNr::SlNativeNr::NowMs());
        for (const auto& line : lines)
            LOG_INFO("{}", line);
        if (std::string tags; DlssNr::SlTagInventory::Instance().TakeLine(tags, DlssNr::SlTagInventory::NowMs()))
            LOG_INFO("{}", tags);
        if (why != nullptr)
        {
            g_vkResetOnReturn = true;
            return false;
        }
    }

    if (g_vkResetOnReturn.exchange(false))
        g_vk.reset = true;
    switch (g_vkPictureEpoch.Consume(DlssNr::Pictures::EvaluateEpoch(params)))
    {
    case DlssNr::Pictures::Consumed::Stale:
        return false;
    case DlssNr::Pictures::Consumed::Restart:
        g_vk.reset = true;
        g_vk.gameExposure = 0.0f;
        g_vk.meterFrames = 0;
        g_vk.meterPending.Invalidate();
        g_vk.exposureLatch.Reset();
        break;
    default:
        break;
    }

    const uint32_t wpSource = cfg.DlssNrWhitePointSource.value_or_default();
    if (DlssNr::Exposure::InvalidateOnSourceChange(g_vk.exposureSettingWasOn, wpSource))
    {
        g_vk.gameExposure = 0.0f;
        g_vk.meterFrames = 0;
        g_vk.meterPending.Invalidate();
        g_vk.exposureLatch.Reset();
    }
    else if (g_vk.exposureSettingWasOn && wpSource != 1)
    {
        g_vk.gameExposure = 0.0f;
        g_vk.meterFrames = 0;
        g_vk.meterPending.Invalidate();
        g_vk.exposureLatch.Reset();
    }
    g_vk.exposureSettingWasOn = (wpSource == 1);
    if (NoteModelFault())
        return false;
    NVSDK_NGX_Resource_VK* colour = nullptr;
    NVSDK_NGX_Resource_VK* depth = nullptr;
    NVSDK_NGX_Resource_VK* motion = nullptr;

    params->Get(NVSDK_NGX_Parameter_Color, (void**) &colour);
    params->Get(NVSDK_NGX_Parameter_Depth, (void**) &depth);
    params->Get(NVSDK_NGX_Parameter_MotionVectors, (void**) &motion);
    NVSDK_NGX_Resource_VK* exposure = nullptr;
    float preExposure = 1.0f;
    const bool havePre = params->Get(NVSDK_NGX_Parameter_DLSS_Pre_Exposure, &preExposure) == NVSDK_NGX_Result_Success;

    params->Get(NVSDK_NGX_Parameter_ExposureTexture, (void**) &exposure);

    static bool saidExposure = false;

    if (!saidExposure)
    {
        saidExposure = true;
        LOG_INFO("DLSS-NR Vulkan: exposure from the game: DLSS.Pre.Exposure {}, ExposureTexture {}",
                 havePre ? std::to_string(preExposure) : std::string("not supplied"),
                 exposure != nullptr ? "supplied" : "not supplied");
    }

    g_vk.exposureOffered = exposure != nullptr;

    if (havePre && std::isfinite(preExposure) && preExposure > 0.0f)
        g_vk.gamePreExposure = preExposure;
    if (g_vk.device == device)
        ConsumeMeterReadback();
    const bool zeroGuideReset = cfg.DlssNrZeroGuideReset.value_or_default();
    if (zeroGuideReset != g_vk.motionProbe.on)
    {
        g_vk.motionProbe.on = zeroGuideReset;
        if (zeroGuideReset)
        {
            g_vk.motionProbe.readbacks.Invalidate();
            LoseMotionVerdict("ZeroGuideReset was off in between");
        }
    }
    if (zeroGuideReset && g_vk.device == device)
        ConsumeMotionProbe(zeroGuideReset);
    static float loggedExposure = -1.0f;

    if (g_vk.gameExposure > 1e-6f &&
        std::abs(loggedExposure - g_vk.gameExposure) > std::max(0.02f * g_vk.gameExposure, 1e-5f))
    {
        loggedExposure = g_vk.gameExposure;
        LOG_INFO("DLSS-NR Vulkan: the game's exposure is {}, pre-exposure {}, so white point {}", g_vk.gameExposure,
                 g_vk.gamePreExposure, g_vk.gamePreExposure / g_vk.gameExposure);
    }

    if (colour == nullptr || depth == nullptr || motion == nullptr)
    {
        static bool said = false;

        if (!said)
        {
            said = true;
            LOG_INFO("DLSS-NR Vulkan: the parameter block carried no {}",
                     colour == nullptr ? "color" : (depth == nullptr ? "depth" : "motion vectors"));
        }

        return false;
    }

    if (!VkStorage::Allows(
            device, { colour->Resource.ImageViewInfo.Format, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32_SFLOAT }))
        return false;

    const uint32_t width = colour->Resource.ImageViewInfo.Width;
    const uint32_t height = colour->Resource.ImageViewInfo.Height;
    uint32_t guideWidth = depth->Resource.ImageViewInfo.Width;
    uint32_t guideHeight = depth->Resource.ImageViewInfo.Height;
    const uint32_t motionAllocationWidth = motion->Resource.ImageViewInfo.Width;
    const uint32_t motionAllocationHeight = motion->Resource.ImageViewInfo.Height;

    if (width == 0 || height == 0)
        return false;
    const float workScale = std::clamp(DlssNr::WorkingScale(adapter.automatic), 0.25f, 2.0f);
    const uint32_t workWidth = (uint32_t) (width * workScale + 0.5f);
    const uint32_t workHeight = (uint32_t) (height * workScale + 0.5f);
    const bool reduced = workWidth != width || workHeight != height;
    if (!g_vk.preSource)
    {
        static uint32_t candidateWidth = 0, candidateHeight = 0;
        static uint64_t candidateSince = 0, candidateSource = 0;
        static VkDevice candidateDevice = VK_NULL_HANDLE;
        const auto now = OwnerNowMs();
        if (candidateWidth != width || candidateHeight != height || candidateSource != source.incarnation ||
            candidateDevice != device)
        {
            candidateWidth = width;
            candidateHeight = height;
            candidateSource = source.incarnation;
            candidateDevice = device;
            candidateSince = now;
        }
        if (now - candidateSince < 500)
            return false;
    }

    const bool generationChange = g_vk.width != width || g_vk.height != height || g_vk.workWidth != workWidth ||
                                  g_vk.workHeight != workHeight ||
                                  (workScale > 1.0f && g_vk.nrScaler != cfg.DlssNrScalingDownscaler.value_or_default());
    if (g_vk.preSource && (generationChange || g_vk.preFormat != colour->Resource.ImageViewInfo.Format ||
                           g_vk.prePreset != (int) cfg.DlssNrPreset.value_or_default()))
        return false; // A rebuild requires a separately safe lifecycle boundary, never an evaluate-window wait.
    if (g_vk.device == device && generationChange && RouteRecordingBusy())
    {
        static uint64_t lastRefusal = 0;
        const uint64_t now = OwnerNowMs();
        if (now - lastRefusal >= 5000)
        {
            lastRefusal = now;
            LOG_INFO("DLSS-NR Vulkan: resize/filter change waits for old command-buffer recordings to reset or free");
        }
        g_vk.reset = true;
        return false; // Do not acquire another generation pin while waiting for quiescence.
    }
    if (DlssNr::BelowMinExtent(width, height, workWidth, workHeight))
    {
        ++g_vkTooSmall;
        const uint64_t now = OwnerNowMs();

        if (g_vkTooSmall == 1 || now - g_vkTooSmallSaidMs >= 10000)
        {
            g_vkTooSmallSaidMs = now;
            LOG_INFO("DLSS-NR Vulkan did not run: {}x{} (working {}x{}) is below {} pixels; the model is not "
                     "built that small ({} frames refused for it so far)",
                     width, height, workWidth, workHeight, kDlssNrMinExtent, g_vkTooSmall);
        }

        return false;
    }
    if (GuideRefusalStandsDown(device, width, height, workWidth, workHeight, *depth, *motion))
    {
        static bool said = false;
        if (!said)
        {
            said = true;
            LOG_INFO("DLSS-NR Vulkan: this route stands down while its guides are refused; it stops asking for the "
                     "model until the frames change or a transient failure is tried again");
        }

        g_vk.reset = true;
        return false;
    }

    if (!ClaimModelForAfterUpscale(device))
        return false;
    struct RecordingDone
    {
        ~RecordingDone()
        {
            std::lock_guard<std::mutex> lock(g_ownerMutex);
            g_owner.AfterUpscaleDone(OwnerNowMs());
        }
    } recordingDone;

    g_vk.instance = instance;
    g_vk.physicalDevice = physicalDevice;
    if (g_vk.device == VK_NULL_HANDLE)
    {
        g_vk.device = device;
        g_vk.instance = instance;
        g_vk.physicalDevice = physicalDevice;
    }

    if (!LoadForwarder())
        return false;
    if (!g_vk.ngxInitialised)
    {
        auto snippet = FindSnippet();

        if (!snippet.has_value())
        {
            Fail(DlssNr::ModelFile::NotFoundReason());
            return false;
        }
        DlssNr::ModelLog::Install(*snippet);

        const int probe = g_fwd.probe != nullptr ? g_fwd.probe(snippet->wstring().c_str()) : 0;
        if (probe != 15)
        {
            LOG_ERROR("DLSS-NR Vulkan: the model's Vulkan surface is incomplete (probe {})", probe);
            Fail("the model does not expose a complete Vulkan surface");
            return false;
        }

        int result = 0;
        {
            DlssNr::DriverInitGate::TryScope gate(DlssNr::DriverInitGate::Hold::Ngx);
            if (!gate.Held())
            {
                g_vk.device = VK_NULL_HANDLE; // no generation objects/commands exist before first init
                return false;
            }
            result = g_fwd.init(snippet->wstring().c_str(), State::Instance().NVNGX_ApplicationDataPath.c_str(),
                                (void*) instance, (void*) physicalDevice, (void*) device, 0x0000015);
        }

        if (result != 1)
        {
            LOG_ERROR("DLSS-NR Vulkan: NVSDK_NGX_VULKAN_Init_Ext returned {}", result);
            NoteModelFault();
            Fail(DriverGate::NoteNgxResult(static_cast<unsigned int>(result))
                     ? DriverGate::kOutOfDateReason
                     : "the model would not initialise on this Vulkan device");
            return false;
        }

        g_vk.ngxInitialised = true;
        LOG_INFO("DLSS-NR Vulkan: the model initialised on this device");
    }

    if (g_vk.capabilityParams == nullptr)
    {
        if (NVSDK_NGX_VULKAN_AllocateParameters(&g_vk.capabilityParams) != NVSDK_NGX_Result_Success ||
            g_vk.capabilityParams == nullptr)
        {
            Fail("a parameter block could not be allocated");
            return false;
        }
    }
    DiscoverFloatSlot(g_vk.capabilityParams);

    if (g_vk.pass == nullptr)
    {
        DiscoverFloatSlot(g_vk.capabilityParams);

        g_vk.pass = std::make_unique<DlssNr_Vk>("Neural Rendering", device, physicalDevice);

        if (!g_vk.pass->IsInit())
        {
            g_vk.pass.reset();
            Fail("the composition pass could not be created");
            return false;
        }
    }
    if (g_vk.width != width || g_vk.height != height || g_vk.workWidth != workWidth || g_vk.workHeight != workHeight)
    {

        if (g_vk.feature != nullptr && g_fwd.release != nullptr)
        {
            g_fwd.release(g_vk.feature);
            g_vk.feature = nullptr;
        }
        g_vk.modelVramBytes = DlssNr::ModelStats::kUnknown;

        const VkFormat working = VK_FORMAT_R16G16B16A16_SFLOAT;
        const bool meterReady =
            (g_vk.meter.Valid() || CreateImage(g_vk.meter, kMeterSide, kMeterSide, VK_FORMAT_R32_SFLOAT, true)) &&
            CreateMeterReadback();

        if (!meterReady)
            LOG_WARN("DLSS-NR Vulkan: no exposure meter; the white point stays on the slider");

        DestroyImage(g_vk.proxySmall);
        DestroyImage(g_vk.outputNative);
        DestroyImage(g_vk.reapplied);
        g_vk.reapplyRetryMs = 0;
        RetireImage(g_vk.depthRetired);
        RetireImage(g_vk.motionRetired);
        g_vk.depthRetired = g_vk.depthMatched;
        g_vk.motionRetired = g_vk.motionMatched;
        g_vk.depthMatched = OwnedImage {};
        g_vk.motionMatched = OwnedImage {};
        g_vk.guideMatchSizeFailure.clear();
        g_vk.guideMatchTransient.clear();
        g_vk.guideMatchFailures = 0;
        const bool ok = CreateImage(g_vk.output, workWidth, workHeight, working, true) &&
                        CreateImage(g_vk.proxy, width, height, working, true) &&
                        CreateImage(g_vk.keep, width, height, working, true) &&
                        (!reduced || CreateImage(g_vk.proxySmall, workWidth, workHeight, working, true)) &&
                        (workScale <= 1.0f || CreateImage(g_vk.outputNative, width, height, working, true));

        const bool scratchReady =
            ok && CreateImage(g_vk.preScratch, width, height, colour->Resource.ImageViewInfo.Format, false);
        if (!scratchReady)
        {
            Fail("the pass could not allocate its own surfaces");
            return false;
        }

        g_vk.width = width;
        g_vk.height = height;
        g_vk.workWidth = workWidth;
        g_vk.workHeight = workHeight;
        g_vk.reset = true;
    }
    if (workScale > 1.0f)
    {
        const Scaler wantScaler = cfg.DlssNrScalingDownscaler.value_or_default();
        if (g_vk.nrScaler != wantScaler)
        {
            g_vk.superUp.reset();
            g_vk.superDown.reset();
            g_vk.nrScaler = wantScaler;
        }
        if (!g_vk.superUp)
            g_vk.superUp = std::make_unique<DlssNr_Scaler_Vk>("DLSS-NR VK supersample up", device, physicalDevice, true,
                                                              wantScaler);
        if (!g_vk.superDown)
            g_vk.superDown = std::make_unique<DlssNr_Scaler_Vk>("DLSS-NR VK supersample down", device, physicalDevice,
                                                                false, wantScaler);
    }

    const unsigned int createFlags = GameCreateFlags(params);
    const bool gameSaysHdr = (createFlags & NVSDK_NGX_DLSS_Feature_Flags_IsHDR) != 0;
    const bool depthInverted = (createFlags & NVSDK_NGX_DLSS_Feature_Flags_DepthInverted) != 0;
    const bool lowResolutionMotion = (createFlags & NVSDK_NGX_DLSS_Feature_Flags_MVLowRes) != 0;
    uint32_t guideAllocWidth = guideWidth;
    uint32_t guideAllocHeight = guideHeight;

    if (guideAllocWidth == 0 || guideAllocHeight == 0)
    {
        guideAllocWidth = width;
        guideAllocHeight = height;
    }

    guideWidth = guideAllocWidth;
    guideHeight = guideAllocHeight;

    const DlssNr::RenderSizeResult geometry = DlssNr::ResolveRenderSize(params);
    const auto [renderWidth, renderHeight] = geometry.size;

    uint32_t depthBaseX = 0, depthBaseY = 0, motionBaseX = 0, motionBaseY = 0;
    params->Get(NVSDK_NGX_Parameter_DLSS_Input_Depth_Subrect_Base_X, &depthBaseX);
    params->Get(NVSDK_NGX_Parameter_DLSS_Input_Depth_Subrect_Base_Y, &depthBaseY);
    params->Get(NVSDK_NGX_Parameter_DLSS_Input_MV_SubrectBase_X, &motionBaseX);
    params->Get(NVSDK_NGX_Parameter_DLSS_Input_MV_SubrectBase_Y, &motionBaseY);
    if (renderWidth != 0 && renderHeight != 0)
    {
        guideWidth = std::min(renderWidth, guideWidth);
        guideHeight = std::min(renderHeight, guideHeight);
    }

    depthBaseX = std::min(depthBaseX, guideAllocWidth);
    depthBaseY = std::min(depthBaseY, guideAllocHeight);
    guideWidth = std::min(guideWidth, guideAllocWidth - depthBaseX);
    guideHeight = std::min(guideHeight, guideAllocHeight - depthBaseY);
    const bool renderKnown = renderWidth != 0 && renderHeight != 0;
    const uint32_t renderReferenceWidth = renderKnown ? renderWidth : guideWidth;
    const uint32_t renderReferenceHeight = renderKnown ? renderHeight : guideHeight;
    const uint32_t wantedMotionWidth = lowResolutionMotion ? renderReferenceWidth : displayWidth;
    const uint32_t wantedMotionHeight = lowResolutionMotion ? renderReferenceHeight : displayHeight;

    uint32_t motionAllocWidth = motionAllocationWidth;
    uint32_t motionAllocHeight = motionAllocationHeight;

    if (motionAllocWidth == 0 || motionAllocHeight == 0)
    {
        motionAllocWidth = wantedMotionWidth;
        motionAllocHeight = wantedMotionHeight;
    }

    motionBaseX = std::min(motionBaseX, motionAllocWidth);
    motionBaseY = std::min(motionBaseY, motionAllocHeight);
    const uint32_t motionWidth = std::min(wantedMotionWidth, motionAllocWidth - motionBaseX);
    const uint32_t motionHeight = std::min(wantedMotionHeight, motionAllocHeight - motionBaseY);
    {
        static uint32_t said[6] = { ~0u, ~0u, ~0u, ~0u, ~0u, ~0u };
        const uint32_t now[6] = { guideWidth, guideHeight, depthBaseX, depthBaseY, motionWidth, motionHeight };

        if (!std::equal(std::begin(now), std::end(now), std::begin(said)))
        {
            std::copy(std::begin(now), std::end(now), std::begin(said));
            LOG_INFO("DLSS-NR Vulkan guides: depth {}x{} at ({},{}), motion vectors {}x{} at ({},{}) in a "
                     "{}x{} image, {}",
                     guideWidth, guideHeight, depthBaseX, depthBaseY, motionWidth, motionHeight, motionBaseX,
                     motionBaseY, motionAllocWidth, motionAllocHeight,
                     lowResolutionMotion ? "render resolution" : "display resolution");
        }
    }

    float mvScaleX = 1.0f, mvScaleY = 1.0f;
    params->Get(NVSDK_NGX_Parameter_MV_Scale_X, &mvScaleX);
    params->Get(NVSDK_NGX_Parameter_MV_Scale_Y, &mvScaleY);
    if (!std::isfinite(mvScaleX) || mvScaleX == 0.0f)
        mvScaleX = 1.0f;

    if (!std::isfinite(mvScaleY) || mvScaleY == 0.0f)
        mvScaleY = 1.0f;
    unsigned int gameReset = 0;
    const bool gameAskedReset =
        params->Get(NVSDK_NGX_Parameter_Reset, &gameReset) == NVSDK_NGX_Result_Success && gameReset != 0;

    if (gameAskedReset)
    {
        g_vk.reset = true;

        static unsigned long long resets = 0;
        ++resets;

        if (resets <= 3 || resets % 100 == 0)
            LOG_INFO("DLSS-NR Vulkan: the game asked for a history reset ({} so far)", resets);
    }
    const DlssNr::GuideMatch::Region depthRegion { depthBaseX, depthBaseY, guideWidth, guideHeight };
    const DlssNr::GuideMatch::Region motionRegion { motionBaseX, motionBaseY, motionWidth, motionHeight };
    const bool wanted = true;
    const char* cannotResample =
        wanted ? PrepareGuideMatch(*depth, *motion, geometry.source, depthRegion, motionRegion, workWidth, workHeight)
               : nullptr;
    const DlssNr::GuideMatch::Guides guides = DlssNr::GuideMatch::Choose(wanted, cannotResample == nullptr);

    if (guides == DlssNr::GuideMatch::Guides::Refused)
    {
        SayGuideRefusal(cannotResample, workWidth, workHeight);
        NoteGuideRefusal(device, width, height, workWidth, workHeight, *depth, *motion,
                         GuideRefusalRetries(cannotResample), GuideRefusalRetryMs(cannotResample));
        g_vk.reset = true;
        return false;
    }

    g_vk.guideRefusal.active = false;
    g_vk.frameRefusals = 0;

    const uint32_t motionReferenceWidth =
        DlssNr::GuideMatch::MotionReference(lowResolutionMotion, renderReferenceWidth, displayWidth);
    const uint32_t motionReferenceHeight =
        DlssNr::GuideMatch::MotionReference(lowResolutionMotion, renderReferenceHeight, displayHeight);
    const bool renderMotionScale = cfg.DlssNrRenderMotionScale.value_or_default();
    const DlssNr::GuideMatch::Handed handed = DlssNr::GuideMatch::ForModel(
        guides == DlssNr::GuideMatch::Guides::Matched, renderMotionScale, depthRegion, motionRegion, workWidth,
        workHeight, displayWidth, displayHeight, motionReferenceWidth, motionReferenceHeight, mvScaleX, mvScaleY);
    const bool linearHdr = gameSaysHdr && FormatCanHoldLinearHdr(colour->Resource.ImageViewInfo.Format);
    g_vkLinearHdr.store(linearHdr);
    float whitePoint = cfg.DlssNrWhitePointScale.value_or_default();

    if (cfg.DlssNrWhitePointSource.value_or_default() == 1 && !g_vk.exposureLatch.Latched() &&
        g_vk.gameExposure > 1e-6f)
    {
        const float trim = std::clamp(cfg.DlssNrWhitePointTrim.value_or_default(), 0.01f, 4.0f);
        whitePoint = std::clamp(g_vk.gamePreExposure / g_vk.gameExposure * trim, 0.01f, 4096.0f);
    }

    static bool saidEncoding = false;

    if (!saidEncoding)
    {
        saidEncoding = true;
        LOG_INFO("DLSS-NR Vulkan: the game's buffer is {} (flag {}, format {}), depth {}",
                 linearHdr ? "linear HDR" : "already tone-mapped", gameSaysHdr ? "set" : "clear",
                 (int) colour->Resource.ImageViewInfo.Format, depthInverted ? "inverted" : "normal");
    }

    DlssNrConstants encode {};
    encode.Mode = DlssNrMode_Encode;
    encode.Width = width;
    encode.Height = height;
    encode.WhitePoint = whitePoint;
    encode.Passthrough = linearHdr ? 0u : 1u;
    encode.ReversibleMode = cfg.DlssNrReversibleMode.value_or_default();
    encode.ApplyModel = cfg.DlssNrApplyModel.value_or_default() ? 1u : 0u;
    encode.TransferStrength = cfg.DlssNrTransferStrength.value_or_default();
    encode.ColourStrength = cfg.DlssNrColourStrength.value_or_default();
    encode.MaxRatio = cfg.DlssNrMaxRatio.value_or_default();
    SetVulkanTransfer(encode, cfg);
    encode.DebugScale = cfg.DlssNrWhitePointScale.value_or_default();
    encode.GuideWidth = guideWidth;
    encode.GuideHeight = guideHeight;
    encode.HighlightRecovery = linearHdr && cfg.DlssNrHighlightRecovery.value_or_default() ? 1u : 0u;
    encode.ResidualLimit = DlssNr::ResidualLimitStops(cfg.DlssNrResidualLimit.value_or_default());
    encode.MinRatio = DlssNr::MinimumRatio(cfg.DlssNrMinRatio.value_or_default());
    static uint32_t saidRecovery = 0u;
    static float saidResidualLimit = 0.0f;

    if (encode.HighlightRecovery != saidRecovery)
    {
        saidRecovery = encode.HighlightRecovery;
        LOG_INFO("DLSS-NR Vulkan: highlight recovery {}", saidRecovery != 0 ? "on" : "off");
    }

    if (encode.ResidualLimit != saidResidualLimit)
    {
        saidResidualLimit = encode.ResidualLimit;
        if (saidResidualLimit > 0.0f)
            LOG_INFO("DLSS-NR Vulkan: residual limit {:.2f} stops", saidResidualLimit);
        else
            LOG_INFO("DLSS-NR Vulkan: residual limit off");
    }
    MotionProbePlan probePlan;
    if (zeroGuideReset)
    {
        probePlan = PrepareMotionProbe(*recording, *depth, *motion, depthRegion, motionRegion, lowResolutionMotion);

        const bool deadMotionReset = MotionProbePolicyReset(device, probePlan, zeroGuideReset, gameAskedReset);
        if (deadMotionReset)
        {
            g_vk.reset = true;

            const uint64_t count = ++g_vk.motionProbe.policyResets;
            if (count <= 3 || count % 100 == 0)
                LOG_INFO(
                    "DLSS-NR Vulkan: model history dropped on the game's all-zero motion vectors, as ZeroGuideReset "
                    "asks ({} so far)",
                    count);
        }
    }
    auto composition = g_vk.pass->Reserve(cmdBuffer, 4);
    if (!composition)
    {
        static uint64_t lastRefusal = 0;
        const uint64_t now = OwnerNowMs();
        if (now - lastRefusal >= 5000)
        {
            lastRefusal = now;
            LOG_INFO("DLSS-NR Vulkan: composition waits for free recording slots");
        }
        g_vk.reset = true;
        return false;
    }
    std::optional<DlssNr_Scaler_Vk::Batch> superUpBatch;
    std::optional<DlssNr_Scaler_Vk::Batch> superDownBatch;
    if (workScale > 1.0f)
    {
        if (reduced && g_vk.proxySmall.Valid() && g_vk.superUp && g_vk.superUp->IsInit())
        {
            superUpBatch = g_vk.superUp->Reserve(cmdBuffer, 1);
            if (!superUpBatch)
            {
                g_vk.reset = true;
                return false;
            }
        }
        if (g_vk.outputNative.Valid() && g_vk.superDown && g_vk.superDown->IsInit())
        {
            superDownBatch = g_vk.superDown->Reserve(cmdBuffer, 1);
            if (!superDownBatch)
            {
                g_vk.reset = true;
                return false;
            }
        }
    }

    try
    {
        if (!VkRecording::Recordings().Pin(*recording, { g_vk.recording }))
            return false;
    }
    catch (const std::bad_alloc&)
    {
        return false;
    }
    std::optional<VkMeterReadback::Reservation> meterRecording;
    if (wpSource == 1 && exposure != nullptr && exposure->Type == NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW &&
        exposure->Resource.ImageViewInfo.ImageView != VK_NULL_HANDLE && g_vk.meter.Valid())
        meterRecording = ReserveMeterReadback(*recording);
    std::optional<VkMeterReadback::Reservation> probeRecording;
    if (zeroGuideReset && probePlan.due)
        probeRecording = ReserveMotionProbe(*recording, probePlan);

    g_vk.preSource = source;
    g_vk.preFamily = family;
    g_vk.preFormat = colour->Resource.ImageViewInfo.Format;
    g_vk.prePreset = (int) cfg.DlssNrPreset.value_or_default();
    g_vk.preLastRecording = *recording;
    const uint32_t reapplyRun = PrepareReapply(workWidth, workHeight);
    // Pins and the complete dispatch budget precede even the model feature-create commands.
    emitted = true; // conservative after reservation: any later failure retains the recording
    BeginRouteRecording();
    g_vk.preScratch.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    g_vk.reset = true; // no submission receipt: every admitted NR evaluate starts a fresh history
    if (!g_vk.pass->Prepare(cmdBuffer))
        return false;

    if (g_vk.feature == nullptr)
    {
        {
            DlssNr::DriverInitGate::TryScope gate(DlssNr::DriverInitGate::Hold::Ngx);
            if (!gate.Held())
                return false;
            g_vk.feature =
                g_fwd.create((void*) cmdBuffer, g_vk.capabilityParams, workWidth, workHeight,
                             (int) cfg.DlssNrPreset.value_or_default(), cfg.DlssNrIntensity.value_or_default(),
                             (int) cfg.DlssNrStyle.value_or_default(), cfg.DlssNrLocalStructure.value_or_default(),
                             cfg.DlssNrLocalTone.value_or_default(), cfg.DlssNrSkinStructure.value_or_default(),
                             cfg.DlssNrAutoMask.value_or_default() ? 1 : 0, 1);
        }

        if (g_vk.feature == nullptr)
        {
            NoteModelFault();
            Fail(VkCreateFailure());
            return false;
        }

        LOG_INFO("DLSS-NR Vulkan: feature up at {}x{} (frame {}x{})", workWidth, workHeight, width, height);
        g_vk.reset = true;

        g_vk.modelVramBytes = AskModelVramVk(g_vk.capabilityParams, "before upscale");
        if (NoteModelFault())
            return false;
    }

    TransitionBatch(cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
                    { { &g_vk.proxy, VK_IMAGE_LAYOUT_GENERAL }, { &g_vk.keep, VK_IMAGE_LAYOUT_GENERAL } });
    if (!g_vk.pass->Dispatch(cmdBuffer, *composition, encode, width, height, colour->Resource.ImageViewInfo.ImageView,
                             VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, g_vk.proxy.view, g_vk.keep.view,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
    {
        Fail("the encode dispatch failed");
        return false;
    }
    OwnedImage* modelInput = &g_vk.proxy;

    if (reduced && g_vk.proxySmall.Valid())
    {
        bool built = false;

        if (workScale > 1.0f)
        {

            TransitionBatch(cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
                            { { &g_vk.proxy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                              { &g_vk.proxySmall, VK_IMAGE_LAYOUT_GENERAL } });

            VkImageInfo upin = ImageInfoOf(g_vk.proxy);
            VkImageInfo upout = ImageInfoOf(g_vk.proxySmall);

            if (superUpBatch && g_vk.superUp->Dispatch(cmdBuffer, *superUpBatch, upin, upout))
                built = true;
            else
            {
                static bool warnedVkSuper = false;
                if (!warnedVkSuper)
                {
                    warnedVkSuper = true;
                    LOG_WARN("DLSS-NR Vulkan supersample: upscaler unavailable, falling back to box enlarge.");
                }
            }
        }

        if (!built)
        {
            DlssNrConstants down = encode;
            down.Mode = DlssNrMode_Downsample;
            down.Width = workWidth;
            down.Height = workHeight;

            TransitionBatch(cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
                            { { &g_vk.proxy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                              { &g_vk.proxySmall, VK_IMAGE_LAYOUT_GENERAL } });

            if (!g_vk.pass->Dispatch(cmdBuffer, *composition, down, workWidth, workHeight, g_vk.proxy.view,
                                     VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, g_vk.proxySmall.view,
                                     VK_NULL_HANDLE, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
            {
                Fail("the downsample dispatch failed");
                return false;
            }
        }

        modelInput = &g_vk.proxySmall;
    }
    if (meterRecording)
    {
        const uint32_t slot = meterRecording->slot;
        DlssNrConstants meter = encode;
        meter.Mode = DlssNrMode_Meter;
        meter.Width = kMeterSide;
        meter.Height = kMeterSide;

        Transition(cmdBuffer, g_vk.meter, VK_IMAGE_LAYOUT_GENERAL);

        if (g_vk.pass->Dispatch(cmdBuffer, *composition, meter, kMeterSide, kMeterSide, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                VK_NULL_HANDLE, exposure->Resource.ImageViewInfo.ImageView, g_vk.meter.view,
                                VK_NULL_HANDLE, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
        {
            Transition(cmdBuffer, g_vk.meter, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);

            VkBufferImageCopy region {};
            region.bufferOffset = 0;
            region.bufferRowLength = 0;
            region.bufferImageHeight = 0;
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageOffset = { 0, 0, 0 };
            region.imageExtent = { kMeterSide, kMeterSide, 1 };

            vkCmdCopyImageToBuffer(cmdBuffer, g_vk.meter.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   g_vk.meterReadback[slot], 1, &region);
            VkBufferMemoryBarrier toHost {};
            toHost.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
            toHost.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toHost.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
            toHost.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toHost.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toHost.buffer = g_vk.meterReadback[slot];
            toHost.offset = 0;
            toHost.size = kMeterBytes;

            vkCmdPipelineBarrier(cmdBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr,
                                 1, &toHost, 0, nullptr);

            g_vk.meterFrames++;
        }
    }
    if (probeRecording)
    {
        auto& probe = g_vk.motionProbe;
        const uint32_t slot = probeRecording->slot;
        probe.pass.Record(cmdBuffer, depth->Resource.ImageViewInfo.ImageView, motion->Resource.ImageViewInfo.ImageView,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depthRegion, motionRegion, probe.grid[slot].image,
                          probe.grid[slot].view, probe.readback[slot]);
    }

    Transition(cmdBuffer, g_vk.output, VK_IMAGE_LAYOUT_GENERAL);
    NVSDK_NGX_Resource_VK* depthForModel = depth;
    NVSDK_NGX_Resource_VK* motionForModel = motion;

    if (handed.matched)
    {
        g_vk.guideMatch.Record(cmdBuffer, depth->Resource.ImageViewInfo.ImageView,
                               motion->Resource.ImageViewInfo.ImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                               depthRegion, motionRegion, g_vk.depthMatched.image, g_vk.depthMatched.view,
                               g_vk.motionMatched.image, g_vk.motionMatched.view, workWidth, workHeight);
        g_vk.depthMatched.layout = VK_IMAGE_LAYOUT_GENERAL;
        g_vk.motionMatched.layout = VK_IMAGE_LAYOUT_GENERAL;
        depthForModel = &g_vk.depthMatched.ngx;
        motionForModel = &g_vk.motionMatched.ngx;
    }
    {
        static float saidScale[2] = { -1.0f, -1.0f };
        static int saidMatched = -1;
        static uint32_t saidShape[2] = { ~0u, ~0u };
        const uint32_t shapeNow[2] = { workWidth, workHeight };

        if (saidMatched != (handed.matched ? 1 : 0) || saidShape[0] != shapeNow[0] || saidShape[1] != shapeNow[1])
        {
            saidMatched = handed.matched ? 1 : 0;
            saidShape[0] = shapeNow[0];
            saidShape[1] = shapeNow[1];

            if (handed.matched)
                LOG_INFO("DLSS-NR Vulkan guides matched to the working size: depth and motion {}x{} for a {}x{} model "
                         "(the frame's guides are {}x{} and {}x{})",
                         workWidth, workHeight, workWidth, workHeight, guideWidth, guideHeight, motionWidth,
                         motionHeight);
        }

        if (saidScale[0] != handed.scaleX || saidScale[1] != handed.scaleY)
        {
            saidScale[0] = handed.scaleX;
            saidScale[1] = handed.scaleY;
            LOG_INFO("DLSS-NR Vulkan model motion scale {:.1f} x {:.1f}: game scale {:.1f} x {:.1f} measured against "
                     "{}x{} ({}), motion texture {}x{} ({}), model {}x{}{}",
                     handed.scaleX, handed.scaleY, mvScaleX, mvScaleY, motionReferenceWidth, motionReferenceHeight,
                     lowResolutionMotion ? "render size, low-resolution vectors" : "output size", handed.motion.width,
                     handed.motion.height, handed.matched ? "matched to the working size" : "the game's region",
                     workWidth, workHeight, renderMotionScale ? "" : " -- legacy working/frame conversion");
        }
    }
    const int evaluated = g_fwd.evaluate(
        (void*) cmdBuffer, g_vk.feature, g_vk.capabilityParams, &modelInput->ngx, depthForModel, motionForModel,
        &g_vk.output.ngx, workWidth, workHeight, handed.depth.width, handed.depth.height, handed.motion.width,
        handed.motion.height, handed.depth.baseX, handed.depth.baseY, handed.motion.baseX, handed.motion.baseY,
        depthInverted ? 1 : 0, g_vk.reset ? 1 : 0, cfg.DlssNrIntensity.value_or_default(),
        (int) cfg.DlssNrStyle.value_or_default(), cfg.DlssNrLocalStructure.value_or_default(),
        cfg.DlssNrLocalTone.value_or_default(), cfg.DlssNrSkinStructure.value_or_default(),
        cfg.DlssNrAutoMask.value_or_default() ? 1 : 0, handed.scaleX, handed.scaleY);

    g_vk.reset = false;
    g_vk.frames++;
    // Under g_vkMutex: a post admission must not inherit this pre-stage history at equal dimensions.
    // The post wrapper first proves recording quiescence; the existing post gates then consume this latch.
    // A skipped admission leaves either the latch or g_vk.reset pending until an actual model evaluate.
    g_vkResetOnReturn = true;

    if (evaluated != 1)
    {
        LOG_ERROR("DLSS-NR Vulkan: evaluate returned {}", evaluated);
        NoteModelFault();
        Fail("the model refused to evaluate");
        return false;
    }

    SessionGuardEvaluated();

    DlssNrConstants resolve = encode;
    resolve.Mode = DlssNrMode_Resolve;
    OwnedImage* resolveProxy = modelInput;
    OwnedImage* answer = reapplyRun ? RecordReapply(cmdBuffer, *modelInput, reapplyRun) : &g_vk.output;
    OwnedImage* resolveAnswer = answer;

    if (superDownBatch)
    {
        TransitionBatch(
            cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
            { { answer, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL }, { &g_vk.outputNative, VK_IMAGE_LAYOUT_GENERAL } });

        VkImageInfo dsin = ImageInfoOf(*answer);
        VkImageInfo dsout = ImageInfoOf(g_vk.outputNative);

        if (g_vk.superDown->Dispatch(cmdBuffer, *superDownBatch, dsin, dsout))
        {
            resolveProxy = &g_vk.proxy;
            resolveAnswer = &g_vk.outputNative;
        }
    }

    TransitionBatch(cmdBuffer, cfg.DlssNrLeanBarriers.value_or_default(),
                    { { resolveProxy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                      { resolveAnswer, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                      { &g_vk.keep, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                      { &g_vk.preScratch, VK_IMAGE_LAYOUT_GENERAL } });
    if (!g_vk.pass->Dispatch(cmdBuffer, *composition, resolve, width, height, resolveProxy->view, resolveAnswer->view,
                             g_vk.keep.view, VK_NULL_HANDLE, g_vk.preScratch.view, VK_NULL_HANDLE,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
    {
        Fail("the resolve dispatch failed");
        return false;
    }

    Transition(cmdBuffer, g_vk.preScratch, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    g_nativeActivity.Recorded(OwnerNowMs());
    return true;
}

namespace
{
std::atomic_flag g_preBorrow = ATOMIC_FLAG_INIT;

bool PreRecordingBusy()
{
    std::unique_lock<std::mutex> lock(g_vkMutex, std::try_to_lock);
    return !lock.owns_lock() || RouteRecordingBusy();
}

bool PreResource(VkPre::Observations& facts, VkDevice device, VkCommandBuffer command,
                 const NVSDK_NGX_Resource_VK* resource, VkImageLayout layout, VkImageUsageFlags usage)
{
    if (!resource || resource->Type != NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW)
        return false;
    const auto& r = resource->Resource.ImageViewInfo;
    const auto view = facts.ViewInfo((uint64_t) device, (uint64_t) r.ImageView);
    const auto image = facts.ImageForView((uint64_t) device, (uint64_t) r.ImageView);
    const VkPre::Range range { r.SubresourceRange.aspectMask, r.SubresourceRange.baseMipLevel,
                               r.SubresourceRange.levelCount, r.SubresourceRange.baseArrayLayer,
                               r.SubresourceRange.layerCount };
    return view && image && view->simple && image->simple && view->image == (uint64_t) r.Image &&
           view->format == (uint32_t) r.Format && image->format == (uint32_t) r.Format && view->range == range &&
           view->type == VK_IMAGE_VIEW_TYPE_2D && image->type == VK_IMAGE_TYPE_2D &&
           image->samples == VK_SAMPLE_COUNT_1_BIT && image->depth == 1 && image->levels == 1 && image->layers == 1 &&
           range.mip == 0 && range.levels == 1 && range.layer == 0 && range.layers == 1 && image->width == r.Width &&
           image->height == r.Height && (image->usage & usage) == usage &&
           facts.Layout((uint64_t) command, (uint64_t) r.ImageView) == (uint32_t) layout;
}
} // namespace

ScopedPreUpscaleVk::ScopedPreUpscaleVk(VkCommandBuffer command, NVSDK_NGX_Parameter* params, VkInstance instance,
                                       VkPhysicalDevice physical, VkDevice device, const NVSDK_NGX_Handle* feature,
                                       VkPre::Backend backend)
{
    const auto& cfg = *Config::Instance();
    if (!cfg.DlssNrEnabled.value_or_default() || cfg.DlssNrStage.value_or_default() != 1)
        return;
    try
    {
        _outcome = VkPre::Outcome::Rejected; // selected Stage 1 never falls back to post NR
        if (!params || !feature || !command || !device || !physical)
        {
            _why = "the evaluate came without its parameters, feature, command buffer or device";
            return;
        }
        NVSDK_NGX_Resource_VK* colour = nullptr;
        const auto picture =
            Pictures::Ask(params,
                          [&]
                          {
                              params->Get(NVSDK_NGX_Parameter_Color, (void**) &colour);
                              return colour ? (uintptr_t) colour->Resource.ImageViewInfo.Image : uintptr_t(0);
                          });
        if (picture.role != Pictures::Role::Main)
        {
            _outcome = VkPre::Outcome::StandDown;
            return;
        }
        if (!colour)
            params->Get(NVSDK_NGX_Parameter_Color, (void**) &colour);
        auto* facts = VkPre::Runtime::Facts();
        const auto coverage = VkPre::Runtime::Status(device);
        if (!facts || !VkPre::Runtime::Uninterrupted() || !coverage.complete || !coverage.formatless ||
            !coverage.formatFlags2)
        {
            _why = !facts ? "the command observer is not installed"
                   : !VkPre::Runtime::Uninterrupted()
                       ? "the command observer lost track (NR was switched off, or an observation failed) and stays "
                         "blind for this session"
                   : !coverage.complete ? "not every command the observer needs could be hooked on this device"
                                        : "the device lacks formatless storage writes or VK_KHR_format_feature_flags2";
            return;
        }
        const auto identity = facts->FindFeature((uint64_t) device, (uintptr_t) feature);
        const auto ticket = VkPre::Runtime::CurrentTicket(device, command);
        const auto recording = facts->Command((uint64_t) device, (uint64_t) command);
        VkPre::Admission admission;
        admission.enabled = true;
        admission.stage = 1;
        admission.feature = identity ? identity->kind : VkPre::Feature::Unknown;
        admission.backend = backend;
        admission.identity = identity && identity->source == (uintptr_t) feature && facts->Current(*identity);
        admission.mainPicture = true;
        admission.observed = ticket && recording && recording->renderingKnown && !recording->inside;
        admission.primary = recording && recording->primary;
        admission.oneTime = recording && recording->oneTime;
        admission.simultaneous = !recording || recording->simultaneous;
        admission.outstanding = PreRecordingBusy();
        if (const auto refusal = VkPre::Admit(admission); refusal != VkPre::Refusal::None)
        {
            _why = VkPre::RefusalText(refusal);
            return;
        }
        const auto geometry = ResolveRenderSize(params);
        auto display = ReadDisplaySize(params);
        if ((!display.width || !display.height) && RenderGeometry::active)
            display = RenderGeometry::active->display;
        if (!colour || !geometry.size.width || !geometry.size.height || !display.width || !display.height ||
            colour->Resource.ImageViewInfo.Width != geometry.size.width ||
            colour->Resource.ImageViewInfo.Height != geometry.size.height)
        {
            _why = "the Color input is not the render size, or the render or display size is unknown";
            return;
        }
        unsigned int baseX = 0, baseY = 0;
        params->Get(NVSDK_NGX_Parameter_DLSS_Input_Color_Subrect_Base_X, &baseX);
        params->Get(NVSDK_NGX_Parameter_DLSS_Input_Color_Subrect_Base_Y, &baseY);
        if (baseX || baseY)
        {
            _why = "the Color input is a subrectangle";
            return;
        }
        NVSDK_NGX_Resource_VK *depth = nullptr, *motion = nullptr, *output = nullptr, *exposure = nullptr;
        params->Get(NVSDK_NGX_Parameter_Depth, (void**) &depth);
        params->Get(NVSDK_NGX_Parameter_MotionVectors, (void**) &motion);
        params->Get(NVSDK_NGX_Parameter_Output, (void**) &output);
        params->Get(NVSDK_NGX_Parameter_ExposureTexture, (void**) &exposure);
        for (auto* input : { colour, depth, motion })
            if (!PreResource(*facts, device, command, input, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                             VK_IMAGE_USAGE_SAMPLED_BIT))
            {
                _why = "Color, depth or motion is not a plain sampled 2D view in SHADER_READ_ONLY_OPTIMAL";
                return;
            }
        if (exposure && !PreResource(*facts, device, command, exposure, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                     VK_IMAGE_USAGE_SAMPLED_BIT))
        {
            _why = "the exposure texture is not a plain sampled 2D view in SHADER_READ_ONLY_OPTIMAL";
            return;
        }
        if (!PreResource(*facts, device, command, output, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_USAGE_STORAGE_BIT))
        {
            _why = "the output is not a plain storage 2D view in GENERAL";
            return;
        }
        uint32_t familyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &familyCount, nullptr);
        std::vector<VkQueueFamilyProperties> families(familyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &familyCount, families.data());
        if (recording->family >= familyCount || !(families[recording->family].queueFlags & VK_QUEUE_COMPUTE_BIT))
        {
            _why = "the command buffer's queue family cannot run compute";
            return;
        }
        // Exclusive ownership is not established by a layout barrier with IGNORED queue indices.
        // Until ownership receipts exist, only explicitly concurrent resources naming this family qualify.
        for (auto* resource : { colour, depth, motion, output, exposure })
        {
            if (!resource)
                continue;
            const auto image =
                facts->ImageForView((uint64_t) device, (uint64_t) resource->Resource.ImageViewInfo.ImageView);
            if (!image || !image->concurrent ||
                std::find(image->families.begin(), image->families.end(), recording->family) == image->families.end())
            {
                _why = !image ? "an input image is unknown to the observer"
                       : !image->concurrent
                           ? "an input image is EXCLUSIVE to one queue family (ownership transfer is not implemented)"
                           : "a CONCURRENT input image does not name this queue family";
                return;
            }
        }
        // Per-format capabilities, not just STORAGE_IMAGE: this shader's storage format is Unknown.
        if (vkGetPhysicalDeviceFormatProperties2 == nullptr)
        {
            _why = "vkGetPhysicalDeviceFormatProperties2 is unavailable";
            return;
        }
        VkPhysicalDeviceProperties capabilities {};
        vkGetPhysicalDeviceProperties(physical, &capabilities);
        if (capabilities.apiVersion < VK_API_VERSION_1_3)
        {
            _why = "the physical device is below Vulkan 1.3";
            return; // an instance request alone does not prove core support on the physical device
        }

        for (VkFormat format :
             { colour->Resource.ImageViewInfo.Format, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32_SFLOAT })
        {
            VkFormatProperties3 flags {};
            flags.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3;
            VkFormatProperties2 info {};
            info.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
            info.pNext = &flags;
            vkGetPhysicalDeviceFormatProperties2(physical, format, &info);
            constexpr VkFormatFeatureFlags2 required = VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT |
                                                       VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT |
                                                       VK_FORMAT_FEATURE_2_STORAGE_WRITE_WITHOUT_FORMAT_BIT;
            if ((flags.optimalTilingFeatures & required) != required)
            {
                _why = "Color's format, RGBA16F or R32F lacks sampled, storage or formatless-write support";
                return;
            }
        }
        std::vector<std::pair<uint64_t, VkPre::ViewFact>> views;
        for (auto* resource : { colour, depth, motion, output, exposure })
        {
            if (!resource)
                continue;
            const auto view = (uint64_t) resource->Resource.ImageViewInfo.ImageView;
            const auto identity = facts->ViewInfo((uint64_t) device, view);
            if (!identity)
            {
                _why = "an input view is unknown to the observer";
                return;
            }
            views.emplace_back(view, *identity);
        }
        if (g_preBorrow.test_and_set(std::memory_order_acquire))
        {
            _why = "another NR evaluate holds the loan";
            return;
        }
        _borrowed = true;
        bool emitted = false;
        try
        {
            if (!RecordPreUpscaleVk(command, params, instance, physical, device, *identity, display.width,
                                    display.height, recording->family, emitted))
            {
                _outcome = emitted ? VkPre::Outcome::Partial : VkPre::Outcome::Rejected;
                _why = "the NR pass could not be recorded";
                return;
            }
            _outcome = VkPre::Outcome::Partial;
            const auto current = VkPre::Runtime::CurrentTicket(device, command);
            if (!facts->Current(*identity) || !current || !VkPre::SameTicket(*ticket, *current))
            {
                _why = "the feature or the recording changed while NR was recorded";
                return;
            }
            for (const auto& [view, identity] : views)
                if (!facts->CurrentView(view, identity))
                {
                    _why = "an input view changed while NR was recorded";
                    return;
                }
            _colour.Bind(params, colour, &g_vk.preScratch.ngx);
            _outcome = VkPre::Outcome::Bound;
        }
        catch (...)
        {
            _outcome = emitted ? VkPre::Outcome::Partial : VkPre::Outcome::Rejected;
            _colour.Restore();
            g_vkResetOnReturn = true;
        }
    }
    catch (...)
    {
        _colour.Restore();
    }
}

ScopedPreUpscaleVk::~ScopedPreUpscaleVk()
{
    _colour.Restore();
    if (_borrowed)
        g_preBorrow.clear(std::memory_order_release);
}

void ScopedPreUpscaleVk::Report() const
{
    // Bound, or the refusal by name. A frame of another picture (StandDown) or with Stage 1 not selected says nothing.
    // Each outcome is logged the first time it happens in the session only, so a refusal that alternates with bound
    // frames (an outstanding recording) cannot fill the log.
    static constexpr const char* kBound = "bound";
    const char* now = _outcome == VkPre::Outcome::Bound ? kBound
                      : _outcome == VkPre::Outcome::Rejected || _outcome == VkPre::Outcome::Partial
                          ? (_why != nullptr ? _why : "refused before admission")
                          : nullptr;
    if (now == nullptr)
        return;
    static std::mutex mutex;
    static std::array<const char*, 32> seen {};
    {
        std::lock_guard lock(mutex);
        auto slot = std::find(seen.begin(), seen.end(), now);
        if (slot != seen.end())
            return;
        slot = std::find(seen.begin(), seen.end(), nullptr);
        if (slot == seen.end())
            return;
        *slot = now;
    }
    if (now == kBound)
        LOG_INFO("DLSS-NR Vulkan Stage 1: NR ran before the upscaler and is bound as its Color (first such frame)");
    else
        LOG_INFO("DLSS-NR Vulkan Stage 1: not before the upscaler: {}. No NR after it either (Stage 1 does not fall "
                 "back); each reason is logged once per session",
                 now);
}

void EvaluateAfterPreSafeVk(VkCommandBuffer command, NVSDK_NGX_Parameter* params, VkInstance instance,
                            VkPhysicalDevice physical, VkDevice device)
{
    if (!Config::Instance()->DlssNrEnabled.value_or_default() || !g_nativePlacement.PostNeedsLoan())
    {
        EvaluateAfterUpscaleVk(command, params, instance, physical, device);
        return;
    }
    if (g_preBorrow.test_and_set(std::memory_order_acquire))
        return;
    struct ReleaseLoan
    {
        ~ReleaseLoan() { g_preBorrow.clear(std::memory_order_release); }
    } release;
    if (PreRecordingBusy())
        return;
    // Hold the CPU loan through the call, closing the check-to-record race at an equal-sized Stage change.
    EvaluateAfterUpscaleVk(command, params, instance, physical, device);
}

namespace
{
// Everything of the after-upscale route's, on a live device, once nothing the GPU runs can still use it: the caller
// proved that (ShutdownVk waits for the device to go idle; a hand-back to the present host drained every queue of the
// device behind fences of its own). NGX stays initialised on the device: it is the device's, and goes with it.
void FreeRouteObjects()
{
    if (RouteRecordingBusy())
        return;

    PairCapture::PollVkLocked(); // readbacks retain their own device identity after g_vk.device is cleared

    if (g_vk.feature != nullptr && g_fwd.release != nullptr)
        g_fwd.release(g_vk.feature);

    g_nativeActivity.Clear();
    g_vk.feature = nullptr;
    g_vk.modelVramBytes = DlssNr::ModelStats::kUnknown;

    DestroyImage(g_vk.output);
    DestroyImage(g_vk.proxy);
    DestroyImage(g_vk.proxySmall);
    DestroyImage(g_vk.outputNative);
    DestroyImage(g_vk.keep);
    DestroyImage(g_vk.preScratch);
    g_vk.preSource.reset();
    g_vk.preLastRecording = {};
    g_vk.meterPending.Abandon();
    g_vk.meterAcceptedSerial = 0;
    DestroyImage(g_vk.meter);
    DestroyMeterReadback();
    DestroyMotionProbe();
    // The guide resample's objects through DeferredRelease, not destroyed here: the drain that proved the submitted
    // work done says nothing of an evaluate recorded and not yet submitted. The pass is a plain handle bundle,
    // copied into its release.
    RetireImage(g_vk.depthMatched);
    RetireImage(g_vk.motionMatched);
    RetireImage(g_vk.depthRetired);
    RetireImage(g_vk.motionRetired);
    if (g_vk.guideMatch.Ready() && g_vk.guideMatch.Device() != VK_NULL_HANDLE)
    {
        const VkDevice owner = g_vk.guideMatch.Device();
        DeferredRelease::Enqueue([retired = g_vk.guideMatch]() mutable { retired.Destroy(); }, (uint64_t) owner);
    }
    g_vk.guideMatch.Abandon();
    g_vk.guideMatchDeviceFailure.clear();
    g_vk.guideMatchSizeFailure.clear();
    g_vk.guideMatchTransient.clear();
    g_vk.guideMatchFailures = 0;

    RetireImage(g_vk.reapplied);
    if (g_vk.reapply.Ready())
    {
        const VkDevice owner = g_vk.reapply.Device();
        DeferredRelease::Enqueue([retired = g_vk.reapply]() mutable { retired.Destroy(); }, (uint64_t) owner);
    }
    g_vk.reapply.Abandon();
    g_vk.reapplyRetryMs = 0;

    g_vk.pass.reset();
    g_vk.superUp.reset();
    g_vk.superDown.reset();
    g_vk.nrScaler = Scaler::Count;

    if (g_vk.capabilityParams != nullptr)
    {
        NVSDK_NGX_VULKAN_DestroyParameters(g_vk.capabilityParams);
        g_vk.capabilityParams = nullptr;
    }

    if (g_vk.queryPool != VK_NULL_HANDLE && g_vk.device != VK_NULL_HANDLE)
    {
        vkDestroyQueryPool(g_vk.device, g_vk.queryPool, nullptr);
        g_vk.queryPool = VK_NULL_HANDLE;
    }

    g_vk.timedFrames = 0;
    g_vk.meterFrames = 0;
    g_vk.exposureLatch.Reset();
    g_vk.lastGpuTime.reset();

    g_vk.device = VK_NULL_HANDLE;
    g_vk.width = 0;
    g_vk.height = 0;
    g_vk.ngxInitialised = false;
    g_vk.floatSlotKnown = false;
    g_vk.reset = true;
}
} // namespace

void ShutdownVk(bool deviceAlive)
{
    g_nativeActivity.Clear();
    if (!deviceAlive)
    {
        VkPresentHost::AbandonCreationObserver(g_vk.device);
        PairCapture::DeviceGoneVkLocked(g_vk.device, false);
        ForgetMeterReadback();
        ForgetMotionProbe();
        // Only CPU metadata is held by these leases. Abandon GPU objects below without invoking their destructors.
        VkRecording::Recordings().ForgetDevice((uint64_t) g_vk.device);
        g_vk.recording = std::make_shared<uint8_t>(0);
        // The device these handles belong to is gone (a device change was detected). Destroying a
        // VkDevice already frees every resource created on it, so touch NOTHING on the old device --
        // no wait-idle, no vkDestroy*, no NGX release, and crucially no DlssNr_Vk destructor (it would
        // vkDestroy its pipelines on the dead device). Abandon the handles; the driver reclaimed them
        // when the device died. The one-off CPU-side leak of the pass object is the rare cost of a
        // device recreation, and far cheaper than the use-after-free it replaces. Zeroing the
        // OwnedImage/meter handles matters: the resize path gates on `.Valid()`, so a stale non-null
        // handle from the dead device would be reused on the NEW device and crash.
        g_vk.pass.release();
        g_vk.superUp.release();
        g_vk.superDown.release();
        g_vk.nrScaler = Scaler::Count;
        g_vk.feature = nullptr;
        g_vk.modelVramBytes = DlssNr::ModelStats::kUnknown;
        g_vk.capabilityParams = nullptr;
        g_vk.queryPool = VK_NULL_HANDLE;
        g_vk.output = OwnedImage {};
        g_vk.proxy = OwnedImage {};
        g_vk.proxySmall = OwnedImage {};
        g_vk.outputNative = OwnedImage {};
        g_vk.keep = OwnedImage {};
        g_vk.preScratch = OwnedImage {};
        g_vk.preSource.reset();
        g_vk.preLastRecording = {};
        g_vk.meter = OwnedImage {};
        g_vk.depthMatched = OwnedImage {};
        g_vk.motionMatched = OwnedImage {};
        g_vk.depthRetired = OwnedImage {};
        g_vk.motionRetired = OwnedImage {};
        g_vk.guideMatch.Abandon();
        g_vk.guideMatchDeviceFailure.clear();
        g_vk.guideMatchSizeFailure.clear();
        g_vk.guideMatchTransient.clear();
        g_vk.guideMatchFailures = 0;
        g_vk.reapplied = OwnedImage {};
        g_vk.reapply.Abandon();
        g_vk.reapplyRetryMs = 0;

        g_vk.device = VK_NULL_HANDLE;
        g_vk.width = 0;
        g_vk.height = 0;
        g_vk.workWidth = 0;
        g_vk.workHeight = 0;
        g_vk.timedFrames = 0;
        g_vk.meterFrames = 0;
        g_vk.exposureLatch.Reset();
        g_vk.lastGpuTime.reset();
        g_vk.ngxInitialised = false;
        g_vk.reset = true;
        return;
    }

    if (RouteRecordingBusy())
        return; // A drain cannot invalidate an executable recording owned by the application.

    // The device is alive (real teardown): drain before freeing so nothing the GPU is still using is
    // destroyed under it, the same rule as the resize path. A drain that did not succeed proves nothing: abandon.
    if (g_vk.device != VK_NULL_HANDLE && vkDeviceWaitIdle(g_vk.device) != VK_SUCCESS)
    {
        ShutdownVk(false);
        return;
    }

    FreeRouteObjects();
}

// ---------------------------------------------------------------------------------------------
// The way back to the Vulkan present host (DlssNr_VkPresentModel.h, DlssNr_VkModelOwner.h): the after-upscale route's
// side of a hand-back, and of its device going.
// ---------------------------------------------------------------------------------------------

bool AfterUpscaleIdleOn(VkDevice device)
{
    std::lock_guard<std::mutex> lock(g_ownerMutex);
    return device != VK_NULL_HANDLE &&
           g_owner.IdleAfterUpscaleDevice(OwnerNowMs()) == reinterpret_cast<uint64_t>(device);
}

bool BeginAfterUpscaleHandBack(VkDevice device)
{
    std::lock_guard<std::mutex> lock(g_ownerMutex);
    return g_owner.BeginHandBack(reinterpret_cast<uint64_t>(device), OwnerNowMs());
}

AfterUpscaleHandBack FinishAfterUpscaleHandBack(VkDevice device, std::vector<std::string>& lines)
{
    // The route's lock, then the owner's, as the route takes them; never waited for under the host's transport lock.
    // Held by the route evaluating, which asks for the model (calling the hand-back off) or returns without recording.
    std::unique_lock<std::mutex> route(g_vkMutex, std::try_to_lock);
    if (!route.owns_lock())
        return AfterUpscaleHandBack::Busy;

    if (g_vk.device == device && RouteRecordingBusy())
        return AfterUpscaleHandBack::Busy;

    VkModelOwner::HandBack result;
    {
        std::lock_guard<std::mutex> lock(g_ownerMutex);
        result = g_owner.FinishHandBack(reinterpret_cast<uint64_t>(device));
    }

    if (result == VkModelOwner::HandBack::Cancelled)
        return AfterUpscaleHandBack::Cancelled;
    if (result == VkModelOwner::HandBack::NotRetiring)
        return AfterUpscaleHandBack::NotRetiring;

    // The owner token is released with the route lock held. Old recordings have been retired, and the host's
    // drain covers submitted work; no retained recording can later reuse this feature generation.
    if (g_vk.device == device)
    {
        const bool feature = g_vk.feature != nullptr;
        const std::string size = std::to_string(g_vk.width) + "x" + std::to_string(g_vk.height);
        FreeRouteObjects();

        if (feature)
            SessionGuardOff();

        lines.push_back(std::string("DLSS-NR Vulkan: the after-upscale route's model was freed for the hand-back (") +
                        (feature ? "its feature at " + size + ", " : "no feature, ") +
                        "its images, pass and parameter block); NGX stays initialised on the device");
    }
    else
    {
        lines.push_back("DLSS-NR Vulkan: the after-upscale route had nothing on the device to free for the hand-back");
    }

    return AfterUpscaleHandBack::Done;
}

void CancelAfterUpscaleHandBack(VkDevice device)
{
    std::lock_guard<std::mutex> lock(g_ownerMutex);
    g_owner.CancelHandBack(reinterpret_cast<uint64_t>(device));
}

void AfterUpscaleDeviceGone(VkDevice device, bool forgetOnly, std::vector<std::string>& lines)
{
    if (forgetOnly)
        VkPresentHost::AbandonCreationObserver(device);
    // The route's lock may be waited for here: the route never takes the host's transport lock or a queue's present
    // lock, and vkDestroyDevice holds no queue's submit lock.
    {
        std::lock_guard<std::mutex> route(g_vkMutex);
        if (g_nativeAdapter.device == device)
            g_nativeAdapter = {};

        // Actual device retirement: admissions are stopped by the caller's transport and route locks.
        // The registry owns metadata only; destroy versus abandon below still follows the proven drain result.
        if (g_vk.device == device)
        {
            if (forgetOnly)
            {
                ForgetMeterReadback();
                ForgetMotionProbe();
            }
            else
            {
                g_vk.meterPending.Abandon(); // Drained teardown below will destroy the still-owned allocations.
                AbandonMotionProbeReadbacks();
            }
        }
        PairCapture::DeviceGoneVkLocked(device, !forgetOnly);
        VkRecording::Recordings().ForgetDevice((uint64_t) device);

        if (device != VK_NULL_HANDLE && g_vk.device == device)
        {
            const bool feature = g_vk.feature != nullptr;

            if (forgetOnly)
            {
                // Nothing called on a lost device, nor on one whose GPU was not proven done: forgotten, its destruction
                // frees them.
                ShutdownVk(false);
                lines.push_back("DLSS-NR Vulkan: the after-upscale route's objects on the device are abandoned with it "
                                "(the device is lost, or work on it was never seen complete)");
            }
            else
            {
                // Freed before the device goes and before NGX is shut down on it (its children must go first, the
                // feature before NGX): the host drained every queue of the device behind fences of its own, all seen
                // signalled, so nothing the GPU runs can still use them -- no device-wide wait, which could block every
                // present unbounded on a hung GPU.
                FreeRouteObjects();
                lines.push_back("DLSS-NR Vulkan: the after-upscale route's objects on the device freed before it "
                                "goes");
            }

            if (feature)
                SessionGuardOff();
        }
    }

    std::lock_guard<std::mutex> lock(g_ownerMutex);
    g_owner.DeviceGone(reinterpret_cast<uint64_t>(device));
}

// ---------------------------------------------------------------------------------------------
// The Vulkan present host's model (DlssNr_VkPresentModel.h)
// ---------------------------------------------------------------------------------------------

namespace
{
using VkPresentHost::NrSkip;

// Timestamp pairs for the pass's GPU time: more than the frames that can be in flight, so a frame finds one free.
constexpr uint32_t kPresentQueryPairs = 8;

// DlssNr_Vk's constant/descriptor slots (kSlotsPerFrame 6 x kFramesInFlight 3), handed out in order.
constexpr uint64_t kPresentPassSlots = 18;

// The device the present host brought the driver's NGX core up on (NVNGXProxy holds one), if it did, and the device it
// last initialised NGX on through the forwarder. Written by the model's builder thread, read at vkDestroyDevice: both
// under g_presentNgxMutex (below).
VkCore::Token g_presentCore;
VkDevice g_presentForwarderDevice = VK_NULL_HANDLE;

// A feature and images replaced while frames that used them were in flight: freed once every one of those frames is
// seen complete, never before.
struct RetiredSet
{
    void* feature = nullptr;
    VkCore::Token coreToken;
    std::vector<OwnedImage> images;
    SynthMotion::VkImages synth; // the synthesized-motion estimator's images for that size, if it had them
    PresentHdr::VkConversion hdr;
    std::vector<uint64_t> waitFor;
};

// Metadata identity is checked and consumed before the proxy calls the existing ABI adapter.
void ShutdownPresentCore(VkCore::Token token, bool forgetOnly = false)
{
    NVNGXProxy::ShutdownOwnedVulkan(token, forgetOnly);
}

// The forwarder's record of an NGX call's result (an exported int), as NGX names it.
std::string LastNgxResult(const char* variable)
{
    const auto* value = g_fwd.module != nullptr ? (const int*) GetProcAddress(g_fwd.module, variable) : nullptr;

    if (value == nullptr)
        return "result not recorded";

    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", static_cast<unsigned int>(*value));
    return text;
}

std::wstring PresentModelDataPath()
{
    // NGX wants a writable folder for its own files. Nothing populates State's path when no game initialised NGX,
    // which is exactly this route's case: OptiScaler's own folder, where its log is written, is writable.
    if (!State::Instance().NVNGX_ApplicationDataPath.empty())
        return State::Instance().NVNGX_ApplicationDataPath;

    return Util::DllPath().parent_path().wstring();
}
} // namespace

// --- The model's builds, off the present path ------------------------------------------------------------------
//
// Everything that brings the model up or resizes it runs on one process-wide builder thread, never inside the game's
// vkQueuePresentKHR (nr-vulkan-present-host.md, "Off the present path"): the forwarder, NGX's initialisation on the
// device, the driver core's bring-up and its capability block, the composition pass, the images, the zero guides'
// clear and the feature's creation, whose GPU work the builder submits through the host and waits for. A job's product
// is handed to the present path only once that work is seen complete; while a job is queued or running, the present
// path makes no NGX call for its model.

namespace
{
using VkPresentHost::BuildKey;
using VkPresentHost::BuildState;

// The config a feature is built with, read once when the job is posted.
struct BuildConfig
{
    int preset = 0;
    float intensity = 0.0f;
    int style = 0;
    float localStructure = 0.0f;
    float localTone = 0.0f;
    float skinStructure = 0.0f;
    int autoMask = 0;
};

struct PresentBuildJob
{
    // Inputs, set before the job is posted; the builder only reads them.
    VkPresentModelDevice dev;
    BuildKey key;
    bool needDevice = false;               // the model's first job: everything of the device's too
    NVSDK_NGX_Parameter* params = nullptr; // the model's capability block when !needDevice
    BuildConfig config;
    uint64_t postedMs = 0;
    // key.synth with no estimator pipelines on the model yet: the device's part of the estimator is made too.
    bool needSynthPipelines = false;

    std::atomic<BuildState> state { BuildState::Queued };
    std::atomic<bool> orphaned { false }; // its model is gone (device lost or destroyed): touch nothing of it
    std::mutex doneMutex;
    std::condition_variable done;

    // Outputs, written by the builder before `state` leaves Running (release), read after (acquire).
    bool ngxInitialised = false;
    VkCore::Token coreToken;
    bool coreReady = false;
    NVSDK_NGX_Parameter* newParams = nullptr;
    bool floatSlotKnown = false;
    std::unique_ptr<DlssNr_Vk> pass;
    VkQueryPool queryPool = VK_NULL_HANDLE;
    double tickNs = 0.0;
    uint64_t tickMask = ~0ull;
    void* feature = nullptr;
    OwnedImage output, proxy, keep, proxySmall, depth, motion;
    OwnedImage hdrOriginal, hdrLinear, hdrEncoded;
    PresentHdr::VkConversion hdr;
    // Synthesized motion (stage 5), with key.synth: the estimator's pipelines (needSynthPipelines) and its images for
    // this size. synthOff: why it could not be made; the product is then built without it (zero motion), never refused.
    SynthMotion::VkPipelines synthPipelines;
    SynthMotion::VkImages synthImages;
    std::string synthOff;
    std::string failure;     // empty: Done
    bool hdrFailure = false; // only the optional conversion failed, so another profile/size may still run
    bool retry = false;      // a failure that frees everything and asks again later (the queue's locks stayed busy)
    bool lost = false;       // the device was lost during it: the host marks the device lost
    std::vector<std::string> lines;
    uint64_t startedMs = 0;
    uint64_t finishedMs = 0;

    std::array<OwnedImage*, 9> Images()
    {
        return { &output, &proxy, &keep, &proxySmall, &depth, &motion, &hdrOriginal, &hdrLinear, &hdrEncoded };
    }

    void Say(std::string line) { lines.push_back("DLSS-NR Vulkan present host: " + std::move(line)); }

    // Whatever is still in it when the last reference goes is forgotten, never destroyed: a product handed over has
    // left it, one freed by the builder is gone, and anything else belongs to an orphaned job or an abandoned model.
    ~PresentBuildJob();
};

// The devices the present host brought the driver's NGX core up on, and initialised NGX on through the forwarder.
// Written by the builder thread, read at vkDestroyDevice under the host's transport lock: under their own lock.
std::mutex g_presentNgxMutex;

// Whatever a job made, freed on its own thread: nothing of it ever reached the GPU, or its GPU work was seen complete.
void FreeBuild(PresentBuildJob& job)
{
    VkDevice d = job.dev.device;

    if (job.feature != nullptr && g_fwd.release != nullptr && NVNGXProxy::VulkanCoreMatches(job.coreToken))
        g_fwd.release(job.feature);
    job.feature = nullptr;

    job.hdr.Destroy(d);
    for (OwnedImage* image : job.Images())
        DestroyImageOn(d, *image);

    job.pass.reset();

    SynthMotion::DestroyVkImages(d, job.synthImages);
    SynthMotion::DestroyVkPipelines(job.synthPipelines);

    if (job.queryPool != VK_NULL_HANDLE)
    {
        vkDestroyQueryPool(d, job.queryPool, nullptr);
        job.queryPool = VK_NULL_HANDLE;
    }

    if (job.newParams != nullptr)
    {
        if (!NVNGXProxy::VulkanCoreMatches(job.coreToken))
            job.newParams = nullptr;
        if (const auto destroy = NVNGXProxy::VULKAN_DestroyParameters(); destroy && job.newParams)
            destroy(job.newParams);
        job.newParams = nullptr;
    }
}

// Forget whatever a job made, calling nothing: its GPU work may not be over, or its device may be gone.
void ForgetBuild(PresentBuildJob& job)
{
    job.hdr = {};
    (void) job.pass.release();
    job.feature = nullptr;
    job.newParams = nullptr;
    job.queryPool = VK_NULL_HANDLE;
    for (OwnedImage* image : job.Images())
        *image = OwnedImage {};
    job.synthImages = SynthMotion::VkImages {};
    job.synthPipelines = SynthMotion::VkPipelines {};
}

PresentBuildJob::~PresentBuildJob() { ForgetBuild(*this); }

// One job, on the builder thread. Returns with `failure` empty and the product in the job, or with the reason; what it
// made is then freed (nothing reached the GPU, or its work is over), or forgotten (its work may still run).
void RunBuild(PresentBuildJob& job)
{
    using namespace VkPresentHost;
    ActivityScope activity("model build", reinterpret_cast<uint64_t>(job.dev.device), kBuildStallMs);
    CurrentActivity current(activity);

    const VkDevice d = job.dev.device;
    const VkPhysicalDevice pd = job.dev.physical;
    NVSDK_NGX_Parameter* params = job.params;

    const auto stop = [&job](std::string why, bool free = true)
    {
        job.failure = std::move(why);
        if (job.orphaned.load(std::memory_order_acquire) || job.lost || !free)
            ForgetBuild(job);
        else
            FreeBuild(job);
    };

    // The worker can pick up the job after another route has latched a driver refusal.
    if (DriverGate::Refuses())
        return stop(DriverGate::Reason());

    // Admit never asks for one (kDlssNrMinExtent); whatever did, nothing is built below the floor.
    if (DlssNr::BelowMinExtent(job.key.width, job.key.height, job.key.workWidth, job.key.workHeight))
        return stop("a build was asked for " + std::to_string(job.key.width) + "x" + std::to_string(job.key.height) +
                    " (working " + std::to_string(job.key.workWidth) + "x" + std::to_string(job.key.workHeight) +
                    "), below " + std::to_string(kDlssNrMinExtent) + " pixels; the model is not built that small");

    if (job.needDevice)
    {
        activity.Stage("loading the forwarder");
        if (const char* why = LoadForwarderShared())
            return stop(why);

        auto snippet = FindSnippet();
        if (!snippet.has_value())
            return stop(DlssNr::ModelFile::NotFoundReason());

        // Before init and the first build, so the model's own account of them is in the log.
        DlssNr::ModelLog::Install(*snippet);

        // Four bits, one per entry point: anything short of fifteen and the model's Vulkan surface is not all there.
        const int probe = g_fwd.probe != nullptr ? g_fwd.probe(snippet->wstring().c_str()) : 0;
        if (probe != 15)
            return stop("the model does not expose a complete Vulkan surface (probe " + std::to_string(probe) + ")");

        // Cold: no application NGX initialisation exists to reuse. The same SDK version the after-upscale route
        // initialises with. The forwarder answers 1 at once for the device it already initialised.
        activity.Stage("initialising NGX on the device (the model's snippet, through the forwarder)");
        const std::wstring dataPath = PresentModelDataPath();
        int result = 0;
        {
            // Never at the same moment as a vkCreateDevice (DlssNr_DriverInitGate.h); the builder holds no lock of
            // ours.
            DlssNr::DriverInitGate::Scope gate(DlssNr::DriverInitGate::Hold::Ngx, true,
                                               "the model's NGX initialisation (Vulkan present host)");
            result = g_fwd.init(snippet->wstring().c_str(), dataPath.c_str(), (void*) job.dev.instance, (void*) pd,
                                (void*) d, 0x0000015);
        }
        if (result != 1)
        {
            if (DriverGate::NoteNgxResult(static_cast<unsigned int>(result)))
                return stop(DriverGate::kOutOfDateReason);
            std::string fault;
            if (ModelFaulted(&fault))
                return stop("the model faulted inside its own code (" + fault + "); off for this session");
            return stop("NVSDK_NGX_VULKAN_Init_Ext returned " + std::to_string(result) + " on this device (NGX " +
                        LastNgxResult("dlssnr_vk_last_init") + ")");
        }

        job.ngxInitialised = true;
        char device[24];
        std::snprintf(device, sizeof(device), "0x%llX",
                      static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(d)));
        job.Say(std::string("the model initialised on device ") + device +
                " (cold: no application NGX initialisation; the driver's NGX core brought up on it)");

        // The driver's NGX core on this device, as the D3D12 route brings it up: the model's feature wants the core's
        // own capability block, which carries the snippet's and the presets' callbacks.
        activity.Stage("bringing the driver's NGX core up on the device");
        // The lock guards the two device records only, never an NGX call: vkDestroyDevice takes it under the host's
        // transport lock, and must not wait behind an opaque bring-up.
        VkCore::Token olderCore;
        {
            std::lock_guard<std::mutex> lock(g_presentNgxMutex);
            g_presentForwarderDevice = d;
            if (g_presentCore && g_presentCore.device != reinterpret_cast<uintptr_t>(d))
            {
                olderCore = g_presentCore;
                g_presentCore = {};
            }
        }
        if (olderCore)
            ShutdownPresentCore(olderCore);

        VkCore::Token started;
        {
            DlssNr::DriverInitGate::Scope gate(DlssNr::DriverInitGate::Hold::Ngx, true,
                                               "the driver's NGX core bring-up (Vulkan present host)");
            if (!NVNGXProxy::InitVulkan(job.dev.instance, pd, d, vkGetInstanceProcAddr, vkGetDeviceProcAddr, &started))
                return stop("the driver's NGX core is unavailable or belongs to another device");
        }
        if (started)
        {
            std::lock_guard<std::mutex> lock(g_presentNgxMutex);
            g_presentCore = started;
        }
        job.coreToken = NVNGXProxy::VulkanCore();
        if (!job.coreToken || job.coreToken.device != reinterpret_cast<uintptr_t>(d))
            return stop("the driver's NGX core changed during bring-up");
        job.coreReady = true;

        activity.Stage("reading the driver core's capability block");
        const auto capabilities = NVNGXProxy::VULKAN_GetCapabilityParameters();
        if (capabilities == nullptr || capabilities(&job.newParams) != NVSDK_NGX_Result_Success ||
            job.newParams == nullptr)
        {
            job.newParams = nullptr;
            return stop("the driver's NGX core gave no capability parameters");
        }
        params = job.newParams;
        if (!NVNGXProxy::VulkanCoreMatches(job.coreToken))
            return stop("the driver core went away while reading its capabilities");

        // Before anything is written to it, where this block keeps floats.
        DiscoverFloatSlotFor(job.floatSlotKnown, params);

        if (job.dev.timestampValidBits != 0)
        {
            VkPhysicalDeviceProperties props {};
            vkGetPhysicalDeviceProperties(pd, &props);

            if (props.limits.timestampPeriod > 0.0f)
            {
                VkQueryPoolCreateInfo info {};
                info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
                info.queryType = VK_QUERY_TYPE_TIMESTAMP;
                info.queryCount = kPresentQueryPairs * 2;

                if (vkCreateQueryPool(d, &info, nullptr, &job.queryPool) == VK_SUCCESS)
                {
                    job.tickNs = props.limits.timestampPeriod;
                    job.tickMask =
                        job.dev.timestampValidBits >= 64 ? ~0ull : ((1ull << job.dev.timestampValidBits) - 1);
                }
                else
                {
                    job.queryPool = VK_NULL_HANDLE;
                }
            }
        }

        activity.Stage("creating the composition pass");
        job.pass = std::make_unique<DlssNr_Vk>("Neural Rendering (present host)", d, pd);
        if (!job.pass->IsInit())
            return stop("the composition pass could not be created");
    }

    if (job.orphaned.load(std::memory_order_acquire))
        return stop("its model was abandoned");
    if (job.coreToken && !NVNGXProxy::VulkanCoreMatches(job.coreToken))
        return stop("the driver core changed before the model build");

    // Synthesized motion's device part (stage 5): whether the device can run the estimator at all, and its pipelines,
    // once per model. Neither ever fails the build: the product is then made without the estimator, on zero motion.
    if (job.key.synth)
    {
        activity.Stage("making the synthesized-motion estimator's pipelines");
        job.synthOff = SynthMotion::VkUnsupported(pd, job.dev.apiVersion);
        if (job.synthOff.empty() && job.needSynthPipelines &&
            !SynthMotion::CreateVkPipelines(d, job.synthPipelines, job.synthOff) && job.synthOff.empty())
            job.synthOff = "its pipelines could not be made";
    }

    if (job.orphaned.load(std::memory_order_acquire))
        return stop("its model was abandoned");
    if (job.coreToken && !NVNGXProxy::VulkanCoreMatches(job.coreToken))
        return stop("the driver core changed before the model build");

    // The images for this size. The guides are made at the working size: a resample of a constant is the constant,
    // so this is the source-to-working scaling done once, exactly.
    activity.Stage("allocating the model's images");
    const BuildKey& k = job.key;
    const bool reduced = k.workWidth != k.width || k.workHeight != k.height;
    const VkFormat working = VK_FORMAT_R16G16B16A16_SFLOAT;
    const bool images = CreateImageOn(d, pd, job.output, k.workWidth, k.workHeight, working, true) &&
                        CreateImageOn(d, pd, job.proxy, k.width, k.height, working, true) &&
                        CreateImageOn(d, pd, job.keep, k.width, k.height, working, true) &&
                        (!reduced || CreateImageOn(d, pd, job.proxySmall, k.workWidth, k.workHeight, working, true)) &&
                        CreateImageOn(d, pd, job.depth, k.workWidth, k.workHeight, VK_FORMAT_R32_SFLOAT, false) &&
                        CreateImageOn(d, pd, job.motion, k.workWidth, k.workHeight, VK_FORMAT_R16G16_SFLOAT, false);
    if (!images)
        return stop("the model's images could not be allocated at " + std::to_string(k.width) + "x" +
                    std::to_string(k.height));

    if (k.hdrProfile != 0)
    {
        job.hdrFailure = true;
        activity.Stage("building HDR conversion resources");
        const auto raw = static_cast<VkFormat>(k.rawFormat);
        if (!PresentHdr::VkConversion::Supports(pd, raw, k.width, k.height))
            return stop("HDR conversion format capabilities unavailable; the frame stays original");
        if (!CreateImageOn(d, pd, job.hdrOriginal, k.width, k.height, raw, false, &job.lost, false) ||
            !CreateImageOn(d, pd, job.hdrLinear, k.width, k.height, working, true, &job.lost) ||
            !CreateImageOn(d, pd, job.hdrEncoded, k.width, k.height, PresentHdr::VkConversion::EncodedFormat(raw), true,
                           &job.lost) ||
            !job.hdr.Create(d, pd, k.width, k.height, k.hdrProfile, raw, job.hdrOriginal.view, job.hdrLinear.view,
                            job.hdrEncoded.view))
        {
            job.lost = job.lost || job.hdr.lost;
            return stop("HDR conversion resources could not be built; the frame stays original");
        }
        job.hdrFailure = false;
        job.Say("HDR conversion resources built off the present path for " + std::to_string(k.width) + "x" +
                std::to_string(k.height) + ", " + VkPresentHost::FormatName(k.rawFormat));
    }

    job.Say("the model's images built for " + std::to_string(k.width) + "x" + std::to_string(k.height) + " (working " +
            std::to_string(k.workWidth) + "x" + std::to_string(k.workHeight) +
            "), zero guides (constant depth, no motion) at the working size");

    if (job.orphaned.load(std::memory_order_acquire))
        return stop("its model was abandoned");
    if (job.coreToken && !NVNGXProxy::VulkanCoreMatches(job.coreToken))
        return stop("the driver core changed before the model build");

    // One command buffer of the builder's own: the pass's one-time setup, the guides' clear, and the feature's creation
    // with its initialisation.
    activity.Stage("recording the feature's creation (NGX)");
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo poolInfo { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    poolInfo.queueFamilyIndex = k.family;
    if (vkCreateCommandPool(d, &poolInfo, nullptr, &pool) != VK_SUCCESS)
        return stop("the build's command pool could not be made");

    const auto dropPool = [&]()
    {
        vkDestroyCommandPool(d, pool, nullptr);
        pool = VK_NULL_HANDLE;
    };

    VkCommandBufferAllocateInfo allocate { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    allocate.commandPool = pool;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    VkCommandBufferBeginInfo begin { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkAllocateCommandBuffers(d, &allocate, &cmd) != VK_SUCCESS || vkBeginCommandBuffer(cmd, &begin) != VK_SUCCESS)
    {
        dropPool();
        return stop("the build's command buffer could not be begun");
    }

    if (job.pass != nullptr && !job.pass->Prepare(cmd))
    {
        dropPool();
        return stop("the composition pass's placeholder could not be made");
    }

    // The zero guides: cleared and left in GENERAL, where the model reads them; the fence makes the writes visible.
    {
        VkImageMemoryBarrier toClear[2] {};
        VkImageMemoryBarrier toRead[2] {};
        OwnedImage* guides[2] = { &job.depth, &job.motion };

        for (int i = 0; i < 2; ++i)
        {
            toClear[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            toClear[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toClear[i].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toClear[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toClear[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toClear[i].image = guides[i]->image;
            toClear[i].subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            toClear[i].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;

            toRead[i] = toClear[i];
            toRead[i].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toRead[i].newLayout = VK_IMAGE_LAYOUT_GENERAL;
            toRead[i].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toRead[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        }

        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                             nullptr, 2, toClear);

        const VkClearColorValue zero {};
        const VkImageSubresourceRange range { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        vkCmdClearColorImage(cmd, job.depth.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);
        vkCmdClearColorImage(cmd, job.motion.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range);

        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                             nullptr, 2, toRead);

        job.depth.layout = VK_IMAGE_LAYOUT_GENERAL;
        job.motion.layout = VK_IMAGE_LAYOUT_GENERAL;
    }

    // The estimator's images for the model's working size (it reads the model's input), moved into GENERAL and cleared
    // in this same buffer. A failure leaves the product without them.
    if (job.key.synth && job.synthOff.empty())
    {
        activity.Stage("allocating the synthesized-motion estimator's images");
        if (SynthMotion::CreateVkImages(d, pd, k.workWidth, k.workHeight, cmd, job.synthImages, job.synthOff))
            job.Say("synthesized motion: the estimator's images made for " + std::to_string(k.workWidth) + "x" +
                    std::to_string(k.workHeight) + ", the model's working size (FidelityFX optical flow on Vulkan)");
    }

    // The feature, built cold: no game parameters, the tuning from the config, UI correction on as the after-upscale
    // route creates it. Its initialisation is recorded into this buffer.
    const BuildConfig& c = job.config;
    {
        DlssNr::DriverInitGate::Scope gate(DlssNr::DriverInitGate::Hold::Ngx, true,
                                           "the model's feature creation (Vulkan present host)");
        job.feature = g_fwd.create((void*) cmd, params, k.workWidth, k.workHeight, c.preset, c.intensity, c.style,
                                   c.localStructure, c.localTone, c.skinStructure, c.autoMask, 1);
    }
    if (job.feature == nullptr)
    {
        vkEndCommandBuffer(cmd);
        dropPool();
        const char* why = VkCreateFailure();
        std::string fault;
        if (ModelFaulted(&fault))
            return stop("the model faulted inside its own code (" + fault + "); off for this session");
        return stop(std::string(why) + " at " + std::to_string(k.workWidth) + "x" + std::to_string(k.workHeight) +
                    " (NGX " + LastNgxResult("dlssnr_vk_last_create") + ")");
    }

    if (vkEndCommandBuffer(cmd) != VK_SUCCESS)
    {
        dropPool();
        return stop("the build's command buffer could not be ended");
    }

    if (job.orphaned.load(std::memory_order_acquire))
    {
        dropPool();
        return stop("its model was abandoned");
    }

    // Submitted through the host (the work queue's locks as a borrower takes them, its trampoline), and waited for.
    activity.Stage("submitting the build's GPU work");
    const VkResult submitted = job.dev.submit
                                   ? job.dev.submit(cmd, k.family, kBuildGpuWaitMs * 1000000ull, job.orphaned)
                                   : VK_ERROR_INITIALIZATION_FAILED;
    if (submitted == VK_SUCCESS)
    {
        dropPool();
        job.Say("the model's feature is up at " + std::to_string(k.workWidth) + "x" + std::to_string(k.workHeight) +
                " (frame " + std::to_string(k.width) + "x" + std::to_string(k.height) + ")");
        // Logged only. A fault inside the callback is reported by the host's next call into the model, which the
        // forwarder then refuses.
        AskModelVramVk(params, "present host");
        return;
    }

    if (submitted == VK_NOT_READY)
    {
        // Never submitted: the work queue's locks stayed busy. Everything goes, and a later frame asks again.
        dropPool();
        job.retry = true;
        return stop("the work queue's locks stayed busy for " + std::to_string(kBuildQueueLockWaitMs) +
                    " ms; the build is asked for again");
    }

    if (submitted == VK_TIMEOUT)
        return stop("the build's GPU work was not seen complete in " + std::to_string(kBuildGpuWaitMs / 1000) +
                        " s; what it made is left, never freed under the GPU",
                    false);

    // Orphaned while it waited (its device is going): nothing more is called on the device.
    if (submitted == VK_INCOMPLETE)
        return stop("its model was abandoned while its GPU work was waited for", false);

    // A failed submit (never queued: everything may go) or a lost device (nothing may be called).
    if (submitted == VK_ERROR_DEVICE_LOST)
    {
        job.lost = true;
        return stop("the device was lost during the build", false);
    }

    dropPool();
    return stop("the build's submit returned " + std::to_string(submitted));
}

// The process's builder: one thread, one job at a time, in the order they were posted. Started on the first job, so
// with the present host off, or never reaching a model, it never exists.
class PresentBuilder
{
  public:
    void Post(std::shared_ptr<PresentBuildJob> job)
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _queue.push_back(std::move(job));
        if (!_started)
        {
            _started = true;
            std::thread([this]() { Run(); }).detach();
        }
        _cv.notify_one();
    }

  private:
    void Run()
    {
        VkPresentHost::SetThreadTag(static_cast<uint32_t>(GetCurrentThreadId()));

        for (;;)
        {
            std::shared_ptr<PresentBuildJob> job;
            {
                std::unique_lock<std::mutex> lock(_mutex);
                _cv.wait(lock, [this]() { return !_queue.empty(); });
                job = std::move(_queue.front());
                _queue.pop_front();
            }

            job->startedMs = OwnerNowMs();
            if (job->orphaned.load(std::memory_order_acquire))
            {
                job->failure = "its model was abandoned before the build began";
            }
            else
            {
                job->state.store(BuildState::Running, std::memory_order_release);
                RunBuild(*job);

                // Orphaned while it ran: whatever it made is the device's to reclaim (or the device is gone), so it is
                // forgotten here and never handed over.
                if (job->orphaned.load(std::memory_order_acquire))
                {
                    ForgetBuild(*job);
                    if (job->failure.empty())
                        job->failure = "its model was abandoned while it was being built";
                }
            }
            job->finishedMs = OwnerNowMs();

            {
                std::lock_guard<std::mutex> lock(job->doneMutex);
                job->state.store(job->failure.empty() ? BuildState::Done : BuildState::Failed,
                                 std::memory_order_release);
            }
            job->done.notify_all();
        }
    }

    std::mutex _mutex;
    std::condition_variable _cv;
    std::deque<std::shared_ptr<PresentBuildJob>> _queue;
    bool _started = false;
};

PresentBuilder& Builder()
{
    static PresentBuilder* builder = new PresentBuilder(); // never destroyed: its thread may outlive static teardown
    return *builder;
}
} // namespace

static_assert(VkPresentHost::kSynthMinWidth == SynthMotion::Estimator_Vk::MinWidth &&
                  VkPresentHost::kSynthMinHeight == SynthMotion::Estimator_Vk::MinHeight,
              "the build key asks for the estimator only at a size it can run at");

// --- The model, on the present path ----------------------------------------------------------------------------

struct VkPresentModel::Impl
{
    VkPresentModelDevice dev;

    bool failed = false;
    std::string failure;
    std::vector<std::string> lines; // for the host to log once its lock is released

    // The device's, from the model's first build.
    bool deviceReady = false;
    bool ngxInitialised = false;
    VkCore::Token coreToken;
    bool coreReady = false;                // the driver's NGX core is up on this device (NVNGXProxy)
    NVSDK_NGX_Parameter* params = nullptr; // the core's capability block
    std::unique_ptr<DlssNr_Vk> pass;

    // The product: built for `key`, its GPU initialisation seen complete.
    bool built = false;
    BuildKey key;
    void* feature = nullptr;
    OwnedImage output;     // the model's answer, at the working size
    OwnedImage proxy;      // the encode's display-referred proxy, full size
    OwnedImage keep;       // the untouched frame, full size
    OwnedImage proxySmall; // the proxy at the working size, below native only
    OwnedImage depth;      // zero guides at the working size: constant depth ...
    OwnedImage motion;     // ... and no motion
    OwnedImage hdrOriginal, hdrLinear, hdrEncoded;
    PresentHdr::VkConversion hdr;
    bool saidHdr = false;
    std::optional<BuildKey> hdrFailure;

    // Synthesized motion (stage 5, [DlssNr] SynthMotion): the estimator's pipelines (the device's, from the first build
    // that asked for them) and its images (the product's, with key.synth), its history, and the field as NGX is handed
    // it. synthOff: why the estimator cannot run on this device, latched; the model then keeps zero motion.
    SynthMotion::VkPipelines synthPipelines;
    SynthMotion::VkImages synthImages;
    SynthMotion::Estimator_Vk estimator;
    NVSDK_NGX_Resource_VK fieldNgx {};
    std::string synthOff;
    uint64_t lastSynthMs = 0; // the estimator's last recording, for the gap rule
    bool synthRecorded =
        false; // the frame being recorded carries an estimate: Submitted confirms it, Discarded drops it
    bool lastSynthesized = false;
    bool saidField = false; // "the first field handed to the model", once per product

    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t workWidth = 0;
    uint32_t workHeight = 0;
    bool reset = true;
    bool saidRuns = false; // "the model runs at present", once per product

    // The job building the next product, if any.
    std::shared_ptr<PresentBuildJob> job;

    VkQueryPool queryPool = VK_NULL_HANDLE;
    double tickNs = 0.0;
    uint64_t tickMask = ~0ull;
    std::array<uint64_t, kPresentQueryPairs> queryTicket {}; // 0: free

    std::vector<uint64_t> pending; // submitted, not yet seen complete

    // The pass's descriptor/constant ring: DlssNr_Vk hands out its eighteen slots in order, one per dispatch, with no
    // completion test. Every dispatch recorded is counted here, discarded recordings' included (they advanced the
    // ring too), and each submitted frame keeps the count at its first, so a frame is admitted only while the oldest
    // frame in flight is less than a ring behind it.
    uint64_t dispatches = 0;
    uint64_t recordFirst = 0;
    std::vector<std::pair<uint64_t, uint64_t>> firstDispatch; // ticket, the dispatch count at its first
    std::vector<RetiredSet> retired;
    VkRenderAdapter renderAdapter;

    void Say(std::string line) { lines.push_back("DLSS-NR Vulkan present host: " + std::move(line)); }

    VkPresentAdmission Latch(NrSkip skip, std::string why)
    {
        if (!failed)
        {
            failed = true;
            failure = std::move(why);
            Say("the model is off on this device: " + failure);
        }

        return { skip, failure };
    }

    bool FaultLatched()
    {
        std::string description;
        if (!ModelFaulted(&description))
            return false;

        Latch(NrSkip::Unavailable, "the model faulted inside its own code (" + description + "); off for this session");
        return true;
    }

    BuildState JobState() const { return job ? job->state.load(std::memory_order_acquire) : BuildState::None; }

    // A job queued or running: no NGX call of this model's may be made on the present path.
    bool Building() const
    {
        const BuildState state = JobState();
        return state == BuildState::Queued || state == BuildState::Running;
    }

    // The device was lost during a build: the host marks the device lost, and nothing of the model's is freed.
    bool deviceLost = false;

    bool Lost() const
    {
        // JobState's acquire publishes the worker's non-atomic result. Never read it while the worker can write it.
        const BuildState state = JobState();
        return deviceLost || (job && (state == BuildState::Done || state == BuildState::Failed) && job->lost);
    }

    // A job still queued is called off (the builder skips it, touching nothing): a model giving the model up does not
    // wait behind other work the builder has.
    void CancelQueued()
    {
        if (JobState() == BuildState::Queued)
            job->orphaned.store(true, std::memory_order_release);
    }

    std::array<OwnedImage*, 9> Images()
    {
        return { &output, &proxy, &keep, &proxySmall, &depth, &motion, &hdrOriginal, &hdrLinear, &hdrEncoded };
    }

    void Free(RetiredSet& set)
    {
        if (set.feature != nullptr && g_fwd.release != nullptr && NVNGXProxy::VulkanCoreMatches(set.coreToken))
            g_fwd.release(set.feature);

        set.feature = nullptr;

        for (OwnedImage& image : set.images)
            DestroyImageOn(dev.device, image);

        set.images.clear();
        set.hdr.Destroy(dev.device);
        SynthMotion::DestroyVkImages(dev.device, set.synth);
    }

    // Free the retired sets nothing in flight uses any more -- never while a job runs, since releasing a feature is an
    // NGX call and the builder's are not to be overlapped.
    void FreeRetired()
    {
        if (Building() || Lost())
            return;

        for (auto it = retired.begin(); it != retired.end();)
        {
            if (it->waitFor.empty())
            {
                Free(*it);
                it = retired.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    // The current product into the retired list, to be freed once the frames that used it are seen complete.
    void RetireProduct()
    {
        RetiredSet old;
        old.feature = feature;
        old.hdr = hdr;
        hdr = {};
        for (OwnedImage* image : Images())
        {
            if (image->image != VK_NULL_HANDLE || image->memory != VK_NULL_HANDLE)
                old.images.push_back(*image);
            *image = OwnedImage {};
        }
        old.synth = synthImages;
        synthImages = SynthMotion::VkImages {};
        fieldNgx = NVSDK_NGX_Resource_VK {};
        estimator.Restart();
        synthRecorded = false;
        old.waitFor = pending;
        old.coreToken = coreToken;
        feature = nullptr;
        built = false;
        width = height = workWidth = workHeight = 0;

        if (old.feature != nullptr || !old.images.empty() || old.synth.motion.image != VK_NULL_HANDLE)
            retired.push_back(std::move(old));
    }

    void Request(const BuildKey& want)
    {
        RetireProduct();

        auto& cfg = *Config::Instance();
        auto next = std::make_shared<PresentBuildJob>();
        next->dev = dev;
        next->key = want;
        next->needDevice = !deviceReady;
        next->params = params;
        next->coreToken = coreToken;
        next->config.preset = (int) cfg.DlssNrPreset.value_or_default();
        next->config.intensity = cfg.DlssNrIntensity.value_or_default();
        next->config.style = (int) cfg.DlssNrStyle.value_or_default();
        next->config.localStructure = cfg.DlssNrLocalStructure.value_or_default();
        next->config.localTone = cfg.DlssNrLocalTone.value_or_default();
        next->config.skinStructure = cfg.DlssNrSkinStructure.value_or_default();
        next->config.autoMask = cfg.DlssNrAutoMask.value_or_default() ? 1 : 0;
        next->needSynthPipelines = want.synth && !synthPipelines.Valid();
        next->postedMs = OwnerNowMs();
        job = next;
        Builder().Post(std::move(next));

        Say("the model is being built for " + std::to_string(want.width) + "x" + std::to_string(want.height) +
            " (working " + std::to_string(want.workWidth) + "x" + std::to_string(want.workHeight) + ")" +
            (want.synth ? ", with synthesized motion," : "") +
            " off the present path; frames are carried unchanged until it is ready");
    }

    // A job is over: its product, or its failure. True when it is to be asked for again, at a later frame.
    bool Adopt()
    {
        std::shared_ptr<PresentBuildJob> over = std::move(job);
        for (std::string& line : over->lines)
            lines.push_back(std::move(line));
        over->lines.clear();

        if (over->state.load(std::memory_order_acquire) == BuildState::Failed)
        {
            deviceLost = deviceLost || over->lost;
            if (over->retry && !over->orphaned.load(std::memory_order_acquire))
            {
                Say("the model's build did not reach the GPU (" + over->failure + "); asked for again");
                return true;
            }
            if (over->hdrFailure && !over->lost)
                hdrFailure = over->key;
            Latch(NrSkip::Unavailable, over->failure);
            return false;
        }

        if (over->needDevice)
        {
            deviceReady = true;
            ngxInitialised = over->ngxInitialised;
            coreReady = over->coreReady;
            coreToken = over->coreToken;
            params = over->newParams;
            over->newParams = nullptr;
            pass = std::move(over->pass);
            queryPool = over->queryPool;
            over->queryPool = VK_NULL_HANDLE;
            tickNs = over->tickNs;
            tickMask = over->tickMask;
        }

        // The estimator's: its pipelines once, its images with the product. A product asked for with synthesized motion
        // and built without it records why, and the estimator stays off on this device (the key then stops asking).
        if (over->synthPipelines.Valid())
        {
            synthPipelines = over->synthPipelines;
            over->synthPipelines = SynthMotion::VkPipelines {};
        }
        synthImages = over->synthImages;
        over->synthImages = SynthMotion::VkImages {};
        estimator.Restart();
        synthRecorded = false;
        saidField = false;
        lastSynthMs = 0;

        feature = over->feature;
        over->feature = nullptr;
        hdr = over->hdr;
        over->hdr = {};
        saidHdr = false;
        const auto mine = Images();
        const auto theirs = over->Images();
        for (size_t i = 0; i < mine.size(); ++i)
        {
            *mine[i] = *theirs[i];
            *theirs[i] = OwnedImage {};
        }

        key = over->key;
        if (key.synth && !synthImages.Valid())
        {
            key.synth = false;
            if (synthOff.empty())
            {
                synthOff = over->synthOff.empty() ? std::string("its images were not made") : over->synthOff;
                Say("synthesized motion is off on this device: " + synthOff + "; the model keeps zero motion");
            }
        }

        if (key.synth)
        {
            // The field as NGX is handed it: the whole frame, read only.
            fieldNgx.Type = NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW;
            fieldNgx.Resource.ImageViewInfo.ImageView = synthImages.motion.view;
            fieldNgx.Resource.ImageViewInfo.Image = synthImages.motion.image;
            fieldNgx.Resource.ImageViewInfo.SubresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            fieldNgx.Resource.ImageViewInfo.Format = SynthMotion::kVkMotionFormat;
            fieldNgx.Resource.ImageViewInfo.Width = synthImages.width;
            fieldNgx.Resource.ImageViewInfo.Height = synthImages.height;
            fieldNgx.ReadWrite = false;
        }

        width = key.width;
        height = key.height;
        workWidth = key.workWidth;
        workHeight = key.workHeight;
        built = true;
        reset = true;
        saidRuns = false;

        Say("the model is ready at " + std::to_string(width) + "x" + std::to_string(height) + ", built off the " +
            "present path in " + std::to_string(over->finishedMs - over->postedMs) + " ms (" +
            std::to_string(over->finishedMs - over->startedMs) + " ms of it building)");
        return false;
    }
};

VkPresentModel::VkPresentModel(const VkPresentModelDevice& device) : _impl(std::make_unique<Impl>())
{
    _impl->dev = device;
}

// Neither Release nor Abandon ran: whatever is left is abandoned (nothing here may call Vulkan).
VkPresentModel::~VkPresentModel() { Abandon(); }

// A job running counts; one only queued does not: it is called off when the model is given up (Release).
size_t VkPresentModel::InFlight() const
{
    return _impl->pending.size() + (_impl->JobState() == BuildState::Running ? 1 : 0);
}

bool VkPresentModel::Building() const { return _impl->Building(); }

bool VkPresentModel::DeviceLost() const { return _impl->Lost(); }

void VkPresentModel::Orphan()
{
    if (_impl->job)
        _impl->job->orphaned.store(true, std::memory_order_release);
}

bool VkPresentModel::WaitBuild(uint64_t timeoutMs)
{
    Impl& m = *_impl;
    if (!m.Building())
        return true;

    std::shared_ptr<PresentBuildJob> job = m.job;
    std::unique_lock<std::mutex> lock(job->doneMutex);
    return job->done.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                              [&job]()
                              {
                                  const BuildState state = job->state.load(std::memory_order_acquire);
                                  return state != BuildState::Queued && state != BuildState::Running;
                              });
}

const std::string& VkPresentModel::Failure() const { return _impl->failure; }

std::vector<std::string> VkPresentModel::TakeLines()
{
    std::vector<std::string> lines;
    lines.swap(_impl->lines);
    return lines;
}

VkPresentAdmission VkPresentModel::Admit(uint32_t width, uint32_t height, uint32_t family, uint32_t hdrProfile,
                                         uint32_t rawFormat)
{
    Impl& m = *_impl;

    const auto adapter = m.renderAdapter.For(m.dev.physical, m.dev.device);
    if (const char* why = adapter.Activate())
        return { NrSkip::Unavailable, why };

    // Format refusals are not model faults: a different transport format may be admitted next frame.
    if (!VkStorage::Allows(m.dev.device, { VK_FORMAT_R16G16B16A16_SFLOAT }) ||
        (hdrProfile != 0 && !VkStorage::Allows(m.dev.device, { PresentHdr::VkConversion::EncodedFormat(
                                                                 static_cast<VkFormat>(rawFormat)) })))
        return { NrSkip::Unavailable, "the target format does not support formatless storage writes" };

    if (m.coreReady && !NVNGXProxy::VulkanCoreMatches(m.coreToken))
    {
        m.params = nullptr;
        m.feature = nullptr;
        for (auto& retired : m.retired)
            retired.feature = nullptr;
        m.Latch(NrSkip::Unavailable, "the shared driver NGX core stopped or restarted");
        return { NrSkip::Unavailable, m.failure };
    }

    if (m.failed && m.hdrFailure && !m.deviceLost &&
        (m.hdrFailure->hdrProfile != hdrProfile || m.hdrFailure->rawFormat != rawFormat ||
         m.hdrFailure->width != width || m.hdrFailure->height != height))
    {
        m.failed = false;
        m.failure.clear();
        m.hdrFailure.reset();
    }
    if (m.failed)
        return { NrSkip::Unavailable, m.failure };

    // While a job runs the forwarder's fault record is read, never written, by this thread: no NGX call.
    if (m.FaultLatched())
        return { NrSkip::Unavailable, m.failure };

    // Never above native: on zero guides the model refuses a working size above the frame (FAIL_InvalidParameter),
    // as the D3D12 present hosts found; they clamp it the same way.
    const float workScale = std::clamp(DlssNr::WorkingScale(adapter.automatic), 0.25f, 1.0f);
    const uint32_t workWidth = (uint32_t) (width * workScale + 0.5f);
    const uint32_t workHeight = (uint32_t) (height * workScale + 0.5f);

    // See kDlssNrMinExtent: a probe-sized swapchain must never get a model built for it. The host counts the refusal
    // (NrStats, "too small") and its line gives the first one's text.
    if (DlssNr::BelowMinExtent(width, height, workWidth, workHeight))
    {
        return { NrSkip::TooSmall, std::to_string(width) + "x" + std::to_string(height) + " (working " +
                                       std::to_string(workWidth) + "x" + std::to_string(workHeight) + ") is below " +
                                       std::to_string(kDlssNrMinExtent) +
                                       " pixels; the model is not built that small" };
    }

    const bool synthConfigured = Config::Instance()->DlssNrSynthMotion.value_or_default();
    BuildKey want {
        width,      height, workWidth,
        workHeight, family, VkPresentHost::SynthWanted(synthConfigured, !m.synthOff.empty(), workWidth, workHeight)
    };
    want.hdrProfile = hdrProfile;
    want.rawFormat = hdrProfile != 0 ? rawFormat : 0;
    for (;;)
    {
        const auto step = VkPresentHost::DecideBuild(m.failed, m.JobState(), m.built, m.key, want);

        if (step == VkPresentHost::BuildStep::Use)
            break;
        if (step == VkPresentHost::BuildStep::Off)
            return { NrSkip::Unavailable, m.failure };
        if (step == VkPresentHost::BuildStep::Adopt)
        {
            const bool retry = m.Adopt();
            // An adoption can latch the estimator off for the device: the product just adopted, built without it, is
            // then the one this frame wants, never a second build that asks for it again.
            want.synth = VkPresentHost::SynthWanted(synthConfigured, !m.synthOff.empty(), workWidth, workHeight);
            m.FreeRetired();
            if (retry)
                return { NrSkip::Building, "the model's build is asked for again at the next frame" };
            continue;
        }
        if (step == VkPresentHost::BuildStep::Request)
            m.Request(want);

        return { NrSkip::Building, "the model is being built for " + std::to_string(want.width) + "x" +
                                       std::to_string(want.height) + " off the present path" };
    }

    if (m.pending.size() >= VkPresentHost::kNrInFlightMax)
        return { NrSkip::Busy, "the model already has " + std::to_string(m.pending.size()) + " frames in flight" };

    // A frame takes at most three slots (encode, downsample, resolve): it may not reach one of the oldest frame's.
    if (!m.firstDispatch.empty())
    {
        uint64_t oldest = m.firstDispatch.front().second;
        for (const auto& [ticket, first] : m.firstDispatch)
            oldest = std::min(oldest, first);
        if (m.dispatches + 3 - oldest > kPresentPassSlots)
            return { NrSkip::Busy, "the pass's descriptor ring would reach a frame still in flight" };
    }

    m.FreeRetired();
    return {};
}

namespace
{
void HdrBarrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to)
{
    VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    barrier.image = image;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &barrier);
}
void HdrCopy(VkCommandBuffer cmd, VkImage from, VkImage to, uint32_t width, uint32_t height)
{
    VkImageCopy region {};
    region.srcSubresource = region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.extent = { width, height, 1 };
    vkCmdCopyImage(cmd, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                   &region);
}
} // namespace

bool VkPresentModel::Record(const VkPresentNrFrame& input)
{
    VkPresentNrFrame frame = input;
    Impl& m = *_impl;
    auto& cfg = *Config::Instance();
    VkCommandBuffer cmd = frame.cmd;

    if (!NVNGXProxy::VulkanCoreMatches(m.coreToken) || m.failed || !m.built || m.Building() || m.feature == nullptr ||
        m.pass == nullptr || cmd == VK_NULL_HANDLE || (frame.hdrProfile == 0 && frame.view == VK_NULL_HANDLE) ||
        frame.width != m.width || frame.height != m.height || frame.hdrProfile != m.key.hdrProfile)
        return false;

    // The host begins/resets its own buffers explicitly. Reserve before its first NR command or image mutation.
    auto composition = m.pass->Reserve(cmd, 3);
    if (!composition)
    {
        m.reset = true;
        return false;
    }

    const bool reduced = m.workWidth != m.width || m.workHeight != m.height;
    m.recordFirst = m.dispatches;

    // Every image the pass rewrites starts the frame discarded, so no layout is carried over from a recording that may
    // have been thrown away. Earlier frames' use of them is ordered before by Transition's ALL_COMMANDS dependency.
    for (OwnedImage* image : { &m.output, &m.proxy, &m.keep, &m.proxySmall })
        image->layout = VK_IMAGE_LAYOUT_UNDEFINED;

    // The pass's GPU time: a pair of timestamps, read once this frame's fence is seen signalled, never waited on.
    uint32_t pair = UINT32_MAX;
    if (m.queryPool != VK_NULL_HANDLE)
    {
        for (uint32_t i = 0; i < kPresentQueryPairs && pair == UINT32_MAX; ++i)
        {
            if (m.queryTicket[i] == 0)
                pair = i;
        }

        if (pair != UINT32_MAX)
        {
            m.queryTicket[pair] = frame.ticket;
            vkCmdResetQueryPool(cmd, m.queryPool, pair * 2, 2);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, m.queryPool, pair * 2);
        }
    }

    const auto fail = [&m](std::string why)
    {
        if (!m.FaultLatched())
            m.Latch(NrSkip::RecordFailed, std::move(why));
        return false;
    };

    if (frame.hdrProfile != 0)
    {
        HdrBarrier(cmd, input.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        HdrBarrier(cmd, m.hdrOriginal.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        HdrCopy(cmd, input.image, m.hdrOriginal.image, m.width, m.height);
        HdrBarrier(cmd, m.hdrOriginal.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
        HdrBarrier(cmd, m.hdrLinear.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        m.hdr.Record(cmd, m.width, m.height, PresentHdr::kModeDecode);
        HdrBarrier(cmd, m.hdrLinear.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        frame.image = m.hdrLinear.image;
        frame.view = m.hdrLinear.view;
    }

    // SDR is display-referred: the encode is the identity (gPassthrough), including every place it is reproduced.
    // Decoded HDR is linear light and uses the reversible transfer at 203-nit white times the slider. No game
    // exposure exists on this route.
    DlssNrConstants encode {};
    encode.Mode = DlssNrMode_Encode;
    encode.Width = m.width;
    encode.Height = m.height;
    encode.WhitePoint = cfg.DlssNrWhitePointScale.value_or_default();
    encode.Passthrough = frame.hdrProfile != 0 ? 0u : 1u;
    if (frame.hdrProfile != 0)
    {
        const float scale = std::isfinite(encode.WhitePoint) && encode.WhitePoint > 0.0f ? encode.WhitePoint : 1.0f;
        encode.WhitePoint = PresentHdr::kSdrWhiteScRgb * scale;
    }
    encode.ReversibleMode = cfg.DlssNrReversibleMode.value_or_default();
    encode.ApplyModel = cfg.DlssNrApplyModel.value_or_default() ? 1u : 0u;
    encode.TransferStrength = cfg.DlssNrTransferStrength.value_or_default();
    encode.ColourStrength = cfg.DlssNrColourStrength.value_or_default();
    encode.MaxRatio = cfg.DlssNrMaxRatio.value_or_default();
    SetVulkanTransfer(encode, cfg);
    encode.DebugScale = cfg.DlssNrWhitePointScale.value_or_default();
    encode.GuideWidth = m.workWidth;
    encode.GuideHeight = m.workHeight;
    encode.HighlightRecovery = frame.hdrProfile != 0 ? cfg.DlssNrHighlightRecovery.value_or_default() : 0u;
    encode.ResidualLimit = DlssNr::ResidualLimitStops(cfg.DlssNrResidualLimit.value_or_default());
    encode.MinRatio = DlssNr::MinimumRatio(cfg.DlssNrMinRatio.value_or_default());

    TransitionBatch(cmd, cfg.DlssNrLeanBarriers.value_or_default(),
                    { { &m.proxy, VK_IMAGE_LAYOUT_GENERAL }, { &m.keep, VK_IMAGE_LAYOUT_GENERAL } });

    ++m.dispatches;
    if (!m.pass->Dispatch(cmd, *composition, encode, m.width, m.height, frame.view, VK_NULL_HANDLE, VK_NULL_HANDLE,
                          VK_NULL_HANDLE, m.proxy.view, m.keep.view, VK_IMAGE_LAYOUT_GENERAL))
        return fail("the encode dispatch failed");

    OwnedImage* modelInput = &m.proxy;

    if (reduced)
    {
        DlssNrConstants down = encode;
        down.Mode = DlssNrMode_Downsample;
        down.Width = m.workWidth;
        down.Height = m.workHeight;

        TransitionBatch(
            cmd, cfg.DlssNrLeanBarriers.value_or_default(),
            { { &m.proxy, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL }, { &m.proxySmall, VK_IMAGE_LAYOUT_GENERAL } });

        ++m.dispatches;
        if (!m.pass->Dispatch(cmd, *composition, down, m.workWidth, m.workHeight, m.proxy.view, VK_NULL_HANDLE,
                              VK_NULL_HANDLE, VK_NULL_HANDLE, m.proxySmall.view, VK_NULL_HANDLE,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
            return fail("the downsample dispatch failed");

        modelInput = &m.proxySmall;
    }

    // Synthesized motion (stage 5): the estimator reads the model's own input -- the encode's proxy, the frame itself
    // on SDR (passthrough), the reversible-transfer proxy on HDR, downsampled below native -- at the working size in
    // pixels, the model's own grid, as the D3D12 route's guide resample makes it. Its own dispatches and push
    // descriptors, not the pass's ring. Once it has a real field, that replaces the zero motion guide; a recording that
    // does not happen (nothing invalid ever reaches it) leaves the model on zero motion.
    bool fieldReady = false;
    bool sceneCut = false;
    m.synthRecorded = false;
    if (m.key.synth && m.synthImages.Valid() && m.synthPipelines.Valid())
    {
        const uint64_t now = OwnerNowMs();
        const bool synthReset = VkPresentHost::SynthReset(m.lastSynthMs, now);
        m.lastSynthMs = now;
        if (m.estimator.Record(cmd, m.synthPipelines, m.synthImages, modelInput->view, VK_IMAGE_LAYOUT_GENERAL,
                               synthReset, frame.ticket))
        {
            m.synthRecorded = true;
            fieldReady = m.estimator.Ready();
            sceneCut = m.estimator.SceneCut();
        }
    }

    Transition(cmd, m.output, VK_IMAGE_LAYOUT_GENERAL);

    // Zero depth (constant, read inverted, so zero is the far plane) at the working size from the origin. Motion: the
    // synthesized field when the estimator has one this frame, otherwise the zero guide; both at the working size, at
    // unit scale (the field is in working pixels; the zero guide has nothing to scale).
    const auto guide = VkPresentHost::ChooseMotionGuide(fieldReady, m.workWidth, m.workHeight);
    const bool reset = VkPresentHost::NrResetWithMotion(m.reset, frame.cut, sceneCut,
                                                        cfg.DlssNrZeroGuideReset.value_or_default(), guide.field);
    NVSDK_NGX_Resource_VK* motionGuide = guide.field ? &m.fieldNgx : &m.motion.ngx;
    const int evaluated =
        g_fwd.evaluate((void*) cmd, m.feature, m.params, &modelInput->ngx, &m.depth.ngx, motionGuide, &m.output.ngx,
                       m.workWidth, m.workHeight, m.workWidth, m.workHeight, guide.width, guide.height, 0, 0, 0, 0, 1,
                       reset ? 1 : 0, cfg.DlssNrIntensity.value_or_default(), (int) cfg.DlssNrStyle.value_or_default(),
                       cfg.DlssNrLocalStructure.value_or_default(), cfg.DlssNrLocalTone.value_or_default(),
                       cfg.DlssNrSkinStructure.value_or_default(), cfg.DlssNrAutoMask.value_or_default() ? 1 : 0,
                       guide.scaleX, guide.scaleY);

    if (evaluated != 1)
        return fail("the model refused to evaluate (returned " + std::to_string(evaluated) + ")");

    _lastReset = reset;
    _lastSynthesized = guide.field;
    m.reset = false;

    if (guide.field && !m.saidField)
    {
        m.saidField = true;
        char scale[64];
        std::snprintf(scale, sizeof(scale), "%.3f x %.3f", guide.scaleX, guide.scaleY);
        m.Say("synthesized motion: the first field handed to the model at " + std::to_string(guide.width) + "x" +
              std::to_string(guide.height) + ", its working size (motion vector scale " + scale + ", frame " +
              std::to_string(m.width) + "x" + std::to_string(m.height) + ")");
    }

    // Resolve: the proxy, the model's answer and the untouched frame back into the working colour.
    DlssNrConstants resolve = encode;
    resolve.Mode = DlssNrMode_Resolve;

    TransitionBatch(cmd, cfg.DlssNrLeanBarriers.value_or_default(),
                    { { modelInput, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                      { &m.output, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
                      { &m.keep, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL } });

    ++m.dispatches;
    if (!m.pass->Dispatch(cmd, *composition, resolve, m.width, m.height, modelInput->view, m.output.view, m.keep.view,
                          VK_NULL_HANDLE, frame.view, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
        return fail("the resolve dispatch failed");

    if (frame.hdrProfile != 0)
    {
        HdrBarrier(cmd, m.hdrLinear.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
        HdrBarrier(cmd, m.hdrEncoded.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
        m.hdr.Record(cmd, m.width, m.height, PresentHdr::kModeEncode);
        HdrBarrier(cmd, m.hdrEncoded.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        HdrBarrier(cmd, input.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        if (m.hdrEncoded.format != m.hdrOriginal.format)
        {
            VkImageBlit region {};
            region.srcSubresource = region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.srcOffsets[1] =
                region.dstOffsets[1] = { static_cast<int32_t>(m.width), static_cast<int32_t>(m.height), 1 };
            vkCmdBlitImage(cmd, m.hdrEncoded.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, input.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_NEAREST);
        }
        else
            HdrCopy(cmd, m.hdrEncoded.image, input.image, m.width, m.height);
    }

    if (pair != UINT32_MAX)
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m.queryPool, pair * 2 + 1);

    return true;
}

void VkPresentModel::Submitted(uint64_t ticket)
{
    Impl& m = *_impl;

    if (m.key.hdrProfile != 0)
        NotePresentHdr(m.key.hdrProfile == 1 ? PresentColour::Hdr10 : PresentColour::ScRgb, nullptr, true,
                       PresentHdr::kSdrWhiteNits, false);
    if (m.key.hdrProfile != 0 && !m.saidHdr)
    {
        m.saidHdr = true;
        m.Say(std::string("HDR conversion on, ") +
              (m.key.hdrProfile == 1 ? "HDR10 (PQ, Rec.2020)" : "scRGB (FP16, linear)") + " at " +
              std::to_string(m.width) + "x" + std::to_string(m.height) +
              ": linear Rec.709 FP16, SDR white 203.0 nits (203-nit fallback) x Paper white; original codes bound for "
              "reconstruction");
    }

    m.pending.push_back(ticket);
    m.firstDispatch.emplace_back(ticket, m.recordFirst);

    // The estimator's history advances with the frame that reached the GPU.
    if (m.synthRecorded)
        m.estimator.ConfirmExecuted();
    m.synthRecorded = false;

    if (!m.saidRuns)
    {
        m.saidRuns = true;
        m.Say("the model runs at present on " + std::to_string(m.width) + "x" + std::to_string(m.height) +
              " (working " + std::to_string(m.workWidth) + "x" + std::to_string(m.workHeight) + "), on zero guides" +
              (m.key.synth ? " until the synthesized motion's first field" : ""));
    }

    SessionGuardEvaluated();
}

void VkPresentModel::Discarded(uint64_t ticket)
{
    Impl& m = *_impl;

    for (uint64_t& owner : m.queryTicket)
    {
        if (owner == ticket)
            owner = 0;
    }

    // Nothing of the model's is built in a recording any more (the builder makes it all, its GPU work seen complete):
    // a discarded frame only starts the history over -- the estimator's stays where it was, its recording dropped.
    if (m.synthRecorded)
        m.estimator.AbandonRecording();
    m.synthRecorded = false;
    m.reset = true;
}

std::optional<double> VkPresentModel::Completed(uint64_t ticket)
{
    Impl& m = *_impl;

    const auto found = std::find(m.pending.begin(), m.pending.end(), ticket);
    if (found == m.pending.end())
        return std::nullopt;

    m.pending.erase(found);
    std::erase_if(m.firstDispatch, [ticket](const auto& entry) { return entry.first == ticket; });

    // The frame's scene-change bit, now that its copy has landed (none when the images were retired since).
    m.estimator.Completed(ticket, m.synthImages);

    std::optional<double> ms;
    for (uint32_t i = 0; i < kPresentQueryPairs; ++i)
    {
        if (m.queryTicket[i] != ticket)
            continue;

        uint64_t ticks[2] = {};
        // Without WAIT: the frame's fence was seen signalled, so the pair is written.
        if (m.queryPool != VK_NULL_HANDLE &&
            vkGetQueryPoolResults(m.dev.device, m.queryPool, i * 2, 2, sizeof(ticks), ticks, sizeof(uint64_t),
                                  VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
        {
            const uint64_t begin = ticks[0] & m.tickMask;
            const uint64_t end = ticks[1] & m.tickMask;
            if (end > begin)
            {
                const double value = (double) (end - begin) * m.tickNs / 1e6;
                if (value > 0.0 && value < 1000.0)
                    ms = value;
            }
        }

        m.queryTicket[i] = 0;
    }

    for (RetiredSet& set : m.retired)
        std::erase(set.waitFor, ticket);
    m.FreeRetired();

    return ms;
}

void VkPresentModel::Release()
{
    Impl& m = *_impl;

    // Only with nothing in flight -- frames or a running build -- and the device not lost: the caller saw every frame
    // complete. A job still queued is called off (the builder skips it, touching nothing); one over and not yet adopted
    // is adopted first, so its product is freed with the rest.
    m.CancelQueued();
    if (!m.pending.empty() || m.JobState() == BuildState::Running || m.Lost())
    {
        Abandon();
        return;
    }

    if (m.JobState() == BuildState::Queued)
        m.job.reset(); // called off above: the builder holds its own reference, and skips it
    else if (m.job)
        (void) m.Adopt();

    if (m.Lost())
    {
        Abandon();
        return;
    }

    for (RetiredSet& set : m.retired)
        set.waitFor.clear();
    m.FreeRetired();

    if (m.feature != nullptr && g_fwd.release != nullptr && NVNGXProxy::VulkanCoreMatches(m.coreToken))
        g_fwd.release(m.feature);
    m.feature = nullptr;

    if (m.params != nullptr)
    {
        if (const auto destroy = NVNGXProxy::VULKAN_DestroyParameters();
            destroy && NVNGXProxy::VulkanCoreMatches(m.coreToken))
            destroy(m.params);
        m.params = nullptr;
    }

    m.hdr.Destroy(m.dev.device);
    for (OwnedImage* image : m.Images())
        DestroyImageOn(m.dev.device, *image);

    SynthMotion::DestroyVkImages(m.dev.device, m.synthImages);
    SynthMotion::DestroyVkPipelines(m.synthPipelines);
    m.fieldNgx = NVSDK_NGX_Resource_VK {};
    m.estimator.Restart();
    m.synthRecorded = false;

    m.pass.reset();

    if (m.queryPool != VK_NULL_HANDLE)
    {
        vkDestroyQueryPool(m.dev.device, m.queryPool, nullptr);
        m.queryPool = VK_NULL_HANDLE;
    }

    // NGX and the driver's core stay up on the device: they are the device's, not this model's, and go with it
    // (ShutdownPresentNgx, at vkDestroyDevice). A model made again on this device finds them up.
    m.coreReady = false;

    if (m.ngxInitialised)
        SessionGuardOff();

    // A latched failure stays: a model that could not run here keeps saying why, without holding anything.
    m.ngxInitialised = false;
    m.deviceReady = false;
    m.built = false;
    m.width = m.height = m.workWidth = m.workHeight = 0;
    m.reset = true;
    m.dispatches = 0;
    m.recordFirst = 0;
    m.firstDispatch.clear();
}

void VkPresentModel::Abandon()
{
    Impl& m = *_impl;
    m.deviceLost = m.Lost(); // retain a terminal worker result before dropping the job

    // A job under way is orphaned: the builder drops what it makes without calling anything once it returns.
    if (m.job)
    {
        m.job->orphaned.store(true, std::memory_order_release);
        m.job.reset();
    }

    // The pass's destructor would call vkDestroy* on a device that may be gone: leaked instead, as ShutdownVk(false)
    // leaks the after-upscale route's.
    m.hdr = {};
    (void) m.pass.release();

    m.feature = nullptr;
    m.params = nullptr;
    m.queryPool = VK_NULL_HANDLE;
    m.retired.clear();
    m.pending.clear();
    for (OwnedImage* image : m.Images())
        *image = OwnedImage {};
    m.synthImages = SynthMotion::VkImages {};
    m.synthPipelines = SynthMotion::VkPipelines {};
    m.fieldNgx = NVSDK_NGX_Resource_VK {};
    m.estimator.Restart();
    m.synthRecorded = false;
    m.width = m.height = m.workWidth = m.workHeight = 0;
    m.ngxInitialised = false;
    m.deviceReady = false;
    m.built = false;

    m.coreReady = false;
    m.firstDispatch.clear();
}

void ShutdownPresentNgx(VkDevice device, bool forgetOnly, std::vector<std::string>& lines)
{
    // Called after the device's model build, if one was under way, is over (or orphaned): the builder writes these.
    std::lock_guard<std::mutex> ngx(g_presentNgxMutex);

    if (g_presentCore.device == reinterpret_cast<uintptr_t>(device))
    {
        const bool current = NVNGXProxy::VulkanCoreMatches(g_presentCore);
        ShutdownPresentCore(g_presentCore, forgetOnly);
        g_presentCore = {};
        if (!current)
            lines.push_back("DLSS-NR Vulkan present host: stale core ownership dropped; no shutdown called");
        else
            lines.push_back(forgetOnly
                                ? "DLSS-NR Vulkan present host: the driver's NGX core on the device is forgotten, "
                                  "not shut down (it is lost, or frames on it never completed)"
                                : "DLSS-NR Vulkan present host: the driver's NGX core shut down on the device before "
                                  "it goes");
    }

    // The forwarder answers only for the device it initialised (-1 otherwise), so this is asked for every device: one
    // the after-upscale route initialised NGX on goes the same way.
    if (g_fwd.module == nullptr)
        return;

    const bool ours = g_presentForwarderDevice == device;
    if (ours)
        g_presentForwarderDevice = VK_NULL_HANDLE;

    if (forgetOnly)
    {
        if (const auto forget = (int(__cdecl*)(void*)) GetProcAddress(g_fwd.module, "dlssnr_vk_forget"))
        {
            if (forget((void*) device) == 1)
                lines.push_back("DLSS-NR Vulkan present host: NGX on the device forgotten by the forwarder, not shut "
                                "down");
        }
        return;
    }

    if (g_fwd.shutdown != nullptr)
    {
        const int result = g_fwd.shutdown((void*) device);
        if (result != -1)
            lines.push_back("DLSS-NR Vulkan present host: NGX shut down on the device before it goes (returned " +
                            std::to_string(result) + ")");
    }
    else if (ours)
    {
        lines.push_back("DLSS-NR Vulkan present host: this forwarder cannot shut NGX down on a device (no "
                        "dlssnr_vk_shutdown); a later device with this handle value would not be initialised again");
    }
}

VkPresentAdmission ClaimModelForPresentHost(VkDevice device)
{
    // The D3D12 route's model in this process (a translated D3D12 title's own NR, a Vulkan title through the D3D12
    // bridge, or the D3D11 bridge's present host): the frame would be processed twice.
    if (DlssNr::IsRunning())
        return { NrSkip::D3d12, "the D3D12 route has the model running in this process; the Vulkan present host "
                                "stands down" };

    std::lock_guard<std::mutex> lock(g_ownerMutex);
    const auto verdict = g_owner.PresentHost(reinterpret_cast<uint64_t>(device), OwnerNowMs());

    if (!verdict.granted)
        return { verdict.reason == VkModelOwner::kOtherDevice ? NrSkip::OtherDevice : NrSkip::AfterUpscale,
                 verdict.reason };

    g_owner.Take(reinterpret_cast<uint64_t>(device));
    return {};
}

VkPresentAdmission PresentHostMustYield(VkDevice device)
{
    if (DlssNr::IsRunning())
        return { NrSkip::D3d12, "the D3D12 route has the model running in this process; the Vulkan present host "
                                "stands down" };

    std::lock_guard<std::mutex> lock(g_ownerMutex);
    const uint64_t now = OwnerNowMs();
    if (g_owner.PresentHostMustYield(reinterpret_cast<uint64_t>(device), now))
        return { NrSkip::AfterUpscale, g_owner.YieldReason(now) };

    return {};
}

void ReleaseModelFromPresentHost(VkDevice device)
{
    std::lock_guard<std::mutex> lock(g_ownerMutex);
    g_owner.Release(VkModelOwner::Who::PresentHost, reinterpret_cast<uint64_t>(device));
}

} // namespace DlssNr
