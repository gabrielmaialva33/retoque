#pragma once

// Parsers for the shared memory blocks other programs publish (HWiNFO64, MSI Afterburner), kept free of Windows calls
// so tests/overlay-sensor-parsers can feed them broken data. The blocks belong to other processes and can be any
// version, half written or cut short: every element and every string is read through a View that checks it lies
// inside the mapped bytes, and strings are only read within their own field (they need not end in a NUL).
//
// Ported from janblade's OptiScaler-F5-DLSSNR-Multipass (GPL-3.0), commit 5e5a3bab, which took the readers from
// dacampsss's PR #368 (Optiscaler-Venom telemetry).

#include "overlay_telemetry.h"

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

namespace OverlayTelemetry::Parsers
{

// The mapped bytes of one block
struct View
{
    const uint8_t* base = nullptr;
    size_t size = 0;

    // A T at `offset`, or null when any of it lies outside the view
    template <typename T> const T* At(size_t offset) const
    {
        if (base == nullptr || offset > size || sizeof(T) > size - offset)
            return nullptr;

        return reinterpret_cast<const T*>(base + offset);
    }
};

// `needle` inside a fixed-size text field, case-insensitive, reading no further than the field
inline bool FieldContains(const char* field, size_t fieldSize, const char* needle)
{
    if (field == nullptr || needle == nullptr || *needle == '\0')
        return false;

    const size_t length = strnlen(field, fieldSize);
    const size_t needleLength = std::strlen(needle);

    for (size_t start = 0; start + needleLength <= length; ++start)
    {
        size_t i = 0;
        while (i < needleLength &&
               std::tolower((unsigned char) field[start + i]) == std::tolower((unsigned char) needle[i]))
            ++i;

        if (i == needleLength)
            return true;
    }

    return false;
}

// The whole field equals `text`, case-insensitive
inline bool FieldEquals(const char* field, size_t fieldSize, const char* text)
{
    const size_t length = strnlen(field, fieldSize);
    return length == std::strlen(text) && FieldContains(field, fieldSize, text);
}

template <size_t N> bool Contains(const char (&field)[N], const char* needle)
{
    return FieldContains(field, N, needle);
}

template <size_t N> bool Equals(const char (&field)[N], const char* text) { return FieldEquals(field, N, text); }

// The hottest of a CPU's readings, its cores, CCDs or AMD's Tctl
inline void KeepHottest(std::optional<double>& hottest, double value)
{
    if (value > 0.0 && value < 150.0 && (!hottest.has_value() || value > hottest.value()))
        hottest = value;
}

// The packed blocks align their scalars to bytes, not to their natural alignment, so a field is copied out rather
// than dereferenced (a misaligned load is undefined behavior that sanitizers flag).
template <typename T> inline T Load(const T* p)
{
    T value {};
    std::memcpy(&value, p, sizeof(T));
    return value;
}

#pragma pack(push, 1)
struct HWiNFOHeader
{
    uint32_t signature;
    uint32_t version;
    uint32_t revision;
    int64_t pollTime;
    uint32_t sensorOffset;
    uint32_t sensorElementSize;
    uint32_t sensorElementCount;
    uint32_t readingOffset;
    uint32_t readingElementSize;
    uint32_t readingElementCount;
};

struct HWiNFOReadingPrefix
{
    uint32_t readingType; // 1=Temp, 2=Volt, 3=Fan, 4=Current, 5=Power, 6=Clock, 7=Usage
    uint32_t sensorIndex;
    uint32_t readingId;
    char labelOrig[128];
    char labelUser[128];
    char unit[16];
    double value;
};

struct HWiNFOSensorPrefix
{
    uint32_t sensorId;
    uint32_t sensorInstance;
    char nameOrig[128];
    char nameUser[128];
};

struct MAHMHeader
{
    uint32_t signature;
    uint32_t version;
    uint32_t headerSize;
    uint32_t entryCount;
    uint32_t entrySize;
    int32_t time;
};

struct MAHMEntry
{
    char srcName[260];
    char srcUnits[260];
    char localizedSrcName[260];
    char localizedSrcUnits[260];
    char recommendedFormat[260];
    float data;
    float minLimit;
    float maxLimit;
    uint32_t flags;
    uint32_t gpu;
    uint32_t srcId;
};
#pragma pack(pop)

constexpr uint32_t kHwInfoSignature = 0x53695748u; // 'HWiS'; 'DEAD' once HWiNFO closed or its shared memory went off
constexpr uint32_t kMahmSignature = 0x4D41484Du;   // 'MAHM' as the Afterburner SDK writes it; 0xDEAD once it closed

struct Found
{
    bool cpu = false;
    bool gpu = false;
};

// A missing sensor for the requested GPU is not permission to use the desktop GPU's readings.
inline Found ParseHwInfo(const View& view, GpuMetrics* gpu, CpuMetrics* cpu, const char* gpuName)
{
    Found found;
    const auto* mapped = view.At<HWiNFOHeader>(0);

    if (mapped == nullptr)
        return found;

    // One copy, checked once: the other process may change its header while this reads (a count or size changed after
    // the check could make the loops run for billions of steps)
    HWiNFOHeader header;
    std::memcpy(&header, mapped, sizeof(header));
    const HWiNFOHeader* hdr = &header;

    if (hdr->signature != kHwInfoSignature || hdr->readingElementSize < sizeof(HWiNFOReadingPrefix) ||
        hdr->readingElementCount > 16384 || hdr->sensorElementSize < sizeof(HWiNFOSensorPrefix) ||
        hdr->sensorElementCount > 1024)
    {
        return found;
    }

    auto sensor = [&](uint32_t index) -> const HWiNFOSensorPrefix*
    {
        if (index >= hdr->sensorElementCount)
            return nullptr;

        return view.At<HWiNFOSensorPrefix>((size_t) hdr->sensorOffset + (size_t) index * hdr->sensorElementSize);
    };

    auto sensorIsGpu = [&](uint32_t index)
    {
        const auto* s = sensor(index);
        if (!s || !gpuName || !*gpuName)
            return false;

        // HWiNFO can end "GPU [#n]: <model>" with a colon. Never accept a partial SKU.
        const auto& name = s->nameOrig;
        size_t length = strnlen(name, sizeof(name));
        if (length == sizeof(name))
            return false;
        while (length && name[length - 1] == ' ')
            --length;
        if (length && name[length - 1] == ':')
            --length;
        const size_t model = std::strlen(gpuName);
        if (model > length)
            return false;
        const size_t start = length - model;
        return (start == 0 || (start >= 2 && name[start - 2] == ':' && name[start - 1] == ' ')) &&
               FieldEquals(name + start, model, gpuName);
    };

    for (uint32_t i = 0; i < hdr->readingElementCount; ++i)
    {
        const auto* r =
            view.At<HWiNFOReadingPrefix>((size_t) hdr->readingOffset + (size_t) i * hdr->readingElementSize);

        // The rest of the table lies outside the view: a cut short or changing block
        if (r == nullptr)
            break;

        const double readingValue = Load(&r->value);

        if (!std::isfinite(readingValue) || readingValue <= 0.0)
            continue;

        const auto& label = r->labelOrig;

        if (cpu != nullptr)
        {
            const bool temp = r->readingType == 1 && !Contains(label, "Distance");

            // AMD's Tctl/Tdie and CCDs, Intel's package and hottest core
            if (temp && (Contains(label, "CPU (Tctl") || Contains(label, "CCD") || Contains(label, "Core Max")))
            {
                KeepHottest(cpu->hotspotC, readingValue);
                found.cpu = true;
            }

            if (temp && !cpu->tempC.has_value() &&
                (Contains(label, "CPU (Tctl/Tdie)") || Contains(label, "CPU Die") || Contains(label, "CPU Package")))
            {
                if (readingValue < 150.0)
                {
                    cpu->tempC = readingValue;
                    found.cpu = true;
                }
            }
        }

        if (gpu != nullptr && sensorIsGpu(r->sensorIndex))
        {
            if (r->readingType == 1 && !gpu->hotspotC.has_value() && Contains(label, "GPU") &&
                (Contains(label, "Hot Spot") || Contains(label, "Hotspot")) && readingValue < 150.0)
            {
                gpu->hotspotC = readingValue;
                found.gpu = true;
            }
            else if (r->readingType == 1 && !gpu->tempC.has_value() &&
                     (Contains(label, "GPU Temperature") || Contains(label, "GPU Temp")) && readingValue < 150.0)
            {
                gpu->tempC = readingValue;
                found.gpu = true;
            }
            else if (r->readingType == 5 && !gpu->powerW.has_value() &&
                     (Contains(label, "GPU Power") || Contains(label, "Total Board Power") ||
                      Contains(label, "GPU ASIC Power")))
            {
                gpu->powerW = readingValue;
            }
        }
    }

    return found;
}

// MSI Afterburner's hardware monitoring block (MAHM). Its CPU readings need them shown in its monitoring settings.
inline Found ParseAfterburner(const View& view, GpuMetrics* gpu, CpuMetrics* cpu)
{
    // MONITORING_SOURCE_ID_* of the MSI Afterburner SDK
    constexpr uint32_t srcGpuTemperature = 0x00;
    constexpr uint32_t srcGpuPower = 0x60;
    constexpr uint32_t srcCpuTemperature = 0x80;

    Found found;
    const auto* mapped = view.At<MAHMHeader>(0);

    if (mapped == nullptr)
        return found;

    // One copy, checked once (as ParseHwInfo)
    MAHMHeader header;
    std::memcpy(&header, mapped, sizeof(header));
    const MAHMHeader* hdr = &header;

    if (hdr->signature != kMahmSignature || hdr->headerSize < sizeof(MAHMHeader) ||
        hdr->entrySize < sizeof(MAHMEntry) || hdr->entryCount > 512)
    {
        return found;
    }

    for (uint32_t i = 0; i < hdr->entryCount; ++i)
    {
        const auto* e = view.At<MAHMEntry>((size_t) hdr->headerSize + (size_t) i * hdr->entrySize);

        if (e == nullptr)
            break;

        const float entryData = Load(&e->data);

        if (!std::isfinite(entryData) || entryData <= 0.0f || entryData >= 1.0e10f)
            continue;

        if (gpu != nullptr && (e->gpu == 0 || e->gpu == 0xFFFFFFFFu))
        {
            // Not a source of its own, the hot spot is told by its name
            if (!gpu->hotspotC.has_value() && (Contains(e->srcName, "hot spot") || Contains(e->srcName, "hotspot")) &&
                entryData < 150.0f)
            {
                gpu->hotspotC = entryData;
                found.gpu = true;
            }
            else if (e->srcId == srcGpuTemperature && !gpu->tempC.has_value() && entryData < 150.0f)
            {
                gpu->tempC = entryData;
                found.gpu = true;
            }
            else if (e->srcId == srcGpuPower && !gpu->powerW.has_value() &&
                     Equals(e->srcUnits, "W")) // Else it's percents of the power limit
            {
                gpu->powerW = entryData;
            }
        }

        if (cpu != nullptr)
        {
            // "CPU temperature" and one per core
            if (e->srcId == srcCpuTemperature && e->gpu == 0xFFFFFFFFu)
            {
                KeepHottest(cpu->hotspotC, entryData);

                if (!cpu->tempC.has_value() && Equals(e->srcName, "CPU temperature") && entryData < 150.0f)
                    cpu->tempC = entryData;

                found.cpu = true;
            }
        }
    }

    // Only the cores' temperatures shown
    if (cpu != nullptr && !cpu->tempC.has_value() && cpu->hotspotC.has_value())
        cpu->tempC = cpu->hotspotC;

    return found;
}

} // namespace OverlayTelemetry::Parsers