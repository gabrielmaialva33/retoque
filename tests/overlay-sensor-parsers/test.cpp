#include "pch.h"

// Host test for retoque/menu/overlay_sensor_parsers.h: the HWiNFO64 and MSI Afterburner shared-memory parsers on
// good, cut short and hostile blocks. Unlike the Windows smoke test this was ported from, there are no guard pages:
// the parser's own View checks bound every read, and AddressSanitizer catches anything that escapes a std::vector.
#include "menu/overlay_sensor_parsers.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace OverlayTelemetry;
using namespace OverlayTelemetry::Parsers;

static int failures = 0;

static void Check(bool ok, const char* what)
{
    if (!ok)
    {
        std::printf("FAIL: %s\n", what);
        failures++;
    }
}

template <typename T> static void Put(std::vector<uint8_t>& bytes, size_t offset, const T& value)
{
    if (bytes.size() < offset + sizeof(T))
        bytes.resize(offset + sizeof(T));
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
}

static void Text(char* field, size_t size, const char* text)
{
    std::memset(field, 0, size);
    std::strncpy(field, text, size - 1);
}

// A HWiNFO block: sensors then readings
struct HwInfoBuilder
{
    std::vector<HWiNFOSensorPrefix> sensors;
    std::vector<HWiNFOReadingPrefix> readings;

    uint32_t Sensor(const char* name)
    {
        HWiNFOSensorPrefix s {};
        Text(s.nameOrig, sizeof(s.nameOrig), name);
        sensors.push_back(s);
        return (uint32_t) sensors.size() - 1;
    }

    void Reading(uint32_t sensor, uint32_t type, const char* label, double value, const char* unit = "")
    {
        HWiNFOReadingPrefix r {};
        r.readingType = type;
        r.sensorIndex = sensor;
        Text(r.labelOrig, sizeof(r.labelOrig), label);
        Text(r.unit, sizeof(r.unit), unit);
        r.value = value;
        readings.push_back(r);
    }

    std::vector<uint8_t> Bytes() const
    {
        std::vector<uint8_t> bytes;
        HWiNFOHeader h {};
        h.signature = kHwInfoSignature;
        h.sensorOffset = sizeof(HWiNFOHeader);
        h.sensorElementSize = sizeof(HWiNFOSensorPrefix);
        h.sensorElementCount = (uint32_t) sensors.size();
        h.readingOffset = h.sensorOffset + h.sensorElementCount * h.sensorElementSize;
        h.readingElementSize = sizeof(HWiNFOReadingPrefix);
        h.readingElementCount = (uint32_t) readings.size();
        Put(bytes, 0, h);
        for (size_t i = 0; i < sensors.size(); ++i)
            Put(bytes, h.sensorOffset + i * h.sensorElementSize, sensors[i]);
        for (size_t i = 0; i < readings.size(); ++i)
            Put(bytes, h.readingOffset + i * h.readingElementSize, readings[i]);
        return bytes;
    }
};

static HWiNFOHeader* HeaderOf(std::vector<uint8_t>& bytes) { return reinterpret_cast<HWiNFOHeader*>(bytes.data()); }

static View ViewOf(const std::vector<uint8_t>& bytes, size_t size = SIZE_MAX)
{
    return { bytes.data(), size == SIZE_MAX ? bytes.size() : size };
}

static void TestGpuSelection()
{
    struct Adapter
    {
        unsigned luid = 0, vendorId = 0, deviceId = 0;
        bool softwareAdapter = false;
    };
    std::vector<Adapter> gpus { { 1, 0x1002, 0x163f }, { 2, 0x1414, 1, true } };
    auto select = [&](unsigned id)
    { return detail::SelectSensorTarget(gpus, id != 0, [id](const Adapter& gpu) { return gpu.luid == id; }); };
    Check(select(0).gpu.luid == 1 && select(0).onlyGpu, "a lone hardware GPU does not need a D3D device");
    Check(!select(2).gpu.vendorId && !select(9).gpu.vendorId, "no fallback on software or unknown LUID");
    gpus.push_back({ 3, 0x10de, 0x2504 });
    Check(!select(0).gpu.vendorId, "multiple GPUs need a render identity");
    const auto hybrid = select(3);
    Check(hybrid.gpu.luid == 3 && !hybrid.onlyGpu && hybrid.onlyVendor && hybrid.uniqueModel,
          "a vendor-specific single-device sensor is not a system-wide GPU zero");
    gpus.push_back({ 4, 0x1002, 0x744c });
    Check(!select(4).onlyVendor && select(4).uniqueModel, "AMD dGPU and APU have separate PCI models");
    gpus.push_back({ 5, 0x10de, 0x2504 });
    Check(!select(5).uniqueModel && !select(5).onlyVendor && select(5).gpu.luid == 5,
          "identical cards need an exact adapter match");
}

