#pragma once

#include "SelfTest.h"

namespace RetoqueWindowHost
{
class TestRun
{
  public:
    SelfTest::Stats stats;
    HWND source = nullptr;

    ~TestRun();
    bool Open(const Protocol::Options& options, const std::wstring& path);
    bool StartSource();
    void SampleMemory(IDXGIAdapter1* adapter);
    int Finish(int hostExit);

  private:
    HANDLE report_ = INVALID_HANDLE_VALUE;
};
} // namespace RetoqueWindowHost
