#pragma once

#include <cstdint>

enum class Scaler : uint32_t
{
    FSR1 = 0,
    Bicubic = 1,
    Lanczos3 = 4,
    Magic = 7,
    Count
};

struct Config
{
    struct Value
    {
        Scaler value_or_default() { return Scaler::Bicubic; }
    } OutputScalingDownscaler;
    static Config* Instance()
    {
        static Config value;
        return &value;
    }
};
