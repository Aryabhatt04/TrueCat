#include "platform/windows/metrics.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>

namespace cpu_cat {

namespace {

uint64_t FileTimeToUInt64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

// Minimal PDH types for lazy-loading pdh.dll without -lpdh
using PDH_HQUERY = void*;
using PDH_HCOUNTER = void*;

struct PDH_FMT_COUNTERVALUE_DOUBLE {
    DWORD CStatus;
    double doubleValue;
};

using PdhOpenQueryWFn = LONG(WINAPI*)(LPCWSTR, DWORD_PTR, PDH_HQUERY*);
using PdhAddEnglishCounterWFn = LONG(WINAPI*)(PDH_HQUERY, LPCWSTR, DWORD_PTR, PDH_HCOUNTER*);
using PdhCollectQueryDataFn = LONG(WINAPI*)(PDH_HQUERY);
using PdhGetFormattedCounterValueFn = LONG(WINAPI*)(PDH_HCOUNTER, DWORD, LPDWORD, PDH_FMT_COUNTERVALUE_DOUBLE*);
using PdhCloseQueryFn = LONG(WINAPI*)(PDH_HQUERY);

constexpr DWORD kPdhFmtDouble = 0x00000200;

} // namespace

CpuMonitor::CpuMonitor() {
    FILETIME idle{}, kernel{}, user{};
    if (GetSystemTimes(&idle, &kernel, &user)) {
        prevIdle_ = FileTimeToUInt64(idle);
        prevKernel_ = FileTimeToUInt64(kernel);
        prevUser_ = FileTimeToUInt64(user);
    }
}

float CpuMonitor::SampleUsage() {
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user)) {
        return 0.0f;
    }

    const uint64_t curIdle = FileTimeToUInt64(idle);
    const uint64_t curKernel = FileTimeToUInt64(kernel);
    const uint64_t curUser = FileTimeToUInt64(user);

    const uint64_t idleDiff = curIdle - prevIdle_;
    const uint64_t kernelDiff = curKernel - prevKernel_;
    const uint64_t userDiff = curUser - prevUser_;

    prevIdle_ = curIdle;
    prevKernel_ = curKernel;
    prevUser_ = curUser;

    const uint64_t total = kernelDiff + userDiff;
    if (total == 0) {
        return 0.0f;
    }

    const uint64_t busy = total - idleDiff;
    const float usage = static_cast<float>(busy) / static_cast<float>(total);
    return std::max(0.0f, std::min(1.0f, usage));
}

GpuMonitor::~GpuMonitor() {
    if (query_ && pdhModule_) {
        auto closeFn = reinterpret_cast<PdhCloseQueryFn>(
            GetProcAddress(static_cast<HMODULE>(pdhModule_), "PdhCloseQuery"));
        if (closeFn) closeFn(query_);
    }
    if (pdhModule_) {
        FreeLibrary(static_cast<HMODULE>(pdhModule_));
    }
}

bool GpuMonitor::Init() {
    if (initialized_) return true;
    if (failed_) return false;

    HMODULE mod = LoadLibraryW(L"pdh.dll");
    if (!mod) {
        failed_ = true;
        return false;
    }
    pdhModule_ = mod;

    auto openFn = reinterpret_cast<PdhOpenQueryWFn>(GetProcAddress(mod, "PdhOpenQueryW"));
    auto addFn = reinterpret_cast<PdhAddEnglishCounterWFn>(GetProcAddress(mod, "PdhAddEnglishCounterW"));
    auto collectFn = reinterpret_cast<PdhCollectQueryDataFn>(GetProcAddress(mod, "PdhCollectQueryData"));

    if (!openFn || !addFn || !collectFn) {
        failed_ = true;
        return false;
    }

    if (openFn(nullptr, 0, &query_) != 0 ||
        addFn(query_, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter_) != 0) {
        failed_ = true;
        return false;
    }

    collectFn(query_);
    initialized_ = true;
    return true;
}

float GpuMonitor::SampleUsage() {
    if (!Init()) return 0.0f;

    HMODULE mod = static_cast<HMODULE>(pdhModule_);
    auto collectFn = reinterpret_cast<PdhCollectQueryDataFn>(GetProcAddress(mod, "PdhCollectQueryData"));
    auto getFn = reinterpret_cast<PdhGetFormattedCounterValueFn>(GetProcAddress(mod, "PdhGetFormattedCounterValue"));
    if (!collectFn || !getFn) return 0.0f;

    if (collectFn(query_) != 0) return 0.0f;

    PDH_FMT_COUNTERVALUE_DOUBLE val{};
    if (getFn(counter_, kPdhFmtDouble, nullptr, &val) != 0) return 0.0f;

    const float usage = static_cast<float>(val.doubleValue / 100.0);
    return std::max(0.0f, std::min(1.0f, usage));
}

float FanMonitor::SampleUsage() {
    // Standard Windows user-mode APIs do not expose laptop fan RPM without vendor drivers.
    // Returns 0.0f as a safe fallback.
    return 0.0f;
}

} // namespace cpu_cat
