#include "platform/macos/metrics.h"

#import <Foundation/Foundation.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <mach/processor_info.h>

#include <algorithm>

namespace cpu_cat {

namespace {

bool ReadCpuTicks(uint64_t& outIdle, uint64_t& outTotal) {
    natural_t numCPUs = 0;
    processor_info_array_t cpuInfo = nullptr;
    mach_msg_type_number_t numCpuInfo = 0;

    kern_return_t err = host_processor_info(
        mach_host_self(), PROCESSOR_CPU_LOAD_INFO, &numCPUs, &cpuInfo, &numCpuInfo);
    if (err != KERN_SUCCESS || !cpuInfo) {
        return false;
    }

    uint64_t idle = 0;
    uint64_t total = 0;
    for (natural_t i = 0; i < numCPUs; ++i) {
        const auto* ticks = reinterpret_cast<const integer_t*>(cpuInfo) + CPU_STATE_MAX * i;
        const uint64_t user = static_cast<uint64_t>(ticks[CPU_STATE_USER]);
        const uint64_t sys = static_cast<uint64_t>(ticks[CPU_STATE_SYSTEM]);
        const uint64_t nice = static_cast<uint64_t>(ticks[CPU_STATE_NICE]);
        const uint64_t idl = static_cast<uint64_t>(ticks[CPU_STATE_IDLE]);
        idle += idl;
        total += user + sys + nice + idl;
    }

    vm_deallocate(mach_task_self(),
                  reinterpret_cast<vm_address_t>(cpuInfo),
                  numCpuInfo * sizeof(integer_t));

    outIdle = idle;
    outTotal = total;
    return true;
}

} // namespace

CpuMonitor::CpuMonitor() {
    ReadCpuTicks(prevIdle_, prevTotal_);
}

float CpuMonitor::SampleUsage() {
    uint64_t curIdle = 0;
    uint64_t curTotal = 0;
    if (!ReadCpuTicks(curIdle, curTotal)) {
        return 0.0f;
    }

    const uint64_t idleDiff = curIdle - prevIdle_;
    const uint64_t totalDiff = curTotal - prevTotal_;
    prevIdle_ = curIdle;
    prevTotal_ = curTotal;

    if (totalDiff == 0) {
        return 0.0f;
    }

    const uint64_t busy = totalDiff - idleDiff;
    const float usage = static_cast<float>(busy) / static_cast<float>(totalDiff);
    return std::max(0.0f, std::min(1.0f, usage));
}

float GpuMonitor::SampleUsage() {
    CFMutableDictionaryRef matchDict = IOServiceMatching("IOAccelerator");
    if (!matchDict) return 0.0f;

    io_iterator_t iterator = 0;
    if (IOServiceGetMatchingServices(0, matchDict, &iterator) != KERN_SUCCESS) {
        return 0.0f;
    }

    float maxUtil = 0.0f;
    io_registry_entry_t entry = 0;
    while ((entry = IOIteratorNext(iterator)) != 0) {
        CFTypeRef stats = IORegistryEntryCreateCFProperty(
            entry, CFSTR("PerformanceStatistics"), kCFAllocatorDefault, 0);
        if (stats && CFGetTypeID(stats) == CFDictionaryGetTypeID()) {
            NSDictionary* dict = (__bridge NSDictionary*)stats;
            NSNumber* util = dict[@"Device Utilization %"];
            if (!util) util = dict[@"GPU Activity(%)"];
            if (util) {
                maxUtil = std::max(maxUtil, util.floatValue / 100.0f);
            }
        }
        if (stats) CFRelease(stats);
        IOObjectRelease(entry);
    }
    IOObjectRelease(iterator);

    return std::max(0.0f, std::min(1.0f, maxUtil));
}

float FanMonitor::SampleUsage() {
    // Use macOS thermal pressure state as a safe user-mode fan/cooling demand indicator
    switch ([NSProcessInfo processInfo].thermalState) {
    case NSProcessInfoThermalStateNominal:
        return 0.0f;
    case NSProcessInfoThermalStateFair:
        return 0.35f;
    case NSProcessInfoThermalStateSerious:
        return 0.70f;
    case NSProcessInfoThermalStateCritical:
        return 1.0f;
    }
    return 0.0f;
}

} // namespace cpu_cat