static void TestHwInfo()
{
    HwInfoBuilder b;
    const uint32_t cpu = b.Sensor("CPU [#0]: AMD Ryzen 7 7800X3D");
    const uint32_t igpu = b.Sensor("GPU [#1]: AMD Radeon(TM) Graphics");
    const uint32_t dgpu = b.Sensor("GPU [#0]: NVIDIA GeForce RTX 5070 Ti");
    b.Reading(cpu, 1, "CPU (Tctl/Tdie)", 71.5);
    b.Reading(cpu, 1, "CPU CCD1 (Tdie)", 74.0);
    b.Reading(cpu, 5, "CPU Package Power", 88.0);
    b.Reading(igpu, 1, "GPU Temperature", 40.0); // the iGPU's: not taken
    b.Reading(dgpu, 1, "GPU Temperature", 62.0);
    b.Reading(dgpu, 1, "GPU Hot Spot Temperature", 75.0);
    b.Reading(dgpu, 5, "GPU Power", 250.0);
    b.Reading(dgpu, 6, "GPU Clock", 2850.0);
    b.Reading(dgpu, 1, "GPU Temp NaN", std::nan(""));
    b.Reading(dgpu, 1, "GPU Temp negative", -5.0);

    {
        const auto bytes = b.Bytes();
        GpuMetrics g;
        CpuMetrics c;
        const auto found = ParseHwInfo(ViewOf(bytes), &g, &c, "NVIDIA GeForce RTX 5070 Ti");
        Check(found.cpu && found.gpu, "HWiNFO: CPU and GPU found");
        Check(c.tempC == 71.5, "HWiNFO: CPU Tctl/Tdie");
        Check(c.hotspotC == 74.0, "HWiNFO: CPU hottest CCD");
        Check(g.tempC == 62.0, "HWiNFO: the named GPU's temperature, not the iGPU's");
        Check(g.hotspotC == 75.0, "HWiNFO: GPU hot spot");
        Check(g.powerW == 250.0, "HWiNFO: GPU power");
    }

    {
        const auto bytes = b.Bytes();
        GpuMetrics g;
        CpuMetrics c;
        const auto found = ParseHwInfo(ViewOf(bytes), &g, &c, "Intel Arc A770");
        Check(!found.gpu && !g.hasAny(), "HWiNFO: a missing GPU must not inherit another adapter's sensors");
        Check(found.cpu && c.tempC == 71.5, "HWiNFO: an absent GPU does not hide CPU readings");
        ParseHwInfo(ViewOf(bytes), &g, nullptr, "NVIDIA GeForce RTX 5070");
        Check(!g.hasAny(), "HWiNFO: a 5070 Ti is not a 5070");
    }

    for (const char* name : { "GPU [#2]: NVIDIA GeForce RTX 5070 Ti:", "GPU [#2]: NVIDIA GeForce RTX 5070 Ti:  " })
    {
        HwInfoBuilder tagged;
        tagged.Reading(tagged.Sensor(name), 1, "GPU Temperature", 58.0);
        const auto bytes = tagged.Bytes();
        GpuMetrics g;
        ParseHwInfo(ViewOf(bytes), &g, nullptr, "NVIDIA GeForce RTX 5070");
        Check(!g.hasAny(), "HWiNFO: a final colon must not loosen the SKU match");
        ParseHwInfo(ViewOf(bytes), &g, nullptr, "NVIDIA GeForce RTX 5070 Ti");
        Check(g.tempC == 58.0, "HWiNFO: a model field may have a trailing colon and padding");
    }

    {
        HwInfoBuilder truncated;
        truncated.Reading(truncated.Sensor("GPU [#0]: NVIDIA GeForce RTX 5070"), 1, "GPU Temperature", 64.0);
        auto& field = truncated.sensors.front().nameOrig;
        const size_t length = std::strlen(field);
        std::memset(field + length, ' ', sizeof(field) - length);
        GpuMetrics g;
        ParseHwInfo(ViewOf(truncated.Bytes()), &g, nullptr, "NVIDIA GeForce RTX 5070");
        Check(!g.hasAny(), "HWiNFO: do not infer a complete SKU from an unterminated sensor field");
    }

    // Cut short: the header claims more readings than the view holds
    {
        auto bytes = b.Bytes();
        bytes.resize(bytes.size() - sizeof(HWiNFOReadingPrefix) / 2);
        GpuMetrics g;
        CpuMetrics c;
        ParseHwInfo(ViewOf(bytes), &g, &c, "NVIDIA GeForce RTX 5070 Ti");
        Check(c.tempC == 71.5, "HWiNFO cut short: the readings inside the view still read");
    }

    // Offsets far outside the view
    {
        auto bytes = b.Bytes();
        HeaderOf(bytes)->readingOffset = 0xFFFFFF00u;
        HeaderOf(bytes)->sensorOffset = 0x7FFFFFF0u;
        GpuMetrics g;
        CpuMetrics c;
        const auto found = ParseHwInfo(ViewOf(bytes), &g, &c, "NVIDIA GeForce RTX 5070 Ti");
        Check(!found.cpu && !found.gpu && !c.hasAny() && !g.hasAny(), "HWiNFO: offsets outside the view read nothing");
    }

    // Element size huge (index * size beyond 32 bits)
    {
        auto bytes = b.Bytes();
        HeaderOf(bytes)->readingElementSize = 0xFFFFFFF0u;
        GpuMetrics g;
        CpuMetrics c;
        ParseHwInfo(ViewOf(bytes), &g, &c, "x");
        Check(true, "HWiNFO: huge element size does not crash");
    }

    // A sensor index from the reading that is out of range
    {
        HwInfoBuilder bad;
        bad.Sensor("GPU [#0]: NVIDIA GeForce RTX 5070 Ti");
        bad.Reading(999, 1, "GPU Temperature", 50.0);
        const auto bytes = bad.Bytes();
        GpuMetrics g;
        ParseHwInfo(ViewOf(bytes), &g, nullptr, "NVIDIA GeForce RTX 5070 Ti");
        Check(!g.tempC.has_value(), "HWiNFO: a reading of an unknown sensor is not the named GPU's");
    }

    // Wrong signature, and views shorter than the header
    {
        auto bytes = b.Bytes();
        HeaderOf(bytes)->signature = 0x44414544u; // 'DEAD'
        CpuMetrics c;
        Check(!ParseHwInfo(ViewOf(bytes), nullptr, &c, nullptr).cpu && !c.hasAny(), "HWiNFO: DEAD block is not read");

        const auto full = b.Bytes();
        for (size_t size : { size_t(0), size_t(1), sizeof(HWiNFOHeader) - 1 })
        {
            CpuMetrics c2;
            ParseHwInfo(ViewOf(full, size), nullptr, &c2, nullptr);
            Check(!c2.hasAny(), "HWiNFO: a view shorter than the header reads nothing");
        }
    }

    // A label filling its whole field with no NUL, followed by text that would match: not read across the field
    {
        HwInfoBuilder unterminated;
        const uint32_t s = unterminated.Sensor("CPU");
        unterminated.Reading(s, 1, "x", 55.0);
        auto bytes = unterminated.Bytes();
        auto* r = reinterpret_cast<HWiNFOReadingPrefix*>(bytes.data() + HeaderOf(bytes)->readingOffset);
        std::memset(r->labelOrig, 'A', sizeof(r->labelOrig));
        Text(r->labelUser, sizeof(r->labelUser), "CPU Package");
        CpuMetrics c;
        ParseHwInfo(ViewOf(bytes), nullptr, &c, nullptr);
        Check(!c.tempC.has_value(), "HWiNFO: an unterminated label is not matched across its field");
    }

    // The last label running into the view's end: read within its field only
    {
        HwInfoBuilder last;
        const uint32_t s = last.Sensor("CPU");
        last.Reading(s, 1, "CPU Package", 60.0);
        auto bytes = last.Bytes();
        bytes.resize(bytes.size() - 1); // the value's last byte cut: the reading no longer fits
        CpuMetrics c;
        ParseHwInfo(ViewOf(bytes), nullptr, &c, nullptr);
        Check(!c.tempC.has_value(), "HWiNFO: a reading cut by the view's end is not read");
    }

    // Implausible temperatures are not taken
    {
        HwInfoBuilder hot;
        const uint32_t s = hot.Sensor("CPU");
        hot.Reading(s, 1, "CPU Package", 400.0);
        const auto bytes = hot.Bytes();
        CpuMetrics c;
        ParseHwInfo(ViewOf(bytes), nullptr, &c, nullptr);
        Check(!c.tempC.has_value(), "HWiNFO: 400 C is not a temperature");
    }
}

