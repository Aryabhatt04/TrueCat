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

struct PDH_FMT_COUNTERVALUE_ITEM_W {
    LPWSTR szName;
    PDH_FMT_COUNTERVALUE_DOUBLE FmtValue;
};

using PdhOpenQueryWFn = LONG(WINAPI*)(LPCWSTR, DWORD_PTR, PDH_HQUERY*);
using PdhAddEnglishCounterWFn = LONG(WINAPI*)(PDH_HQUERY, LPCWSTR, DWORD_PTR, PDH_HCOUNTER*);
using PdhCollectQueryDataFn = LONG(WINAPI*)(PDH_HQUERY);
using PdhGetFormattedCounterArrayWFn = LONG(WINAPI*)(PDH_HCOUNTER, DWORD, LPDWORD, LPDWORD, PDH_FMT_COUNTERVALUE_ITEM_W*);
using PdhCloseQueryFn = LONG(WINAPI*)(PDH_HQUERY);

constexpr DWORD kPdhFmtDouble = 0x00000200;
constexpr LONG kPdhMoreData = static_cast<LONG>(0x800007D2);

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

PdhWildcardCounter::PdhWildcardCounter(const wchar_t* counterPath)
    : counterPath_(counterPath) {}

PdhWildcardCounter::~PdhWildcardCounter() {
    if (query_ && pdhModule_) {
        auto closeFn = reinterpret_cast<PdhCloseQueryFn>(
            GetProcAddress(static_cast<HMODULE>(pdhModule_), "PdhCloseQuery"));
        if (closeFn) closeFn(query_);
    }
    if (pdhModule_) {
        FreeLibrary(static_cast<HMODULE>(pdhModule_));
    }
}

bool PdhWildcardCounter::Init() {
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
        addFn(query_, counterPath_, 0, &counter_) != 0) {
        failed_ = true;
        return false;
    }

    collectFn(query_);
    initialized_ = true;
    return true;
}

bool PdhWildcardCounter::SampleAll(std::vector<double>& outValues) {
    outValues.clear();
    if (!Init()) return false;

    HMODULE mod = static_cast<HMODULE>(pdhModule_);
    auto collectFn = reinterpret_cast<PdhCollectQueryDataFn>(GetProcAddress(mod, "PdhCollectQueryData"));
    auto arrayFn = reinterpret_cast<PdhGetFormattedCounterArrayWFn>(
        GetProcAddress(mod, "PdhGetFormattedCounterArrayW"));
    if (!collectFn || !arrayFn) return false;

    if (collectFn(query_) != 0) return false;

    DWORD bufSize = static_cast<DWORD>(buffer_.size());
    DWORD itemCount = 0;

    LONG status = arrayFn(
        counter_, kPdhFmtDouble, &bufSize, &itemCount,
        bufSize > 0 ? reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_.data()) : nullptr);

    if (status == kPdhMoreData && bufSize > 0) {
        buffer_.resize(bufSize);
        itemCount = 0;
        status = arrayFn(
            counter_, kPdhFmtDouble, &bufSize, &itemCount,
            reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_.data()));
    }

    if (status != 0 || itemCount == 0) return false;

    const auto* items = reinterpret_cast<const PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_.data());
    outValues.reserve(itemCount);
    for (DWORD i = 0; i < itemCount; ++i) {
        // PDH_CSTATUS_VALID_DATA (0) or PDH_CSTATUS_NEW_DATA (1)
        if (items[i].FmtValue.CStatus <= 1) {
            outValues.push_back(items[i].FmtValue.doubleValue);
        }
    }
    return !outValues.empty();
}

GpuMonitor::GpuMonitor()
    : counter_(L"\\GPU Engine(*)\\Utilization Percentage") {}

float GpuMonitor::SampleUsage() {
    if (!counter_.SampleAll(values_)) return 0.0f;

    double total = 0.0;
    for (double v : values_) {
        if (v > 0.0) total += v;
    }
    const float usage = static_cast<float>(total / 100.0);
    return std::max(0.0f, std::min(1.0f, usage));
}

FanMonitor::FanMonitor()
    : thermalCounter_(L"\\Thermal Zone Information(*)\\Temperature") {}

float FanMonitor::SampleUsage() {
    // Windows doesn't expose laptop fan RPM in user mode; fall back to CPU/chassis thermal zones
    if (!thermalCounter_.SampleAll(values_)) return 0.0f;

    double maxKelvin = 0.0;
    for (double k : values_) {
        if (k > maxKelvin) maxKelvin = k;
    }
    if (maxKelvin <= 0.0) return 0.0f;

    // Map 40C..90C -> 0.0..1.0 (resting below 40C, sprinting at 90C+)
    const double celsius = maxKelvin - 273.15;
    const float load = static_cast<float>((celsius - 40.0) / 50.0);
    return std::max(0.0f, std::min(1.0f, load));
}

} // namespace cpu_cat
