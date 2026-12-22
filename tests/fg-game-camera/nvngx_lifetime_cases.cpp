#include <cassert>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <memory>
#include <string_view>
#include <unordered_set>

using NVSDK_NGX_Result = unsigned;
constexpr unsigned NVSDK_NGX_Result_Success = 1, NVSDK_NGX_Result_Fail = 2;
constexpr unsigned NVSDK_NGX_Result_FAIL_InvalidParameter = 3, NVSDK_NGX_Result_FAIL_FeatureNotFound = 4;
constexpr unsigned NVNGX_PROVIDER_ID_OFFSET = 100;
struct NVSDK_NGX_Handle
{
    unsigned Id;
};
struct ID3D12GraphicsCommandList
{
};
struct NVSDK_NGX_Parameter
{
    template <typename T> NVSDK_NGX_Result Get(const char*, T*) { return NVSDK_NGX_Result_Fail; }
};
enum class API
{
    DX12,
    Vulkan
};
struct NVNGX_Parameters : NVSDK_NGX_Parameter
{
    NVNGX_Parameters(API, bool) {}
    void CopyTo(NVNGX_Parameters*) {}
    template <typename T> void Set(const char*, T) {}
};
namespace NGX_AllocTypes
{
constexpr uint32_t Unknown = 0, InternDynamic = 1, InternPersistent = 2;
constexpr std::string_view AllocKey = "alloc";
} // namespace NGX_AllocTypes
static const char* CreateUintKeys[] = { "unused" };
using NVSDK_NGX_Feature = int;
constexpr NVSDK_NGX_Feature NVSDK_NGX_Feature_FrameGeneration = 0;
using VkDevice = void*;
using VkCommandBuffer = void*;
#define VK_NULL_HANDLE nullptr
#define VK_IMAGE_LAYOUT_UNDEFINED 0
using BOOLEAN = unsigned char;
constexpr BOOLEAN FALSE = 0;
#define NTAPI
struct State
{
    bool isShuttingDown = false;
    static State& Instance()
    {
        static State s;
        return s;
    }
};
struct KernelBaseProxy
{
    using HMODULE = void*;
    static auto GetModuleHandleW_() { return +[](const wchar_t*) -> HMODULE { return nullptr; }; }
    static auto GetProcAddress_() { return +[](HMODULE, const char*) -> void* { return nullptr; }; }
};
static int held = 0, living = 0;
struct InspectMutex
{
    bool locked = false;
    InspectMutex() { ++living; }
    void lock()
    {
        assert(!locked);
        locked = true;
        ++held;
    }
    void unlock()
    {
        assert(locked);
        locked = false;
        --held;
    }
    ~InspectMutex()
    {
        assert(!locked && "mutex destroyed while locked");
        --living;
    }
};
struct Provider
{
    unsigned createResult = 1, releaseResult = 1, releases = 0;
    NVSDK_NGX_Handle native { 42 };
    unsigned D3D12_CreateFeature(ID3D12GraphicsCommandList*, int, NVSDK_NGX_Parameter*, NVSDK_NGX_Handle** out)
    {
        *out = &native;
        return createResult;
    }
    unsigned VULKAN_CreateFeature(VkCommandBuffer, int, NVSDK_NGX_Parameter*, NVSDK_NGX_Handle** out)
    {
        *out = &native;
        return createResult;
    }
    unsigned VULKAN_CreateFeature1(VkDevice, VkCommandBuffer, int, NVSDK_NGX_Parameter*, NVSDK_NGX_Handle** out)
    {
        *out = &native;
        return createResult;
    }
    unsigned D3D12_ReleaseFeature(NVSDK_NGX_Handle* in)
    {
        assert(in == &native && held == 1);
        ++releases;
        return releaseResult;
    }
    unsigned VULKAN_ReleaseFeature(NVSDK_NGX_Handle* in)
    {
        assert(in == &native && held == 1);
        ++releases;
        return releaseResult;
    }
    int vkInputLayout() { return 0; }
};
Provider provider;
Provider* activeProvider = &provider;
struct ProxyHandle;
struct ProviderEntry
{
    Provider* provider = activeProvider;
};
static ProviderEntry activeEntry;
static ProviderEntry* ActiveEntry() { return activeProvider == nullptr ? nullptr : &activeEntry; }
static ProviderEntry* UpdateActive(API) { return ActiveEntry(); }
static std::mutex switchMutex, handlesMutex;
static std::unordered_set<ProxyHandle*> liveHandles;
static std::atomic_int managedState = 0;
static std::atomic_uint32_t generation = 0, lastIdCreated = 0;
static bool IsLive(ProxyHandle* handle) { return liveHandles.contains(handle); }
struct InitArgs
{
    VkDevice device = VK_NULL_HANDLE;
};
static std::shared_ptr<const InitArgs> GetInitArgs(API) { return nullptr; }
struct NvngxReprojection_Dx12
{
    static void FeatureReleased() {}
};
struct FGOverlapCore_Dx12
{
    static void FeatureReleased(const void*) {}
};
// @handle@
class Nvngx_FG
{
  public:
    static Provider* getProvider() { return activeProvider; }
    // @declarations@
};
// @implementations@
int main(int argc, char** argv)
{
    assert(argc == 2);
    const int mode = std::atoi(argv[1]);
    NVSDK_NGX_Handle* handle = reinterpret_cast<NVSDK_NGX_Handle*>(0x1);
    auto create = [&]()
    {
        if (mode == 0 || mode == 3)
            return Nvngx_FG::D3D12_CreateFeature(nullptr, 0, nullptr, &handle);
        if (mode == 1 || mode == 4)
            return Nvngx_FG::VULKAN_CreateFeature(nullptr, 0, nullptr, &handle);
        return Nvngx_FG::VULKAN_CreateFeature1(nullptr, nullptr, 0, nullptr, &handle);
    };
    auto release = [&]()
    { return mode == 3 ? Nvngx_FG::D3D12_ReleaseFeature(handle) : Nvngx_FG::VULKAN_ReleaseFeature(handle); };
    if (mode == 5)
    {
        activeProvider = nullptr;
        assert(Nvngx_FG::D3D12_CreateFeature(nullptr, 0, nullptr, &handle) == NVSDK_NGX_Result_Fail);
        assert(handle == nullptr && living == 0);
        handle = reinterpret_cast<NVSDK_NGX_Handle*>(0x1);
        assert(Nvngx_FG::VULKAN_CreateFeature(nullptr, 0, nullptr, &handle) == NVSDK_NGX_Result_Fail);
        assert(handle == nullptr && living == 0);
        handle = reinterpret_cast<NVSDK_NGX_Handle*>(0x1);
        assert(Nvngx_FG::VULKAN_CreateFeature1(nullptr, nullptr, 0, nullptr, &handle) == NVSDK_NGX_Result_Fail);
        assert(handle == nullptr && living == 0);
        return 0;
    }
    if (mode == 6)
    {
        assert(Nvngx_FG::D3D12_CreateFeature(nullptr, 0, nullptr, nullptr) == NVSDK_NGX_Result_FAIL_InvalidParameter);
        assert(Nvngx_FG::VULKAN_CreateFeature(nullptr, 0, nullptr, nullptr) == NVSDK_NGX_Result_FAIL_InvalidParameter);
        assert(Nvngx_FG::VULKAN_CreateFeature1(nullptr, nullptr, 0, nullptr, nullptr) ==
               NVSDK_NGX_Result_FAIL_InvalidParameter);
        assert(living == 0);
        return 0;
    }
    if (mode < 3)
    {
        provider.createResult = NVSDK_NGX_Result_Fail;
        assert(create() == NVSDK_NGX_Result_Fail);
        assert(handle == nullptr && "failed creation must not publish a proxy handle");
        assert(living == 0 && held == 0);
    }
    else
    {
        assert(create() == NVSDK_NGX_Result_Success && handle != nullptr);
        provider.releaseResult = NVSDK_NGX_Result_Fail;
        assert(release() == NVSDK_NGX_Result_Fail);
        assert(provider.releases == 1 && living == 1 && held == 0);
        provider.releaseResult = NVSDK_NGX_Result_Success;
        assert(release() == NVSDK_NGX_Result_Success);
        assert(provider.releases == 2 && living == 0 && held == 0);
    }
    std::puts("PASS");
}
