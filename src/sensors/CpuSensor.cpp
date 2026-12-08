#include "sensors/CpuSensor.h"

#include <pdhmsg.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <limits>
#include <memory>

namespace sensors {
namespace {

constexpr float kNA = std::numeric_limits<float>::quiet_NaN();
// English names work on any display language.
constexpr wchar_t kTotal[] = L"\\Processor Information(_Total)\\% Processor Utility";
constexpr wchar_t kEach[] = L"\\Processor Information(*)\\% Processor Utility";

bool AddQuery(const wchar_t* path, PDH_HQUERY& query, PDH_HCOUNTER& counter) {
    if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) {
        query = nullptr;
        return false;
    }
    if (PdhAddEnglishCounterW(query, path, 0, &counter) != ERROR_SUCCESS ||
        PdhCollectQueryData(query) != ERROR_SUCCESS) {
        PdhCloseQuery(query);
        query = nullptr;
        return false;
    }
    return true;
}

}  // namespace

bool CpuSensor::Open() {
    Close();

    // Which logical processors share a physical core.
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    auto info = std::make_unique<unsigned char[]>(len);
    if (len == 0 || !GetLogicalProcessorInformationEx(
                        RelationProcessorCore,
                        reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(info.get()),
                        &len)) {
        return false;
    }
    coreCount_ = 0;
    for (DWORD off = 0; off < len;) {
        const auto* e = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(
            info.get() + off);
        for (WORD g = 0; g < e->Processor.GroupCount; ++g) {
            const GROUP_AFFINITY& ga = e->Processor.GroupMask[g];
            for (int bit = 0; bit < 64; ++bit) {
                if (!(ga.Mask & (KAFFINITY{1} << bit))) continue;
                const size_t cpu = static_cast<size_t>(ga.Group) * 64 + bit;
                if (coreOfCpu_.size() <= cpu) coreOfCpu_.resize(cpu + 1, -1);
                coreOfCpu_[cpu] = coreCount_;
            }
        }
        ++coreCount_;
        off += e->Size;
    }

    if (!AddQuery(kTotal, totalQuery_, totalCounter_)) {
        Close();
        return false;
    }
    return true;
}

void CpuSensor::Close() {
    if (totalQuery_) PdhCloseQuery(totalQuery_);
    if (coreQuery_) PdhCloseQuery(coreQuery_);
    totalQuery_ = coreQuery_ = nullptr;
    totalCounter_ = coreCounter_ = nullptr;
    corePrimed_ = false;
    coreOfCpu_.clear();
    coreCount_ = 0;
}

bool CpuSensor::Sample(bool perCore, float& total, std::vector<float>& cores) {
    total = kNA;
    cores.clear();
    if (!totalQuery_) return false;

    if (PdhCollectQueryData(totalQuery_) != ERROR_SUCCESS) return false;
    PDH_FMT_COUNTERVALUE v{};
    // NOCAP100: utility goes past 100 when the CPU boosts; Task Manager caps it, so do we.
    if (PdhGetFormattedCounterValue(totalCounter_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, nullptr,
                                    &v) == ERROR_SUCCESS &&
        v.CStatus == ERROR_SUCCESS) {
        total = static_cast<float>(std::clamp(v.doubleValue, 0.0, 100.0));
    }

    if (!perCore) {
        // Not shown: drop the per-core query so it costs nothing.
        if (coreQuery_) PdhCloseQuery(coreQuery_);
        coreQuery_ = nullptr;
        corePrimed_ = false;
        return true;
    }
    if (!coreQuery_) {
        if (!AddQuery(kEach, coreQuery_, coreCounter_)) return true;
        corePrimed_ = false;
        return true;  // first sample primes the rate
    }
    if (PdhCollectQueryData(coreQuery_) != ERROR_SUCCESS) return true;
    corePrimed_ = true;

    DWORD bytes = 0, items = 0;
    PDH_STATUS st = PdhGetFormattedCounterArrayW(coreCounter_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100,
                                                 &bytes, &items, nullptr);
    if (st != PDH_MORE_DATA) return true;
    buffer_.resize(bytes);
    auto* list = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer_.data());
    if (PdhGetFormattedCounterArrayW(coreCounter_, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes,
                                     &items, list) != ERROR_SUCCESS) {
        return true;
    }

    sum_.assign(static_cast<size_t>(coreCount_), 0.0f);
    count_.assign(static_cast<size_t>(coreCount_), 0);
    for (DWORD i = 0; i < items; ++i) {
        // Instances are "group,number"; skip "_Total" and "group,_Total".
        int group = 0, number = 0;
        if (wcsstr(list[i].szName, L"_Total") ||
            swscanf_s(list[i].szName, L"%d,%d", &group, &number) != 2 ||
            list[i].FmtValue.CStatus != ERROR_SUCCESS) {
            continue;
        }
        const size_t cpu = static_cast<size_t>(group) * 64 + number;
        if (cpu >= coreOfCpu_.size() || coreOfCpu_[cpu] < 0) continue;
        const int core = coreOfCpu_[cpu];
        sum_[core] += static_cast<float>(std::clamp(list[i].FmtValue.doubleValue, 0.0, 100.0));
        ++count_[core];
    }
    cores.resize(static_cast<size_t>(coreCount_));
    for (int c = 0; c < coreCount_; ++c) cores[c] = count_[c] ? sum_[c] / count_[c] : kNA;
    return true;
}

}  // namespace sensors
