#include "sensors/GpuSensor.h"

#include <winternl.h>  // NTSTATUS, which d3dkmthk.h needs
#include <d3dkmthk.h>

#include <algorithm>
#include <cwchar>
#include <limits>

namespace sensors {
namespace {

constexpr float kNA = std::numeric_limits<float>::quiet_NaN();
constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;

bool Query(D3DKMT_HANDLE adapter, KMTQUERYADAPTERINFOTYPE type, void* data, UINT size) {
    D3DKMT_QUERYADAPTERINFO q{};
    q.hAdapter = adapter;
    q.Type = type;
    q.pPrivateDriverData = data;
    q.PrivateDriverDataSize = size;
    return D3DKMTQueryAdapterInfo(&q) == 0;
}

void CloseAdapter(D3DKMT_HANDLE adapter) {
    D3DKMT_CLOSEADAPTER c{adapter};
    D3DKMTCloseAdapter(&c);
}

bool Statistics(D3DKMT_QUERYSTATISTICS& s) { return D3DKMTQueryStatistics(&s) == 0; }

}  // namespace

bool GpuSensor::Open() {
    Close();

    D3DKMT_ENUMADAPTERS2 e{};
    if (D3DKMTEnumAdapters2(&e) != 0 || e.NumAdapters == 0) return false;
    std::vector<D3DKMT_ADAPTERINFO> list(e.NumAdapters);
    e.pAdapters = list.data();
    if (D3DKMTEnumAdapters2(&e) != 0) return false;

    // The adapter with the most dedicated memory: the gaming card, not the iGPU and
    // not the Basic Render Driver.
    UINT64 best = 0;
    for (ULONG i = 0; i < e.NumAdapters; ++i) {
        D3DKMT_SEGMENTSIZEINFO seg{};
        const UINT64 size = Query(list[i].hAdapter, KMTQAITYPE_GETSEGMENTSIZE, &seg, sizeof(seg))
                                ? seg.DedicatedVideoMemorySize
                                : 0;
        if (size > best) {
            if (adapter_) CloseAdapter(adapter_);
            adapter_ = list[i].hAdapter;
            luid_ = list[i].AdapterLuid;
            best = size;
        } else {
            CloseAdapter(list[i].hAdapter);
        }
    }
    if (!adapter_) return false;
    vramTotalGB_ = static_cast<float>(best / kGiB);

    D3DKMT_QUERYSTATISTICS s{};
    s.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
    s.AdapterLuid = luid_;
    if (!Statistics(s)) {
        Close();
        return false;
    }
    segmentCount_ = s.QueryResult.AdapterInformation.NbSegments;

    // Each engine query costs ~0.1 ms (the kernel asks the driver for its clock), so
    // watch only the engines games load: 3D, and compute where the driver lists it
    // separately (named, with type "other"). That is also what nvidia-smi measures.
    const ULONG nodeCount = s.QueryResult.AdapterInformation.NodeCount;
    for (ULONG n = 0; n < nodeCount; ++n) {
        D3DKMT_NODEMETADATA md{};
        md.NodeOrdinalAndAdapterIndex = n;
        if (!Query(adapter_, KMTQAITYPE_NODEMETADATA, &md, sizeof(md))) continue;
        const bool is3D = md.NodeData.EngineType == DXGK_ENGINE_TYPE_3D;
        const bool namedCompute = md.NodeData.EngineType == DXGK_ENGINE_TYPE_OTHER &&
                                  (wcsstr(md.NodeData.FriendlyName, L"Compute") ||
                                   wcsstr(md.NodeData.FriendlyName, L"3D"));
        if (is3D || namedCompute) nodes_.push_back(n);
    }
    if (nodes_.empty()) {
        for (ULONG n = 0; n < nodeCount; ++n) nodes_.push_back(n);
    }
    lastRunning_.assign(nodes_.size(), 0);
    primed_ = false;
    return true;
}

void GpuSensor::Close() {
    if (adapter_) CloseAdapter(adapter_);
    adapter_ = 0;
    segmentCount_ = 0;
    nodes_.clear();
    lastRunning_.clear();
    primed_ = false;
}

bool GpuSensor::Sample(GpuValues& out) {
    out = {kNA, kNA, kNA, kNA, kNA};
    if (!adapter_) return false;

    // Temperature (tenths of a degree; 0 when the driver doesn't report it).
    D3DKMT_ADAPTER_PERFDATA perf{};
    if (Query(adapter_, KMTQAITYPE_ADAPTERPERFDATA, &perf, sizeof(perf)) && perf.Temperature > 0)
        out.temp = static_cast<float>(perf.Temperature) / 10.0f;

    // Usage: the busiest watched engine's share of the elapsed time.
    // Clock: the fastest engine clock the driver reports.
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    // RunningTime counts 100 ns units (the header comment says microseconds; measured
    // against Task Manager and nvidia-smi it is 100 ns).
    const double elapsed100ns =
        static_cast<double>(now.QuadPart - lastTime_.QuadPart) * 1e7 / static_cast<double>(freq.QuadPart);
    double busiest = 0;
    UINT64 clockHz = 0;
    bool anyNode = false;
    for (size_t n = 0; n < nodes_.size(); ++n) {
        D3DKMT_QUERYSTATISTICS s{};
        s.Type = D3DKMT_QUERYSTATISTICS_NODE;
        s.AdapterLuid = luid_;
        s.QueryNode.NodeId = nodes_[n];
        if (!Statistics(s)) continue;
        anyNode = true;
        const int64_t running = s.QueryResult.NodeInformation.GlobalInformation.RunningTime.QuadPart;
        if (primed_ && elapsed100ns > 0)
            busiest = std::max(busiest, static_cast<double>(running - lastRunning_[n]) / elapsed100ns);
        lastRunning_[n] = running;
        clockHz = std::max(clockHz, s.QueryResult.NodeInformation.NodePerfData.Frequency);
    }
    if (!anyNode) return false;  // the adapter is gone
    if (primed_) out.usage = static_cast<float>(std::clamp(busiest * 100.0, 0.0, 100.0));
    if (clockHz) out.clockMHz = static_cast<float>(clockHz / 1e6);
    lastTime_ = now;
    primed_ = true;

    // Dedicated memory in use: what is resident in the card's own (non-aperture) segments.
    UINT64 resident = 0;
    bool anySegment = false;
    for (ULONG i = 0; i < segmentCount_; ++i) {
        D3DKMT_QUERYSTATISTICS s{};
        s.Type = D3DKMT_QUERYSTATISTICS_SEGMENT;
        s.AdapterLuid = luid_;
        s.QuerySegment.SegmentId = i;
        if (!Statistics(s)) continue;
        if (s.QueryResult.SegmentInformation.Aperture) continue;
        resident += s.QueryResult.SegmentInformation.BytesResident;
        anySegment = true;
    }
    if (anySegment) out.vramUsedGB = static_cast<float>(resident / kGiB);
    out.vramTotalGB = vramTotalGB_;
    return true;
}

}  // namespace sensors