static std::vector<uint8_t> MahmBytes(const std::vector<MAHMEntry>& entries, uint32_t headerSize = sizeof(MAHMHeader))
{
    std::vector<uint8_t> bytes;
    MAHMHeader h {};
    h.signature = kMahmSignature;
    h.headerSize = headerSize;
    h.entryCount = (uint32_t) entries.size();
    h.entrySize = sizeof(MAHMEntry);
    Put(bytes, 0, h);
    for (size_t i = 0; i < entries.size(); ++i)
        Put(bytes, headerSize + i * sizeof(MAHMEntry), entries[i]);
    return bytes;
}

static MAHMEntry Entry(const char* name, const char* units, float value, uint32_t srcId, uint32_t gpu)
{
    MAHMEntry e {};
    Text(e.srcName, sizeof(e.srcName), name);
    Text(e.srcUnits, sizeof(e.srcUnits), units);
    e.data = value;
    e.srcId = srcId;
    e.gpu = gpu;
    return e;
}

static void TestAfterburner()
{
    const std::vector<MAHMEntry> entries = {
        Entry("GPU temperature", "C", 61.0f, 0x00, 0),
        Entry("GPU hot spot temperature", "C", 73.0f, 0x00, 0),
        Entry("Power", "%", 80.0f, 0x60, 0),  // percents of the limit: not watts
        Entry("Power", "W", 245.0f, 0x60, 0), // watts
        Entry("CPU temperature", "C", 70.0f, 0x80, 0xFFFFFFFFu),
        Entry("CPU1 temperature", "C", 76.0f, 0x80, 0xFFFFFFFFu),
    };

    {
        const auto bytes = MahmBytes(entries);
        GpuMetrics g;
        CpuMetrics c;
        const auto found = ParseAfterburner(ViewOf(bytes), &g, &c);
        Check(found.gpu && found.cpu, "Afterburner: GPU and CPU found");
        Check(g.hotspotC == 73.0, "Afterburner: hot spot by name");
        Check(g.tempC == 61.0, "Afterburner: GPU temperature");
        Check(g.powerW == 245.0, "Afterburner: watts, not percents");
        Check(c.tempC == 70.0 && c.hotspotC == 76.0, "Afterburner: CPU temperature and hottest core");
    }

    // A header size smaller than the header, and one past the view
    {
        auto bytes = MahmBytes(entries);
        reinterpret_cast<MAHMHeader*>(bytes.data())->headerSize = 4;
        GpuMetrics g;
        Check(!ParseAfterburner(ViewOf(bytes), &g, nullptr).gpu && !g.hasAny(), "Afterburner: header size < header");

        reinterpret_cast<MAHMHeader*>(bytes.data())->headerSize = 0x7FFFFFFFu;
        GpuMetrics g2;
        ParseAfterburner(ViewOf(bytes), &g2, nullptr);
        Check(!g2.hasAny(), "Afterburner: entries past the view read nothing");
    }

    // More entries claimed than mapped
    {
        auto bytes = MahmBytes(entries);
        reinterpret_cast<MAHMHeader*>(bytes.data())->entryCount = 500;
        GpuMetrics g;
        ParseAfterburner(ViewOf(bytes), &g, nullptr);
        Check(g.tempC == 61.0, "Afterburner: entries inside the view read, the rest stop");
    }

    // Unterminated names and units
    {
        MAHMEntry e = Entry("x", "x", 50.0f, 0x60, 0);
        std::memset(e.srcUnits, 'W', sizeof(e.srcUnits));
        std::memset(e.srcName, 'h', sizeof(e.srcName));
        const auto bytes = MahmBytes({ e });
        GpuMetrics g;
        ParseAfterburner(ViewOf(bytes), &g, nullptr);
        Check(!g.powerW.has_value(), "Afterburner: units of 260 'W's are not \"W\"");
    }
}

