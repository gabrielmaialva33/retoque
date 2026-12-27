// The effect reading on a real D3D12 device: the production pass (DlssNr_Pulse_Dx12) and its committed bytecode over
// known pictures, its readback against the same sums made on the CPU. No NGX, no game. See README.md.
#include "pch.h"

#include <DirectXPackedVector.h>
#include <shaders/dlssnr/DlssNr_Pulse_Dx12.h>

#include <functional>
#include <random>

using Microsoft::WRL::ComPtr;
using namespace DirectX::PackedVector;
namespace Effect = DlssNr::Effect;

namespace
{
[[noreturn]] void Fail(const char* text)
{
    std::printf("FAIL: %s\n", text);
    std::fflush(stdout);
    ExitProcess(1); // Never unwind resources whose GPU completion is unknown.
}
void Require(bool test, const char* text)
{
    if (!test)
        Fail(text);
}
void Hr(HRESULT hr, const char* text) { Require(SUCCEEDED(hr), text); }

// Neither side a multiple of the grid, so the tiles are uneven.
constexpr UINT W = 1003, H = 565;
constexpr UINT kGrid = DlssNr::Pulse::kGrid;

struct Rgb
{
    float c[3];
};
using Picture = std::vector<Rgb>;

double Luma(const double (&c)[3]) { return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]; }

// What a half holds is what the shader reads.
float AsHalf(float v) { return XMConvertHalfToFloat(XMConvertFloatToHalf(v)); }

// The grid as the shader's comment describes it: every second pixel each way from the tile's corner.
std::vector<float> Reference(const Picture& output, const Picture& input)
{
    std::vector<float> grid(DlssNr::Pulse::kGridFloats);
    for (UINT ty = 0; ty < kGrid; ++ty)
        for (UINT tx = 0; tx < kGrid; ++tx)
        {
            double sum[4] = {};
            for (UINT y = ty * H / kGrid; y < (ty + 1) * H / kGrid; y += 2)
                for (UINT x = tx * W / kGrid; x < (tx + 1) * W / kGrid; x += 2)
                {
                    double out[3], in[3], moved[3];
                    for (int i = 0; i < 3; ++i)
                    {
                        out[i] = std::max(AsHalf(output[y * W + x].c[i]), 0.0f);
                        in[i] = std::max(AsHalf(input[y * W + x].c[i]), 0.0f);
                        moved[i] = std::fabs(out[i] - in[i]);
                    }
                    sum[0] += Luma(out);
                    sum[1] += Luma(in);
                    sum[2] += 1.0;
                    sum[3] += Luma(moved);
                }
            for (int i = 0; i < 4; ++i)
                grid[(ty * kGrid + tx) * 4 + i] = static_cast<float>(sum[i]);
        }
    return grid;
}

struct Gpu
{
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    UINT64 serial = 0;

