#include "pch.h"

#include "Pacing.h"
#include "Policy.h"
#include "SelfTest.h"

#include <cassert>
#include <iostream>

using namespace RetoqueWindowHost;

int main()
{
    using Protocol::ParseArguments;
    auto parsed = ParseArguments({ "--overlay", "--self-test", "300", "--report", "report file.json" });
    assert(parsed.ok && parsed.options.mode == Protocol::Mode::SelfTest && parsed.options.overlay);
    assert(parsed.options.seconds == 300 && parsed.options.report == "report file.json");
    for (auto seconds : { "-1", "0", "301", "0.5", "18446744073709551616" })
        assert(!ParseArguments({ "--self-test", seconds, "--report", "a" }).ok);
    for (auto extra : { "--catalog", "--run", "--help", "--no-nr", "--trace", "--no-vsync", "--exclude-from-capture" })
        assert(!ParseArguments({ "--self-test", "1", "--report", "a", extra }).ok);
    for (auto extra : { "--countdown", "--max-frames", "--report", "--self-test" })
        assert(!ParseArguments({ "--self-test", "1", "--report", "a", extra, "1" }).ok);
    assert(!ParseArguments({ "--self-test", "5", "--report", "a", "--window", "0x1" }).ok);
    assert(!ParseArguments({ "--self-test", "1" }).ok);
    assert(!ParseArguments({ "--report", "a" }).ok);
    assert(!ParseArguments({ "--report", "--overlay", "--self-test", "2" }).ok);

    Policy::WindowFacts w;
    w.exists = w.visible = w.topLevel = w.cloakKnown = w.hasTitle = w.boundsKnown = true;
    w.width = w.height = 100;
    w.pid = w.selfPid = 42;
    assert(Policy::CandidateRefusal(w));
    assert(!Policy::CandidateRefusal(w, false, true));
    w.affinityKnown = true;
    w.affinity = Policy::kAffinityExcludeFromCapture;
    assert(Policy::CandidateRefusal(w, false, true));
    w.affinity = 0;
    ++w.pid;
    assert(Policy::CandidateRefusal(w, false, true));
    assert(!Pacing::Completed(UINT64_MAX, 1) && !Pacing::Completed(2, 3) && Pacing::Completed(3, 3));

    SelfTest::Stats s;
    s.seconds = 10;
    s.overlay = true;
    assert(!s.Expired(9999) && s.Expired(10000));
    s.completed = true;
    assert(s.Evaluate(0).code == 1);
    std::cout << s.Json(0);
    s.captured = 106;
    s.superseded = 4;
    s.occluded = 1;
    s.Memory(100, 800);
    s.Memory(500, 850);
    s.Memory(300, 950);
    DlssNr::WindowHost::Outcome outcome;
    outcome.entered = 1;
    s.Process(outcome); // occluded
    for (int i = 100; i > 0; --i)
    {
        outcome.running = outcome.recorded = i <= 97;
        s.Process(outcome);
        s.Presented(i * 10000, i < 100, outcome.recorded, 10000 - 90 * i);
    }
    assert(s.Evaluate(0).code == 0);
    std::cout << s.Json(0);
    auto failed = s;
    failed.completed = false;
    assert(failed.Evaluate(0).code == 1);
    failed = s;
    failed.running = false;
    assert(failed.Evaluate(0).code == 1);
    failed = s;
    failed.nrVisible = 0;
    assert(failed.Evaluate(0).code == 1);
    failed = s;
    failed.lastVisibleMs = 7999;
    assert(failed.Evaluate(0).code == 1);
    failed = s;
    failed.Presented(-1, true, true, 10000);
    assert(failed.Evaluate(0).code == 1);
    failed = s;
    failed.memoryError = -1;
    assert(failed.Evaluate(0).code == 8);
    s.nrVisible = s.recorded = 0;
    s.running = false;
    s.nrStatus = "the model refused to run";
    assert(s.Evaluate(0).code == 1);
    s.nrStatus = "nvngx_dlssnr.dll was not found beside OptiScaler or the game";
    assert(s.Evaluate(0).code == 8);
    std::cout << s.Json(0);
    s.nrStatus = "[DlssNr] ModelFile names a file that was not found";
    assert(s.Evaluate(0).code == 8);
    s.removed12 = -1;
    assert(s.Evaluate(0).code == 1);
    s.error = "device \"lost\"\nreason";
    std::cout << s.Json(7);
    s.error.clear();
    s.removed12 = 0;
    s.visible = 0;
    assert(s.Evaluate(0).code == 1);
}
