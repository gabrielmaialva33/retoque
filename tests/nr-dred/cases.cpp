// Cases for the DRED slices, compiled by tests/nr-dred/run.py. Every case must hold on the production
// text; each planted mutant must break at least one.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_failed = 0;
static void expect(bool condition, const char* what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failed;
    }
}

static bool contains(const std::string& haystack, const char* needle)
{
    return haystack.find(needle) != std::string::npos;
}

int main()
{
    // --- Tables -------------------------------------------------------------------------------------
    expect(OpName(0) == "SetMarker", "op 0 names SetMarker");
    expect(OpName(2) == "EndEvent", "op 2 names EndEvent");
    expect(OpName(45) == "Barrier", "op 45 names Barrier");
    expect(OpName(52) == "ProcessFrames2", "op 52 names ProcessFrames2 past the table");
    expect(OpName(1000) == "op1000", "an unknown op prints as its number");

    expect(AllocationTypeName(19) == "CommandQueue", "type 19 names CommandQueue");
    expect(AllocationTypeName(27) == "QueryHeap", "type 27 names QueryHeap");
    expect(AllocationTypeName(42) == "StateObject", "type 42 names StateObject");
    expect(AllocationTypeName(999) == "type999", "an unknown type prints as its number");

    expect(DeviceStateName(3) == std::string("hung"), "state 3 is a hang");
    expect(DeviceStateName(6) == std::string("fault"), "state 6 is a fault");
    expect(DeviceStateName(7) == std::string("page fault"), "state 7 is a page fault");
    expect(DeviceStateName(0) == std::string("unknown"), "an unknown state says unknown");

    // --- Narrow: hostile and overlong names ----------------------------------------------------------
    expect(Narrow(nullptr, nullptr) == "(unnamed)", "a missing name reads as unnamed");
    expect(Narrow(L"", nullptr) == "(unnamed)", "an empty wide name reads as unnamed");
    expect(Narrow(L"ok", nullptr) == "ok", "a plain wide name passes");
    expect(Narrow(nullptr, "plain") == "plain", "a plain narrow name passes");
    expect(Narrow(L"A\x01" L"B", nullptr) == "A?B", "a control character becomes a question mark");
    {
        const wchar_t hostile[] = { L'a', 3, L'b', 0x2603, L'c', 0 }; // control, snowman
        const std::string narrowed = Narrow(hostile, nullptr);
        expect(contains(narrowed, "?"), "hostile wide characters become question marks");
        expect(narrowed.find('\x03') == std::string::npos, "no control character leaks");
    }
    {
        wchar_t long_name[200] = {};
        for (int i = 0; i < 199; ++i)
            long_name[i] = L'a';
        expect(Narrow(long_name, nullptr).size() == 96, "a wide name is cut at 96 characters");
        std::string narrow_name(200, 'b');
        expect(Narrow(nullptr, narrow_name.c_str()).size() == 96, "a narrow name is cut at 96 characters");
    }

    // --- ContextAt ----------------------------------------------------------------------------------
    {
        const D3D12_DRED_BREADCRUMB_CONTEXT contexts[] = {
            { 2, L"begin" },
            { 5, nullptr },
            { 7, L"inner" },
        };
        expect(ContextAt(contexts, 3, 5) == nullptr, "a context with no string is not reported");
        expect(ContextAt(contexts, 3, 9) == nullptr, "an absent context is not reported");
        expect(ContextAt(contexts, 3, 7) == &contexts[2], "the context at the operation is reported");
        expect(ContextAt(contexts, 1, 7) == nullptr, "contexts past the given count are not read");
    }

    // --- The breadcrumb walker ----------------------------------------------------------------------
    g_log.clear();
    {
        const uint32_t history[] = { 1, 2, 3 };
        const uint32_t done = 3;
        AutoBreadcrumbNode finished;
        finished.BreadcrumbCount = 3;
        finished.pLastBreadcrumbValue = &done;
        finished.pCommandHistory = history;
        ReportBreadcrumbNodes(&finished);
        expect(contains(g_log, "1 command list(s) in the breadcrumb ring, 0 unfinished"),
               "a finished list is not reported as unfinished");
    }
    g_log.clear();
    {
        const uint32_t history[] = { 1, 2, 3, 4 }; // SetMarker, EndEvent, DrawInstanced, DrawIndexedInstanced
        const uint32_t done = 1;
        AutoBreadcrumbNode stopped;
        stopped.BreadcrumbCount = 4;
        stopped.pLastBreadcrumbValue = &done;
        stopped.pCommandHistory = history;
        stopped.pCommandListDebugNameA = "frame";
        ReportBreadcrumbNodes(&stopped);
        expect(contains(g_log, "1 of 4 operations completed"), "the stop position is reported");
        expect(contains(g_log, ">>EndEvent"), "the operation at the stop is marked");
        expect(contains(g_log, "BeginEvent"), "the operations before the stop are listed");
        expect(contains(g_log, "\"frame\""), "the list's name is reported");
    }
    g_log.clear();
    {
        const uint32_t history[] = { 1, 2, 3, 4 };
        AutoBreadcrumbNode noCounter;
        noCounter.BreadcrumbCount = 4;
        noCounter.pCommandHistory = history;
        ReportBreadcrumbNodes(&noCounter);
        expect(contains(g_log, "0 of 4 operations completed"), "a missing counter reads as nothing done");
    }
    g_log.clear();
    {
        // More lists than the walker's cap: the walk stops and the summary says so.
        std::vector<AutoBreadcrumbNode> nodes(kMaxListsWalked + 1);
        std::vector<uint32_t> done(kMaxListsWalked + 1);
        std::vector<uint32_t> history(kMaxListsWalked + 1, 1);
        for (size_t i = 0; i + 1 < nodes.size(); ++i)
        {
            nodes[i].pNext = &nodes[i + 1];
            nodes[i].BreadcrumbCount = 2;
            nodes[i].pLastBreadcrumbValue = &done[i];
            nodes[i].pCommandHistory = &history[i];
        }
        nodes.back().BreadcrumbCount = 2;
        nodes.back().pLastBreadcrumbValue = &done.back();
        nodes.back().pCommandHistory = &history.back();
        ReportBreadcrumbNodes(&nodes.front());
        expect(contains(g_log, "4096 command list(s) in the breadcrumb ring, 4096 unfinished, the first 8 shown"),
               "the walk and the shown lists are bounded");
    }
    g_log.clear();
    {
        // A hostile name from the driver is sanitized before it reaches the log line.
        const uint32_t history[] = { 1, 2 };
        const uint32_t done = 0;
        AutoBreadcrumbNode hostile;
        hostile.BreadcrumbCount = 2;
        hostile.pLastBreadcrumbValue = &done;
        hostile.pCommandHistory = history;
        hostile.pCommandListDebugNameW = L"L\x01" L"ist";
        ReportBreadcrumbNodes(&hostile);
        expect(contains(g_log, "L?ist"), "the hostile name is sanitized");
        expect(g_log.find('\x01') == std::string::npos, "no control character leaks into the log");
    }
    g_log.clear();
    {
        // Lists without a command history are counted but never shown.
        const uint32_t done = 0;
        AutoBreadcrumbNode silent[3];
        for (int i = 0; i + 1 < 3; ++i)
        {
            silent[i].pNext = &silent[i + 1];
            silent[i].BreadcrumbCount = 1;
            silent[i].pLastBreadcrumbValue = &done;
        }
        silent[2].BreadcrumbCount = 1;
        silent[2].pLastBreadcrumbValue = &done;
        ReportBreadcrumbNodes(&silent[0]);
        expect(contains(g_log, "3 command list(s) in the breadcrumb ring, 3 unfinished"),
               "lists without history are counted");
        expect(contains(g_log, "the first 0 shown"), "nothing shown is reported as none");
    }
    g_log.clear();
    {
        // Contexts: the last event begun at or before the stop is named.
        const uint32_t history[] = { 1, 2, 3 };
        const uint32_t done = 1;
        const D3D12_DRED_BREADCRUMB_CONTEXT contexts[] = { { 0, L"span" }, { 2, L"inner" } };
        AutoBreadcrumbNode1 withContexts;
        withContexts.BreadcrumbCount = 3;
        withContexts.pLastBreadcrumbValue = &done;
        withContexts.pCommandHistory = history;
        withContexts.pBreadcrumbContexts = contexts;
        withContexts.BreadcrumbContextsCount = 2;
        ReportBreadcrumbNodes(&withContexts);
        expect(contains(g_log, "last event before the stop: \"span\" at operation 0"),
               "the last event at or before the stop is named");
    }

    // --- Allocations --------------------------------------------------------------------------------
    g_log.clear();
    ReportAllocations("probe", nullptr);
    expect(contains(g_log, "probe: none"), "an empty allocation list says none");
    g_log.clear();
    {
        std::vector<D3D12_DRED_ALLOCATION_NODE> nodes(10);
        for (size_t i = 0; i + 1 < nodes.size(); ++i)
        {
            nodes[i].pNext = &nodes[i + 1];
            nodes[i].AllocationType = 21;
            nodes[i].ObjectNameA = "state";
        }
        nodes.back().pNext = nullptr;
        nodes.back().AllocationType = 34;
        nodes.back().ObjectNameA = "buffer";
        ReportAllocations("live", &nodes.front());
        expect(contains(g_log, "PipelineState \"state\""), "the shown allocations are named by type");
        expect(contains(g_log, "(and 2 more)"), "allocations past the shown cap are counted");
        expect(!contains(g_log, "buffer"), "allocations past the shown cap are not listed");
    }

    if (g_failed)
        return 1;
    std::printf("PASS: DRED tables, sanitization, bounds and reporting cases\n");
    return 0;
}