#pragma once
#include <windows.h>
#include <pdh.h>

#include <vector>

namespace sensors {

// CPU usage from PDH "% Processor Utility", the counter Task Manager shows: total, and
// per physical core (the average of its SMT threads).
//
// PDH rates need two samples, so the first Sample after Open (or after per-core is
// first asked for) has nothing to report yet.
class CpuSensor {
public:
    CpuSensor() = default;
    ~CpuSensor() { Close(); }
    CpuSensor(const CpuSensor&) = delete;
    CpuSensor& operator=(const CpuSensor&) = delete;

    bool Open();
    void Close();
    bool IsOpen() const { return totalQuery_ != nullptr; }

    // Call about once a second. total: 0..100 or NaN. cores: one entry per physical core
    // (empty unless perCore). Returns false if PDH itself failed (reopen later).
    bool Sample(bool perCore, float& total, std::vector<float>& cores);

private:
    PDH_HQUERY totalQuery_ = nullptr;
    PDH_HCOUNTER totalCounter_ = nullptr;
    PDH_HQUERY coreQuery_ = nullptr;
    PDH_HCOUNTER coreCounter_ = nullptr;
    bool corePrimed_ = false;

    std::vector<int> coreOfCpu_;  // group * 64 + number -> physical core index, or -1
    int coreCount_ = 0;
    std::vector<unsigned char> buffer_;
    std::vector<float> sum_;
    std::vector<int> count_;
};

}  // namespace sensors
