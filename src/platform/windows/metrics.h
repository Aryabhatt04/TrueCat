#pragma once

#include <cstdint>
#include <vector>

namespace cpu_cat {

class CpuMonitor {
public:
    CpuMonitor();
    // Returns normalized CPU usage in [0.0, 1.0].
    float SampleUsage();

private:
    uint64_t prevIdle_ = 0;
    uint64_t prevKernel_ = 0;
    uint64_t prevUser_ = 0;
};

class PdhWildcardCounter {
public:
    explicit PdhWildcardCounter(const wchar_t* counterPath);
    ~PdhWildcardCounter();

    // Samples all matching counter instances into outValues. Returns false if unavailable.
    bool SampleAll(std::vector<double>& outValues);

private:
    bool Init();
    const wchar_t* counterPath_ = nullptr;
    bool initialized_ = false;
    bool failed_ = false;
    void* pdhModule_ = nullptr;
    void* query_ = nullptr;
    void* counter_ = nullptr;
    std::vector<uint8_t> buffer_;
};

class GpuMonitor {
public:
    GpuMonitor();
    // Returns normalized GPU usage in [0.0, 1.0].
    float SampleUsage();

private:
    PdhWildcardCounter counter_;
    std::vector<double> values_;
};

class FanMonitor {
public:
    FanMonitor();
    // Returns normalized fan/thermal load in [0.0, 1.0].
    float SampleUsage();

private:
    PdhWildcardCounter thermalCounter_;
    std::vector<double> values_;
};

} // namespace cpu_cat
