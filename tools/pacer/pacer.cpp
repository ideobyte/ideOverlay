// Test presenter: presents at a fixed rate (optionally with a known stutter pattern) and
// logs its own FPS and lows each second, with the overlay's definitions.
// usage: pacer <fps> <seconds> <window|full> <spikes 0|1> <monitor 0|1> <log|-> [fg N | burst N]
// burst N: imitate frame gen as DLSS does it: each frame is N presents ~1.1 ms apart, so
// <fps> is the real rate and the overlay should show fps*N (fps).
// fg N: imitate frame generation with Reflex: only every Nth present is a "real" frame and
// gets NVIDIA PCL stats markers (the same TraceLogging events Streamline sends).
#define NOMINMAX
#include <windows.h>
#include <TraceLoggingProvider.h>
#include <d3d11.h>
#include <dxgi1_5.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <vector>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

TRACELOGGING_DEFINE_PROVIDER(g_pcl, "PCLStatsTraceLoggingProvider",
  (0x0d216f06, 0x82a6, 0x4d49, 0xbc, 0x4f, 0x8f, 0x38, 0xae, 0x56, 0xef, 0xab));
static void Pcl(UINT32 marker, UINT64 id) { TraceLoggingWrite(g_pcl, "PCLStatsEvent", TraceLoggingUInt32(marker, "Marker"), TraceLoggingUInt64(id, "FrameID")); }
static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l) { if (m == WM_DESTROY) { PostQuitMessage(0); return 0; } return DefWindowProcW(h, m, w, l); }
struct Mon { RECT r; int i, want; };
static BOOL CALLBACK EnumMon(HMONITOR hm, HDC, LPRECT, LPARAM p) { auto* m = (Mon*)p; MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(hm, &mi); const bool primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0; if ((m->want == 0) == primary) m->r = mi.rcMonitor; return TRUE; }  // 0 = primary, 1 = another

