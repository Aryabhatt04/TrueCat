#include "platform/windows/metrics.h"

#define NOMINMAX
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
    if (buffer_) {
        HeapFree(GetProcessHeap(), 0, buffer_);
    }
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

bool PdhWildcardCounter::SampleStats(double& outSum, double& outMax) {
    outSum = 0.0;
    outMax = 0.0;
    if (!Init()) return false;

    HMODULE mod = static_cast<HMODULE>(pdhModule_);
    auto collectFn = reinterpret_cast<PdhCollectQueryDataFn>(GetProcAddress(mod, "PdhCollectQueryData"));
    auto arrayFn = reinterpret_cast<PdhGetFormattedCounterArrayWFn>(
        GetProcAddress(mod, "PdhGetFormattedCounterArrayW"));
    if (!collectFn || !arrayFn) return false;

    if (collectFn(query_) != 0) return false;

    DWORD bufSize = bufferSize_;
    DWORD itemCount = 0;

    LONG status = arrayFn(
        counter_, kPdhFmtDouble, &bufSize, &itemCount,
        static_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_));

    if (status == kPdhMoreData && bufSize > 0) {
        void* newBuf = buffer_
            ? HeapReAlloc(GetProcessHeap(), 0, buffer_, bufSize)
            : HeapAlloc(GetProcessHeap(), 0, bufSize);
        if (!newBuf) return false;
        buffer_ = newBuf;
        bufferSize_ = bufSize;
        itemCount = 0;
        status = arrayFn(
            counter_, kPdhFmtDouble, &bufSize, &itemCount,
            static_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_));
    }

    if (status != 0 || itemCount == 0) return false;

    const auto* items = static_cast<const PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_);
    bool anyValid = false;
    for (DWORD i = 0; i < itemCount; ++i) {
        if (items[i].FmtValue.CStatus <= 1) {
            const double v = items[i].FmtValue.doubleValue;
            if (v > 0.0) outSum += v;
            if (!anyValid || v > outMax) outMax = v;
            anyValid = true;
        }
    }
    return anyValid;
}

GpuMonitor::GpuMonitor()
    : counter_(L"\\GPU Engine(*)\\Utilization Percentage") {}

float GpuMonitor::SampleUsage() {
    double sum = 0.0, maxVal = 0.0;
    if (!counter_.SampleStats(sum, maxVal)) return 0.0f;
    const float usage = static_cast<float>(sum / 100.0);
    return std::max(0.0f, std::min(1.0f, usage));
}

FanMonitor::FanMonitor()
    : thermalCounter_(L"\\Thermal Zone Information(*)\\Temperature") {}

float FanMonitor::SampleUsage() {
    double sum = 0.0, maxKelvin = 0.0;
    if (!thermalCounter_.SampleStats(sum, maxKelvin) || maxKelvin <= 0.0) return 0.0f;

    const double celsius = maxKelvin - 273.15;
    const float load = static_cast<float>((celsius - 40.0) / 50.0);
    return std::max(0.0f, std::min(1.0f, load));
}

} // namespace cpu_cat
