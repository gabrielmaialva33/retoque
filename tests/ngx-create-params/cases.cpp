#include <cassert>
#include <iostream>
#include <map>
#include <string>

#define NVSDK_CONV
#include <nvsdk_ngx_defs.h>
#include <nvsdk_ngx_params.h>
#include <proxies/NgxCreateParamsRestore.h>

// The game's block: NGX tells a missing value from a null one
struct Block final : NVSDK_NGX_Parameter
{
    std::map<std::string, void*> pointers;
    std::map<std::string, long long> numbers;

    void Set(const char* name, unsigned long long value) override { numbers[name] = (long long) value; }
    void Set(const char* name, float value) override { numbers[name] = (long long) value; }
    void Set(const char* name, double value) override { numbers[name] = (long long) value; }
    void Set(const char* name, unsigned int value) override { numbers[name] = value; }
    void Set(const char* name, int value) override { numbers[name] = value; }
    void Set(const char* name, ID3D11Resource* value) override { pointers[name] = value; }
    void Set(const char* name, ID3D12Resource* value) override { pointers[name] = value; }
    void Set(const char* name, void* value) override { pointers[name] = value; }

    template <typename Map, typename T> static NVSDK_NGX_Result Read(const Map& map, const char* name, T* value)
    {
        const auto it = map.find(name);
        if (it == map.end())
            return NVSDK_NGX_Result_FAIL_UnsupportedParameter;
        *value = (T) it->second;
        return NVSDK_NGX_Result_Success;
    }
    NVSDK_NGX_Result Get(const char* name, unsigned long long* v) const override { return Read(numbers, name, v); }
    NVSDK_NGX_Result Get(const char* name, float* v) const override { return Read(numbers, name, v); }
    NVSDK_NGX_Result Get(const char* name, double* v) const override { return Read(numbers, name, v); }
    NVSDK_NGX_Result Get(const char* name, unsigned int* v) const override { return Read(numbers, name, v); }
    NVSDK_NGX_Result Get(const char* name, int* v) const override { return Read(numbers, name, v); }
    NVSDK_NGX_Result Get(const char* name, ID3D11Resource** v) const override { return Read(pointers, name, v); }
    NVSDK_NGX_Result Get(const char* name, ID3D12Resource** v) const override { return Read(pointers, name, v); }
    NVSDK_NGX_Result Get(const char* name, void** v) const override { return Read(pointers, name, v); }
    void Reset() override {}
};

static void ProcessInitParams(NVSDK_NGX_Parameter* InParameters)
{
    // @overrides@
}

// What NGX is given for the create, and whether it succeeds or not
static bool Create(NVSDK_NGX_Parameter* params, bool result)
{
    const NgxCreateParamsRestore restoreParams(params);
    ProcessInitParams(params);

    int freeMem = 0;
    assert(params->Get("FreeMemOnReleaseFeature", &freeMem) == NVSDK_NGX_Result_Success && freeMem == 1);
    for (const char* name :
         { "ResourceAllocCallback", "BufferAllocCallback", "Tex2DAllocCallback", "ResourceReleaseCallback" })
    {
        void* callback = params;
        assert(params->Get(name, &callback) == NVSDK_NGX_Result_Success && callback == nullptr);
    }
    if (!result)
        return false;
    return true;
}

int main()
{
    int a, b, c, d;
    const std::map<std::string, void*> streamline { { "ResourceAllocCallback", &a },
                                                    { "BufferAllocCallback", &b },
                                                    { "Tex2DAllocCallback", &c },
                                                    { "ResourceReleaseCallback", &d } };
    for (bool result : { true, false })
        for (int freeMem : { 0, 1 })
        {
            Block block;
            block.pointers = streamline;
            block.numbers = { { "FreeMemOnReleaseFeature", freeMem }, { "Width", 1920 } };
            const auto numbers = block.numbers;
            for (int recreation = 0; recreation < 3; recreation++)
            {
                assert(Create(&block, result) == result);
                assert(block.pointers == streamline && "the game's next feature lost its callbacks");
                assert(block.numbers == numbers && "the game's next feature inherited FreeMemOnReleaseFeature");
            }
        }

    // Without Streamline the block has none of them. They can't be removed again, null and 0 mean the same to NGX.
    Block empty;
    Create(&empty, true);
    for (const auto& [name, value] : empty.pointers)
        assert(value == nullptr);
    assert(empty.pointers.size() == 4 && empty.numbers.size() == 1 && empty.numbers["FreeMemOnReleaseFeature"] == 0);

    std::cout << "PASS: the create sees the overrides, the game's block gets its values back\n";
}
