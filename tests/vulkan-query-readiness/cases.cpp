static void Record(GpuTime_Vk& timer)
{
    timer.Start(commandBuffer);
    timer.End(commandBuffer);
}

// The ring starts at pair 0 and Start advances before recording, so the first three recordings land on
// pairs 1, 2, 3. A read goes from the newest pair to the oldest but leaves the last two alone, their
// command buffers may not be submitted yet. One recording is therefore read two recordings later, and
// the first poll after three recordings targets pair 1.
static void PrimeOldestPair(GpuTime_Vk& timer)
{
    Record(timer);
    Check(!timer.ReadGpuTime().has_value() && polled.empty(), "after one recording the oldest pair is not armed");
    Record(timer);
    Check(!timer.ReadGpuTime().has_value() && polled.empty(), "after two recordings the oldest pair is not armed");
    Record(timer);
}

static void Near(std::optional<double> value, double expected, const char* message)
{
    Check(value.has_value() && std::abs(value.value() - expected) < 1e-9, message);
}

int main(int argc, char** argv)
{
    Check(argc == 2, "one case per process (fresh fake state)");
    const std::string_view name = argv[1];

    if (name == "inactive")
    {
        // No device: no pool, no recording, no polling.
        {
            GpuTime_Vk timer(VK_NULL_HANDLE, physicalDevice);
            for (int i = 0; i < 4; ++i)
                Record(timer);
            Check(!timer.ReadGpuTime().has_value(), "null device publishes nothing");
        }
        // A failed create keeps nothing, not even the handle the driver wrote.
        createFails = true;
        {
            GpuTime_Vk timer(device, physicalDevice);
            for (int i = 0; i < 4; ++i)
                Record(timer);
            Check(!timer.ReadGpuTime().has_value(), "failed create publishes nothing");
        }
        Check(creates == 1 && destroys == 0, "a pool that was never created is never destroyed");
        // The scoped helper does nothing without a timer or a command buffer.
        createFails = false;
        GpuTime_Vk timer(device, physicalDevice);
        {
            ScopedGpuTime_Vk noTimer(nullptr, commandBuffer);
            ScopedGpuTime_Vk noList(&timer, 0);
        }
        Check(recorded.empty() && polled.empty(), "inactive timers record and poll nothing");
        return 0;
    }

    period = 2.0f;
    GpuTime_Vk timer(device, physicalDevice);

    if (name == "start-alone")
    {
        // Start without End records the reset and the start, and never arms a read.
        for (int i = 0; i < 4; ++i)
            timer.Start(commandBuffer);
        Check(!timer.ReadGpuTime().has_value() && polled.empty(), "start alone does not arm a sample");
        Check(recorded.size() == 8 && recorded[0] == Command { 'R', 2 } && recorded[1] == Command { 'T', 2 },
              "reset then start timestamp of the advanced pair");
    }
    else if (name == "ring")
    {
        {
            ScopedGpuTime_Vk scoped(&timer, commandBuffer); // the form the shaders use
        }
        Record(timer);
        Record(timer);
        Check(recorded == std::vector<Command> { { 'R', 2 },
                                                 { 'T', 2 },
                                                 { 'T', 3 },
                                                 { 'R', 4 },
                                                 { 'T', 4 },
                                                 { 'T', 5 },
                                                 { 'R', 6 },
                                                 { 'T', 6 },
                                                 { 'T', 7 } },
              "per pair: reset, start, end; pairs advance 1, 2, 3");
        replies.push_back({ VK_SUCCESS, { 100, 1500100 } });
        Near(timer.ReadGpuTime(), 3.0, "the only pair old enough is read, scaled by timestampPeriod");
        Check(polled == std::vector<uint32_t> { 2 }, "the first poll targets pair 1");
        // The time stays until the next one finishes, or until the pass has not run for 30 reads
        for (int i = 0; i < 29; ++i)
            Near(timer.ReadGpuTime(), 3.0, "the last time is returned again");
        Check(!timer.ReadGpuTime().has_value() && polled.size() == 1, "a pass that stopped has no time");
    }
    else if (name == "reuse")
    {
        PrimeOldestPair(timer);
        replies.push_back({ VK_SUCCESS, { 100, 1500100 } });
        Near(timer.ReadGpuTime(), 3.0, "pair 1 publishes");
        for (int i = 0; i < 5; ++i)
            Record(timer); // pairs 4 to 7, 0
        Check(polled.size() == 1, "a pair never used before is not queried by Start");
        replies.push_back({ VK_SUCCESS, { 100, 1500100 } }); // Start of pair 1 keeps its previous start
        replies.push_back({ VK_NOT_READY, { 0, 0 } });       // pairs 2 and 3 were never read
        replies.push_back({ VK_NOT_READY, { 0, 0 } });
        for (int i = 0; i < 3; ++i)
            Record(timer);
        Check(polled == std::vector<uint32_t> { 2, 2, 4, 6 }, "a reused pair is queried once, before its reset");
        replies.push_back({ VK_SUCCESS, { 100, 1500100 } });  // pair 1: the GPU did not get to the reset yet
        replies.push_back({ VK_SUCCESS, { 2000, 1002000 } }); // pair 0
        Near(timer.ReadGpuTime(), 2.0, "a previous use's result is not published, the next older pair is");
        Check(polled == std::vector<uint32_t> { 2, 2, 4, 6, 2, 0 }, "newest first");
        replies.push_back({ VK_SUCCESS, { 5000, 505000 } });
        Near(timer.ReadGpuTime(), 1.0, "pair 1 publishes once its new result is there");
        Check(polled.size() == 7, "pairs older than a published one are dropped");
    }
    else if (name == "not-ready-retry")
    {
        PrimeOldestPair(timer);
        // Plausible words on NOT_READY: deterministic even against a guard-less read.
        replies.push_back({ VK_NOT_READY, { 100, 1000100 } });
        Check(!timer.ReadGpuTime().has_value(), "NOT_READY publishes nothing");
        // Unavailable queries may leave some or all destination words untouched.
        replies.push_back({ VK_NOT_READY, { 200, 0 }, 1 });
        replies.push_back({ VK_NOT_READY, { 0, 0 }, 0 });
        Check(!timer.ReadGpuTime().has_value() && !timer.ReadGpuTime().has_value(),
              "partial or no writes publish nothing");
        replies.push_back({ VK_SUCCESS, { 100, 1500100 } });
        Near(timer.ReadGpuTime(), 3.0, "the retained pair publishes once it is ready");
        Check(polled == std::vector<uint32_t> { 2, 2, 2, 2 }, "the same pair is polled until ready");
        Near(timer.ReadGpuTime(), 3.0, "the published time stays");
        Check(polled.size() == 4, "a published pair is consumed");
    }
    else if (name == "errors")
    {
        PrimeOldestPair(timer);
        for (const auto error :
             { VK_ERROR_DEVICE_LOST, VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_DEVICE_MEMORY, VK_ERROR_UNKNOWN })
        {
            replies.push_back({ error, { 100, 1000100 } });
            Check(!timer.ReadGpuTime().has_value(), "a query error publishes nothing");
        }
        // Upstream keeps the pair armed on any non-success: it is read again until it succeeds or the ring
        // records over it.
        Check(polled.size() == 4, "an errored pair stays armed");
        replies.push_back({ VK_SUCCESS, { 100, 1500100 } });
        Near(timer.ReadGpuTime(), 3.0, "a later success still publishes");
    }
    else if (name == "reversed")
    {
        PrimeOldestPair(timer);
        replies.push_back({ VK_SUCCESS, { 200, 100 } });
        Check(!timer.ReadGpuTime().has_value(), "an end before its start publishes nothing");
        Check(!timer.ReadGpuTime().has_value() && polled.size() == 1, "and is consumed, not retried");
    }
    else if (name == "interop-missing")
    {
        counterAvailable = false;
        Check(!timer.StartInterop(commandBuffer), "missing timeline counter disables interop timing");
        Check(!timer.StartInterop(commandBuffer), "counter absence remains cached");
        Check(counterLookups == 2 && recorded.empty(), "core and KHR lookup once, no unsafe recording");
    }
    else if (name == "interop-ready")
    {
        Check(timer.StartInterop(commandBuffer), "first interop starts");
        Check(!timer.StartInterop(commandBuffer), "overlapping evaluate cannot reset a recording");
        timer.EndInterop(commandBuffer);
        timer.SubmitInterop(9, 5);
        completedValue = 4;
        Check(!timer.ReadInteropGpuTime() && polled.empty(), "no timestamp query before copy-back completes");
        completedValue = 5;
        replies.push_back({ VK_NOT_READY, { 100, 1, 1500100, 1 }, 4 });
        Check(!timer.ReadInteropGpuTime(), "NOT_READY retains the submitted slot");
        replies.push_back({ VK_SUCCESS, { 100, 1, 1500100, 0 }, 4 });
        Check(!timer.ReadInteropGpuTime(), "missing end availability retains the slot");
        replies.push_back({ VK_SUCCESS, { 100, 1, 1500100, 1 }, 4 });
        Near(timer.ReadInteropGpuTime(), 3.0, "finished copy-back with available timestamps publishes");
        Near(timer.ReadInteropGpuTime(), 3.0, "the interop sample stays until the next one");
        Check(polled.size() == 3, "its slot is not polled again");
        Check(recorded == std::vector<Command> { { 'R', 0 }, { 'T', 0 }, { 'T', 1 } },
              "no reset while waiting for completion or availability");
        Check(timer.StartInterop(commandBuffer), "completed slot can be recorded again");
    }
    else if (name == "interop-busy")
    {
        for (uint64_t value = 1; value <= kPairs; ++value)
        {
            Check(timer.StartInterop(commandBuffer), "free slot accepted");
            timer.EndInterop(commandBuffer);
            timer.SubmitInterop(9, value);
        }
        const auto size = recorded.size();
        Check(!timer.StartInterop(commandBuffer) && recorded.size() == size, "full ring skips without reset");
        completedValue = 1;
        replies.push_back({ VK_SUCCESS, { 100, 1, 1500100, 1 }, 4 });
        Check(timer.StartInterop(commandBuffer), "only completed slot can be reused");
        Check(recorded[size] == Command { 'R', 0 }, "reuse completed pair zero");
        Near(timer.ReadInteropGpuTime(), 3.0, "other pending slots do not overwrite the ready sample");
    }
    else if (name == "interop-abort")
    {
        for (uint32_t index = 0; index < kPairs; ++index)
        {
            Check(timer.StartInterop(commandBuffer), "free slot available before quarantine");
            if (index == 0)
                timer.AbortInterop();
            else if (index == 1)
                timer.SubmitInterop(9, 1); // no end timestamp
            else
            {
                timer.EndInterop(commandBuffer);
                timer.SubmitInterop(VK_NULL_HANDLE, 0); // no completion marker
            }
        }
        const auto size = recorded.size();
        Check(!timer.StartInterop(commandBuffer) && recorded.size() == size,
              "aborted or markerless slots never reset possibly submitted queries");
        Check(!timer.ReadInteropGpuTime() && polled.empty(), "quarantined slots cannot publish");
    }
    else if (name == "interop-errors")
    {
        Check(timer.StartInterop(commandBuffer), "interop starts");
        timer.EndInterop(commandBuffer);
        timer.SubmitInterop(9, 1);
        completedValue = 1;
        counterResult = VK_ERROR_DEVICE_LOST;
        Check(!timer.ReadInteropGpuTime() && polled.empty(), "counter error does not query timestamps");
        counterResult = VK_SUCCESS;
        replies.push_back({ VK_ERROR_DEVICE_LOST, { 100, 1, 1500100, 1 }, 4 });
        Check(!timer.ReadInteropGpuTime(), "query error publishes nothing and keeps ownership");
        replies.push_back({ VK_SUCCESS, { 100, 0, 1500100, 1 }, 4 });
        Check(!timer.ReadInteropGpuTime(), "missing start availability cannot publish");
        replies.push_back({ VK_SUCCESS, { 200, 1, 100, 1 }, 4 });
        Check(!timer.ReadInteropGpuTime(), "reversed timestamps are consumed without publication");
        Check(timer.StartInterop(commandBuffer), "invalid completed sample frees its slot");
        timer.EndInterop(commandBuffer);
        timer.SubmitInterop(9, 1);
        replies.push_back({ VK_SUCCESS, { 100, 1, 100, 1 }, 4 });
        Check(!timer.ReadInteropGpuTime(), "zero duration cannot publish");
    }
    else if (name == "lifetime")
    {
        // Destructor queues the pool, once. Only retirement releases it; shutdown abandons it.
        {
            GpuTime_Vk other(device, physicalDevice);
        }
        Check(destroys == 0 && DeferredRelease::pending.size() == 1, "pool queued, not freed at destructor");
        DeferredRelease::Drain();
        Check(destroys == 1, "destroyed once on deferred retirement");
        State::Instance().isShuttingDown = true;
        {
            GpuTime_Vk other(device, physicalDevice);
        }
        Check(destroys == 1, "abandoned at shutdown");
        State::Instance().isShuttingDown = false;
    }
    else
        Check(false, "unknown case");

    Check(replies.empty(), "all scripted replies consumed");
}
