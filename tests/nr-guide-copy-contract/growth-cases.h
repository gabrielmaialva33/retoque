void Run(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, ID3D12Resource* depth, ID3D12Resource* motion)
{
    auto& cfg = Config::Instance()->DlssNrPresentGuideGrowth;
    auto& ring = g_presentGuideRing;
    auto& producer = g_guideIdentity.producer;
    auto capture = [&]() { return Record(device, cmd, depth, motion); };
    PresentGuideIdentity::Consumer consumer { "test" };
    auto present = [&](PresentGuideIdentity::Reason reason, PresentGuideIdentity::Outcome outcome)
    {
        consumer.Note({ 0, reason }, 0, ring, g_guideIdentity.tracker.Stamped(), {}, outcome,
                      PresentGuideIdentity::Clock::time_point { std::chrono::milliseconds(clockMs) }, nullptr,
                      &producer);
    };
    auto recover = [&]()
    {
        assert(!capture()); // all writes busy
        present(PresentGuideIdentity::Reason::Consumed, PresentGuideIdentity::Outcome::Refused);
        g_presentGuideClones[0].captureWriteUsage = {};
        assert(capture()); // matching reuse
        present(PresentGuideIdentity::Reason::Accepted, PresentGuideIdentity::Outcome::Used);
    };
    for (int i = 0; i < 4; ++i)
        assert(capture());
    recover();
    assert(!capture() && ring.ActiveLimit() == 4 && allocations == 8);
    assert(!opens && !queries && !device->sizeQueries);
    cfg.enabled = true;
    recover();
    known = false;
    assert(!capture() && ring.ActiveLimit() == 4 && allocations == 8 && queries == 1);
    assert(producer.Open().capacity.reason == PresentGuideBudget::Reason::AdapterBudget);
    known = true;
    clockMs += 250;
    recover();
    sample.Budget = (160ull << 20) - 1;
    assert(!capture() && allocations == 8 && queries == 2);
    clockMs += 250;
    recover();
    sample.Budget = 160ull << 20;
    Submission::g_trackOk = false;
    assert(!capture() && ring.ActiveLimit() == 4 && !g_presentGuideClones[4].depth && !g_parkedClones);
    Submission::g_trackOk = true;
    recover();
    device->failAllocation = true;
    assert(!capture() && ring.ActiveLimit() == 4);
    device->failAllocation = false;
    recover();
    assert(capture() && ring.ActiveLimit() == 5 && queries == 3 && opens == 2);
    assert(guideMemory.memory.CurrentUsage == (32ull << 20));
    assert(producer.Open().capacity.reason == PresentGuideBudget::Reason::Grew);
    // No extra query on a match even with an expired cache. No shrink on a busy or unsettled tail.
    clockMs += 5000;
    auto& tail = g_presentGuideClones[4];
    auto lower = [&]()
    {
        g_presentGuideClones[0].captureWriteUsage = {};
        assert(capture() && queries == 3);
    };
    lower();
    tail.captureWriteUsage = {};
    tail.readUsage.tag = 1;
    lower();
    tail.readUsage = {};
    g_retireCapOk = false;
    lower();
    assert(ring.ActiveLimit() == 5 && g_parkedClones == 0);
    g_retireCapOk = true;
    lower();
    assert(ring.ActiveLimit() == 4 && g_parkedClones == 2 && g_lastParkedWriteTag == 10);
    assert(!tail.depth && !tail.motion && !ring.GetSlot(4).recorded && !g_guideIdentity.tracker.Stamped()[4].device);
    for (auto& clone : g_presentGuideClones)
    {
        ParkNrClone(clone.depth, clone.writeUsage, clone.tracked);
        ParkNrClone(clone.motion, clone.writeUsage, clone.tracked);
    }
}