static void TestFields()
{
    char field[8];
    std::memcpy(field, "ABCDEFGH", 8); // no NUL
    Check(FieldContains(field, 8, "fgh"), "FieldContains: case-insensitive at the end of a full field");
    Check(!FieldContains(field, 8, "GHI"), "FieldContains: not past the field");
    Check(!FieldContains(field, 8, ""), "FieldContains: empty needle");
    Check(FieldEquals(field, 8, "abcdefgh"), "FieldEquals: a full field");
    Check(!FieldEquals(field, 8, "abcdefg"), "FieldEquals: a prefix is not equal");

    View v { reinterpret_cast<const uint8_t*>(field), 8 };
    Check(v.At<uint32_t>(4) != nullptr, "View: last whole uint32");
    Check(v.At<uint32_t>(5) == nullptr, "View: a uint32 crossing the end");
    Check(v.At<uint8_t>(8) == nullptr, "View: at the end");
    Check(v.At<uint8_t>(SIZE_MAX) == nullptr, "View: huge offset");
    Check(View {}.At<uint8_t>(0) == nullptr, "View: no view");
}

int main()
{
    TestGpuSelection();
    TestFields();
    TestHwInfo();
    TestAfterburner();

    if (failures == 0)
        std::printf("overlay-sensor-parsers: PASS\n");

    return failures == 0 ? 0 : 1;
}