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

class GpuMonitor {
public:
    GpuMonitor() = default;
    ~GpuMonitor();

    // Lazy-loads pdh.dll on first call. Returns normalized GPU usage in [0.0, 1.0].
    float SampleUsage();

private:
    bool Init();
    bool initialized_ = false;
    bool failed_ = false;
    void* pdhModule_ = nullptr;
    void* query_ = nullptr;
    void* counter_ = nullptr;
};

class FanMonitor {
public:
    // Returns normalized fan speed in [0.0, 1.0] (0.0 if unavailable).
    float SampleUsage();
};

} // namespace cpu_cat
