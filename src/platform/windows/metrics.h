#pragma once

#include <cstdint>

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

    // Aggregates valid counter instances into outSum and outMax. Returns false if unavailable.
    bool SampleStats(double& outSum, double& outMax);

private:
    bool Init();
    const wchar_t* counterPath_ = nullptr;
    bool initialized_ = false;
    bool failed_ = false;
    void* pdhModule_ = nullptr;
    void* query_ = nullptr;
    void* counter_ = nullptr;
    void* buffer_ = nullptr;
    uint32_t bufferSize_ = 0;
};

class GpuMonitor {
public:
    GpuMonitor();
    // Returns normalized GPU usage in [0.0, 1.0].
    float SampleUsage();

private:
    PdhWildcardCounter counter_;
};

class FanMonitor {
public:
    FanMonitor();
    // Returns normalized fan/thermal load in [0.0, 1.0].
    float SampleUsage();

private:
    PdhWildcardCounter thermalCounter_;
};

} // namespace cpu_cat