    Gpu()
    {
        Hr(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device)), "device");
        D3D12_COMMAND_QUEUE_DESC q {};
        Hr(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)), "queue");
        Hr(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "allocator");
        Hr(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)),
           "list");
        Hr(list->Close(), "initial close");
        Hr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "fence");
        Require(event != nullptr, "event");
    }
    ~Gpu() { CloseHandle(event); }

    ComPtr<ID3D12Resource> Resource(const D3D12_RESOURCE_DESC& desc, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state)
    {
        ComPtr<ID3D12Resource> value;
        const auto props = CD3DX12_HEAP_PROPERTIES(heap);
        Hr(device->CreateCommittedResource(&props, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&value)),
           "resource");
        return value;
    }

    // A readable FP16 texture holding the picture; `keep` holds the upload until the submit completes.
    ComPtr<ID3D12Resource> Texture(const Picture& picture, std::vector<ComPtr<ID3D12Resource>>& keep)
    {
        const auto desc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R16G16B16A16_FLOAT, W, H, 1, 1);
        auto texture = Resource(desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp {};
        UINT64 size = 0;
        device->GetCopyableFootprints(&desc, 0, 1, 0, &fp, nullptr, nullptr, &size);
        auto upload =
            Resource(CD3DX12_RESOURCE_DESC::Buffer(size), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
        uint8_t* mapped = nullptr;
        const D3D12_RANGE noRead { 0, 0 };
        Hr(upload->Map(0, &noRead, reinterpret_cast<void**>(&mapped)), "upload map");
        for (UINT y = 0; y < H; ++y)
        {
            auto* row = reinterpret_cast<HALF*>(mapped + fp.Offset + y * fp.Footprint.RowPitch);
            for (UINT x = 0; x < W; ++x)
            {
                for (int i = 0; i < 3; ++i)
                    row[x * 4 + i] = XMConvertFloatToHalf(picture[y * W + x].c[i]);
                row[x * 4 + 3] = XMConvertFloatToHalf(1.0f);
            }
        }
        upload->Unmap(0, nullptr);
        const auto from = CD3DX12_TEXTURE_COPY_LOCATION(upload.Get(), fp);
        const auto to = CD3DX12_TEXTURE_COPY_LOCATION(texture.Get(), 0);
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        const auto readable = CD3DX12_RESOURCE_BARRIER::Transition(texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                                                   D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        list->ResourceBarrier(1, &readable);
        keep.push_back(upload);
        keep.push_back(texture);
        return texture;
    }

    void Begin()
    {
        Hr(allocator->Reset(), "allocator reset");
        Hr(list->Reset(allocator.Get(), nullptr), "list reset");
    }
    void Submit()
    {
        Hr(list->Close(), "close");
        ID3D12CommandList* lists[] = { list.Get() };
        queue->ExecuteCommandLists(1, lists);
        Hr(queue->Signal(fence.Get(), ++serial), "signal");
        Hr(fence->SetEventOnCompletion(serial, event), "completion event");
        Require(WaitForSingleObject(event, 10000) == WAIT_OBJECT_0, "GPU timeout");
        Hr(device->GetDeviceRemovedReason(), "device removed");
    }
};

bool Close(double a, double b) { return std::fabs(a - b) <= 1e-4 * std::max(std::fabs(b), 1e-3); }

void Case(Gpu& gpu, DlssNr_Pulse_Dx12& pass, uint32_t slot, const char* name, const Picture& input,
          const std::function<Rgb(UINT, UINT, Rgb)>& edit, Effect::Verdict expected)
{
    Picture output(input.size());
    for (UINT y = 0; y < H; ++y)
        for (UINT x = 0; x < W; ++x)
            output[y * W + x] = edit(x, y, input[y * W + x]);

    std::vector<ComPtr<ID3D12Resource>> keep;
    gpu.Begin();
    const auto out = gpu.Texture(output, keep);
    const auto in = gpu.Texture(input, keep);
    Require(pass.Record(gpu.list.Get(), out.Get(), in.Get(), W, H, slot), "record");
    gpu.Submit();

    const auto grid = Reference(output, input);
    const auto want = Effect::Measure(grid.data(), true);
    const auto got = pass.EffectSample(slot, true);
    std::printf("%s: GPU %.5f / %.5f, CPU %.5f / %.5f\n", name, got.frame, got.regions, want.frame, want.regions);
    Require(got.Valid() && want.Valid(), "a reading");
    Require(Close(got.frame, want.frame) && Close(got.regions, want.regions), "the GPU's sums are the CPU's");

    // The metric's channels are where they were.
    Require(Close(pass.Light(slot), DlssNr::Pulse::EditLight(grid.data())), "the edit's light");
    Require(Close(pass.InputLuma(slot), DlssNr::Pulse::MeanInputLuma(grid.data())), "the input's light");

    Effect::Meter meter;
    for (unsigned i = 0; i < Effect::kEnough; ++i)
        meter.Add(got);
    Require(meter.Latest().verdict == expected, "the verdict");
}
} // namespace

int main()
{
    Gpu gpu;
    DlssNr_Pulse_Dx12 pass("effect", gpu.device.Get());
    Require(DlssNr_Pulse_Dx12::Available() && pass.IsInit(), "the production pass builds");

    std::mt19937 random(7);
    std::uniform_real_distribution<float> light(0.02f, 1.5f);
    Picture scene(W * H);
    for (auto& pixel : scene)
        pixel = { light(random), light(random), light(random) };

    const auto scaled = [](Rgb p, float by) { return Rgb { p.c[0] * by, p.c[1] * by, p.c[2] * by }; };
    using Effect::Verdict;
    Case(gpu, pass, 0, "untouched", scene, [](UINT, UINT, Rgb p) { return p; }, Verdict::Faint);
    Case(gpu, pass, 1, "a tenth brighter", scene, [&](UINT, UINT, Rgb p) { return scaled(p, 1.1f); }, Verdict::Visible);
    Case(gpu, pass, 2, "half a percent", scene, [&](UINT, UINT, Rgb p) { return scaled(p, 1.005f); }, Verdict::Faint);
    // Blocks of four, so the pixels read hold both signs and the light of a tile hardly moves.
    Case(
        gpu, pass, 3, "up and down by a tenth", scene,
        [&](UINT x, UINT y, Rgb p) { return scaled(p, ((x / 4 + y / 4) & 1) != 0 ? 1.1f : 0.9f); }, Verdict::Visible);
    Case(
        gpu, pass, 4, "one corner only", scene,
        [&](UINT x, UINT y, Rgb p) { return x < W / 5 && y < H / 5 ? scaled(p, 1.1f) : p; }, Verdict::Visible);
    // Red up, green down by the same luminance: no light moved in total, and plainly another colour.
    Case(
        gpu, pass, 5, "colour alone", scene, [](UINT, UINT, Rgb p)
        { return Rgb { p.c[0] + 0.2f, p.c[1] - 0.2f * 0.2126f / 0.7152f, p.c[2] }; }, Verdict::Visible);
    // The last slot, then the first again: a ring, not sixteen passes.
    Case(
        gpu, pass, DLSSNR_PULSE_SLOTS - 1, "last slot", scene, [&](UINT, UINT, Rgb p) { return scaled(p, 0.8f); },
        Verdict::Visible);
    Case(gpu, pass, 0, "first slot again", scene, [&](UINT, UINT, Rgb p) { return scaled(p, 0.8f); }, Verdict::Visible);

    std::printf("PASS: effect reading GPU checks\n");
    return 0;
}