int wmain(int argc, wchar_t** argv) {
  const double fps = argc > 1 ? _wtof(argv[1]) : 100; const int secs = argc > 2 ? _wtoi(argv[2]) : 20;
  const bool full = argc > 3 && wcscmp(argv[3], L"full") == 0; const bool spikes = argc > 4 && _wtoi(argv[4]) != 0;
  const int monitor = argc > 5 ? _wtoi(argv[5]) : 0; FILE* log = nullptr; if (argc > 6 && wcscmp(argv[6], L"-") != 0) _wfopen_s(&log, argv[6], L"w");
  const int fgN = argc > 8 && wcscmp(argv[7], L"fg") == 0 ? _wtoi(argv[8]) : 0; UINT64 pclId = 1000;
  // burst N: imitate DLSS frame gen as measured: each frame is N presents ~1.1 ms apart (fps = real frames).
  const int burstN = argc > 8 && wcscmp(argv[7], L"burst") == 0 ? _wtoi(argv[8]) : 1;
  if (fgN > 0) TraceLoggingRegister(g_pcl);
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  Mon mon{{0, 0, 800, 600}, 0, monitor}; EnumDisplayMonitors(nullptr, nullptr, EnumMon, (LPARAM)&mon);
  WNDCLASSW wc{}; wc.lpfnWndProc = Proc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"pacer"; wc.hCursor = LoadCursor(nullptr, IDC_ARROW); RegisterClassW(&wc);
  RECT r = mon.r; DWORD style = WS_POPUP | WS_VISIBLE;
  if (!full) { r = {mon.r.left + 200, mon.r.top + 200, mon.r.left + 1000, mon.r.top + 800}; style = WS_OVERLAPPEDWINDOW | WS_VISIBLE; }
  HWND hwnd = CreateWindowExW(0, L"pacer", L"pacer", style, r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, nullptr);
  SetForegroundWindow(hwnd);
  ID3D11Device* dev; ID3D11DeviceContext* ctx; D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
  IDXGIFactory5* fac; CreateDXGIFactory1(__uuidof(IDXGIFactory5), (void**)&fac);
  BOOL tearing = FALSE; fac->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing));
  DXGI_SWAP_CHAIN_DESC1 sd{}; sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM; sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2;
  sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD; sd.Flags = tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
  IDXGISwapChain1* sc; fac->CreateSwapChainForHwnd(dev, hwnd, &sd, nullptr, nullptr, &sc);
  ID3D11Texture2D* bb; sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb); ID3D11RenderTargetView* rtv; dev->CreateRenderTargetView(bb, nullptr, &rtv);
  HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t);
  const double qpcMs = 1000.0 / f.QuadPart; const long long interval = (long long)(f.QuadPart / fps);
  long long next = t.QuadPart + interval, end = t.QuadPart + secs * f.QuadPart, lastLog = t.QuadPart, prev = 0; unsigned long long frame = 0;
  std::deque<std::pair<long long, double>> hist; std::vector<double> sorted;
  MSG msg{};
  while (true) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) goto done; TranslateMessage(&msg); DispatchMessageW(&msg); }
    QueryPerformanceCounter(&t); if (t.QuadPart >= end) break;
    long long wait = next - t.QuadPart - f.QuadPart / 1000;  // sleep to ~1 ms before, then spin
    if (wait > 0) { LARGE_INTEGER due; due.QuadPart = -(long long)(wait * 1e7 / f.QuadPart); SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE); WaitForSingleObject(timer, INFINITE); }
    do { QueryPerformanceCounter(&t); } while (t.QuadPart < next);
    float c[4] = {(frame % 60) / 60.0f, 0.2f, 0.4f, 1}; ctx->OMSetRenderTargets(1, &rtv, nullptr); ctx->ClearRenderTargetView(rtv, c);
    const bool real = fgN > 0 && frame % fgN == 0;
    if (real) { ++pclId; for (UINT32 m = 0; m <= 4; ++m) Pcl(m, pclId); }  // sim start/end, submit start/end, present start
    QueryPerformanceCounter(&t);
    sc->Present(0, tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
    if (real) Pcl(5, pclId);  // present end
    for (int b = 1; b < burstN; ++b) {  // the generated frames, back to back
      LARGE_INTEGER s; QueryPerformanceCounter(&s); const long long until = s.QuadPart + f.QuadPart * 11 / 10000;
      do { QueryPerformanceCounter(&s); } while (s.QuadPart < until);
      ctx->ClearRenderTargetView(rtv, c); sc->Present(0, tearing ? DXGI_PRESENT_ALLOW_TEARING : 0);
    }
    if (prev) { hist.push_back({t.QuadPart, (t.QuadPart - prev) * qpcMs}); }
    prev = t.QuadPart; ++frame;
    while (!hist.empty() && t.QuadPart - hist.front().first > 10 * f.QuadPart) hist.pop_front();
    long long extra = 0;
    if (spikes && frame % 500 == 0) extra = f.QuadPart * 40 / 1000;
    else if (spikes && frame % 50 == 0) extra = f.QuadPart * 10 / 1000;
    next += interval + extra; if (next < t.QuadPart) next = t.QuadPart;
    if (log && t.QuadPart - lastLog >= f.QuadPart) {
      lastLog = t.QuadPart; double sum = 0; int n = 0;
      for (auto it = hist.rbegin(); it != hist.rend() && t.QuadPart - it->first < f.QuadPart; ++it) { sum += it->second; ++n; }
      sorted.clear(); for (auto& h : hist) sorted.push_back(h.second);
      auto pct = [&](double p) { size_t k = std::min(sorted.size() - 1, (size_t)std::ceil(p * sorted.size()) - 1); std::nth_element(sorted.begin(), sorted.begin() + k, sorted.end()); return sorted[k]; };
      if (n && !sorted.empty()) { double p99 = pct(0.99), p999 = pct(0.999); SYSTEMTIME st; GetLocalTime(&st);
        fprintf(log, "%02d:%02d:%02d.%03d pid=%lu fps=%.1f ms=%.2f low1=%.1f low01=%.1f\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, GetCurrentProcessId(), 1000.0 * n / sum, sum / n, 1000 / p99, 1000 / p999); fflush(log); }
    }
  }
done:
  if (fgN > 0) TraceLoggingUnregister(g_pcl);
  if (log) fclose(log);
  return 0;
}

