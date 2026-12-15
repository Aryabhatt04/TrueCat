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
    uint64_t prevTotal_ = 0;
};

class GpuMonitor {
public:
    // Returns normalized GPU usage in [0.0, 1.0].
    float SampleUsage();
};

class FanMonitor {
public:
    // Returns normalized thermal/fan load in [0.0, 1.0].
    float SampleUsage();
};

} // namespace cpu_cat
