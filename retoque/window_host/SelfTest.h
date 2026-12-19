#pragma once

#include "Protocol.h"
#include "../dlssnr/DlssNr_WindowHost.h"

#include <algorithm>
#include <limits>

namespace RetoqueWindowHost::SelfTest
{
struct Result
{
    int code;
    const char* verdict;
    const char* reason;
};

struct Stats
{
    uint64_t seconds = 0, elapsedMs = 0;
    bool overlay = false, completed = false;
    std::string adapter, stage, error, nrStatus;
    int64_t presentError = 0, removed11 = 0, removed12 = 0, memoryError = 0;
    uint64_t memorySamples = 0, baseline = 0, peak = 0, budget = 0;
    uint64_t captured = 0, superseded = 0, processed = 0, presented = 0, visible = 0, occluded = 0;
    uint64_t entered = 0, recorded = 0, nrVisible = 0, lastVisibleMs = 0;
    bool running = false;
    std::vector<double> ages;

    bool Expired(uint64_t elapsed)
    {
        elapsedMs = elapsed;
        return elapsed >= seconds * 1000;
    }

    void Memory(uint64_t usage, uint64_t localBudget)
    {
        if (memorySamples++ == 0)
            baseline = usage;
        peak = std::max(peak, usage);
        budget = localBudget;
    }

    void Process(const DlssNr::WindowHost::Outcome& outcome)
    {
        ++processed;
        entered += outcome.entered != 0;
        recorded += outcome.recorded != 0;
        running = outcome.running != 0;
        nrStatus = outcome.status;
    }

    // Only S_OK counts. A hidden composition swapchain can present without ever revealing the overlay.
    void Presented(int64_t ageTicks, bool shown, bool nr, uint64_t atMs)
    {
        ++presented;
        if (shown)
        {
            ++visible;
            lastVisibleMs = atMs;
            nrVisible += nr && running;
        }
        if (ageTicks >= 0)
            ages.push_back(double(ageTicks) / 10'000.0);
    }

    bool MissingModel() const
    {
        // Seam v1 exposes the loader's diagnostic, not a separate failure code. Fail closed on unknown text.
        return !running && !recorded &&
               (nrStatus.starts_with("nvngx_dlssnr.dll was not found") ||
                nrStatus.starts_with("[DlssNr] ModelFile names "));
    }

    Result Evaluate(int hostExit) const
    {
        if (hostExit || !error.empty() || presentError || removed11 || removed12)
            return { 1, "fail", "host-error" };
        if (!completed || elapsedMs < seconds * 1000)
            return { 1, "fail", "interrupted" };
        if (!captured)
            return { 1, "fail", "no-capture" };
        if (visible < 2)
            return { 1, "fail", "insufficient-visible-output" };
        if (elapsedMs > lastVisibleMs + 2000)
            return { 1, "fail", "output-stalled" };
        if (entered != processed || ages.size() != presented)
            return { 1, "fail", "invalid-seam-or-clock" };
        if (MissingModel())
            return { 8, "degraded", "model-unavailable" };
        if (!nrVisible || !running)
            return { 1, "fail", "nr-not-confirmed" };
        if (!memorySamples || memoryError)
            return { 8, "degraded", "gpu-memory-unavailable" };
        return { 0, "pass", "nr-presented" };
    }

    std::string Json(int hostExit) const
    {
        const Result result = Evaluate(hostExit);
        auto sorted = ages;
        std::sort(sorted.begin(), sorted.end());
        auto rank = [&](size_t p)
        {
            return sorted.empty() ? std::numeric_limits<double>::quiet_NaN()
                                  : sorted[(p * sorted.size() + 99) / 100 - 1];
        };
        return Protocol::Event("self-test", {
                                                { "schema", uint64_t(1) },
                                                { "output", overlay ? "overlay" : "preview" },
                                                { "result", result.verdict },
                                                { "reason", result.reason },
                                                { "exit", int64_t(result.code) },
                                                { "host_exit", int64_t(hostExit) },
                                                { "stage", stage },
                                                { "error", error },
                                                { "seconds", seconds },
                                                { "elapsed_ms", elapsedMs },
                                                { "adapter", adapter },
                                                { "captured", captured },
                                                { "superseded", superseded },
                                                { "processed", processed },
                                                { "presented", presented },
                                                { "dropped", captured - presented },
                                                { "occluded", occluded },
                                                { "visible", visible },
                                                { "last_visible_ms", lastVisibleMs },
                                                { "nr_entered", entered },
                                                { "nr_recorded", recorded },
                                                { "nr_visible", nrVisible },
                                                { "nr_running", running },
                                                { "nr_status", nrStatus },
                                                { "model_unavailable", MissingModel() },
                                                { "age_samples", uint64_t(sorted.size()) },
                                                { "age_p50_ms", rank(50) },
                                                { "age_p95_ms", rank(95) },
                                                { "age_max_ms", rank(100) },
                                                { "gpu_local_samples", memorySamples },
                                                { "gpu_local_baseline_bytes", baseline },
                                                { "gpu_local_peak_bytes", peak },
                                                { "gpu_local_budget_bytes", budget },
                                                { "gpu_memory_hr", memoryError },
                                                { "present_hr", presentError },
                                                { "d3d11_removed_hr", removed11 },
                                                { "d3d12_removed_hr", removed12 },
                                            });
    }
};
} // namespace RetoqueWindowHost::SelfTest
