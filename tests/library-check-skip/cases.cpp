#include <atomic>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using UINT = unsigned;
using HMODULE = void*;
#define LOG_INFO(...) ((void) 0)

enum class FGOutput
{
    NoFG,
    DLSSG
};

struct State
{
    FGOutput activeFgOutput = FGOutput::DLSSG;
    HMODULE optiSlInterposer = nullptr;
    HMODULE optiDLSSG = nullptr;
    void TrackOptiSlModule(HMODULE) {}
    static State& Instance()
    {
        static State state;
        return state;
    }

    // @state@
};

struct Config
{
    std::optional<std::wstring> MainDllPath = L"game";
    static Config* Instance()
    {
        static Config config;
        return &config;
    }
};

struct MfgUnlock
{
    static void TryApply(HMODULE) {}
};

static std::atomic_int interposerLoads { 0 };
static std::atomic_bool skippedWhileLoading { true };

struct NtdllProxy
{
    static HMODULE LoadLibraryExW_Ldr(const std::filesystem::path::value_type* path, void*, void*)
    {
        static int module;
        if (std::filesystem::path(path).filename() == "sl.interposer.dll")
        {
            interposerLoads++;
            std::this_thread::sleep_for(std::chrono::milliseconds(30)); // the second caller gets here meanwhile
            skippedWhileLoading = skippedWhileLoading && State::SkipDllName() == "sl.";
        }
        return &module;
    }
};

struct StreamlineProxy
{
    inline static HMODULE _dll = nullptr;
    inline static bool exportsRead = false;
    inline static std::recursive_mutex _loadMutex {};
    struct ScopedInitThread
    {
        ScopedInitThread() {}
        ~ScopedInitThread() {}
    };
    static void LoadCommon() {}
    static bool HookStreamline(HMODULE)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        exportsRead = true;
        return true;
    }

    // @load@
};

static void Owners()
{
    assert(!State::SkipDllName());
    const UINT a = State::GetOwner(), b = State::GetOwner();
    assert(a != b);

    State::DisableChecks(a, "sl.");
    State::DisableChecks(b, "dxgi");
    assert(State::SkipDllName() == "dxgi");
    State::EnableChecks(a); // the first one ends first, as with two threads
    assert(State::SkipDllName() == "dxgi");
    State::EnableChecks(b);
    assert(!State::SkipDllName());

    State::DisableChecks(a, "sl.");
    State::DisableChecks(b);
    assert(State::SkipDllName() == "");
    State::EnableChecks(b);
    assert(State::SkipDllName() == "sl.");
    State::EnableChecks(b); // enabling twice, as a refused init does
    assert(State::SkipDllName() == "sl.");
    State::EnableChecks(a);
    assert(!State::SkipDllName());
}

static void Threads()
{
    std::atomic_bool done { false };
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; i++)
        threads.emplace_back(
            []
            {
                for (int n = 0; n < 5000; n++)
                {
                    const UINT owner = State::GetOwner();
                    State::DisableChecks(owner, "sl.");
                    assert(State::SkipDllName() == "sl.");
                    State::EnableChecks(owner);
                }
            });
    std::thread reader(
        [&]
        {
            // Any other library loading meanwhile: it may see "sl." or nothing, never "skip everything"
            while (!done)
                if (const auto name = State::SkipDllName())
                    assert(*name == "sl.");
        });
    for (auto& thread : threads)
        thread.join();
    done = true;
    reader.join();
    assert(!State::SkipDllName());
}

static void Load()
{
    std::vector<std::thread> threads;
    for (int i = 0; i < 3; i++)
        threads.emplace_back(
            [i]
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(20 * i));
                assert(StreamlineProxy::LoadStreamline());
                assert(StreamlineProxy::exportsRead); // whoever returns can call slInit
            });
    for (auto& thread : threads)
        thread.join();
    assert(interposerLoads == 1);
    assert(skippedWhileLoading);
    assert(!State::SkipDllName());
}

int main(int, char** argv)
{
    const std::string_view name = argv[1];
    name == "owners" ? Owners() : name == "threads" ? Threads() : Load();
    std::cout << "PASS " << name << "\n";
}
