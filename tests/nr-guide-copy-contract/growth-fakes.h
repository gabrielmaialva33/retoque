using namespace DlssNr;
using PresentGuideClone = FakeSlotClone;
PresentGuideClone g_presentGuideClones[PresentGuides::kMaxRingSize] {};
struct
{
    PresentGuideIdentity::Producer producer;
    PresentGuideIdentity::Tracker tracker;
    PresentGuideIdentity::StatusWindow status;
} g_guideIdentity;
struct Parked
{
    ID3D12Resource* resource;
    uint64_t cloneBytes;
    bool unknownCloneBytes;
};
std::vector<Parked> g_nrRetired;
struct DXGI_QUERY_VIDEO_MEMORY_INFO
{
    uint64_t Budget = 0, CurrentUsage = 0;
};
constexpr int DXGI_MEMORY_SEGMENT_GROUP_LOCAL = 0;
unsigned opens = 0, queries = 0;
bool known = true;
DXGI_QUERY_VIDEO_MEMORY_INFO sample { 512ull << 20, 0 };
struct IDXGIAdapter3
{
    HRESULT QueryVideoMemoryInfo(int, int, DXGI_QUERY_VIDEO_MEMORY_INFO* out)
    {
        ++queries;
        *out = sample;
        return known ? S_OK : E_FAIL;
    }
};
IDXGIAdapter3* OpenVideoMemoryAdapter(ID3D12Device*)
{
    ++opens;
    return new IDXGIAdapter3;
}
namespace GrowthCases
{
int64_t clockMs = 1;
int64_t NowMs() { return clockMs; }
struct Config
{
    struct
    {
        bool enabled = false;
        bool value_or_default() const { return enabled; }
    } DlssNrPresentGuideGrowth;
    static Config* Instance()
    {
        static Config cfg;
        return &cfg;
    }
};
void StampPresentGuide(size_t slot, PresentGuideIdentity::Stamp stamp, const DlssNrFrameInfo&, unsigned, unsigned)
{
    g_guideIdentity.tracker.StampCapture(slot, stamp, clockMs);
}
} // namespace GrowthCases
