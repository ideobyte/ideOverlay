#include "ui/SummaryWindow.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

#include "imgui.h"

#include "app/AppInfo.h"
#include "ui/Widgets.h"

namespace ui {
namespace {

constexpr float kWidth = 440;
constexpr float kInitialHeight = 300;  // refitted to the content after the first frame
constexpr float kPad = 16;
constexpr float kChartH = 84;
constexpr ImU32 kLine = IM_COL32(0x00, 0xFF, 0x00, 255);  // the overlay's frame color
constexpr UINT_PTR kCopiedTimer = 1;
constexpr UINT kCopiedMs = 1500;

std::string LocalTime(const FILETIME& utc) {
    SYSTEMTIME st{}, local{};
    if (!FileTimeToSystemTime(&utc, &st) || !SystemTimeToTzSpecificLocalTime(nullptr, &st, &local)) return {};
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d", local.wHour, local.wMinute);
    return buf;
}

double Seconds(const FILETIME& a, const FILETIME& b) {
    const auto v = [](const FILETIME& f) {
        return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
    };
    return v(b) > v(a) ? static_cast<double>(v(b) - v(a)) / 1e7 : 0.0;
}

std::string Duration(double seconds) {
    const long minutes = std::max(1L, std::lround(seconds / 60.0));
    char buf[32];
    if (minutes < 60) snprintf(buf, sizeof(buf), "%ld min", minutes);
    else snprintf(buf, sizeof(buf), "%ld h %ld min", minutes / 60, minutes % 60);
    return buf;
}

std::string Whole(float v) { return std::isnan(v) || v <= 0 ? "\xE2\x80\x94" : std::to_string(std::lround(v)); }

// The chart's top line: a round number just above the highest FPS.
float NiceTop(float max) {
    const float step = max <= 60 ? 10.0f : 30.0f;
    return std::max(step, std::ceil(max / step) * step);
}

}  // namespace

SummaryWindow::~SummaryWindow() { Close(); }

void SummaryWindow::Show(HINSTANCE instance, const SessionSummary& summary, bool activate) {
    s_ = summary;
    const frames::SessionResult& r = s_.session;
    exe_ = Utf8(r.exe);
    startTime_ = LocalTime(r.start);
    endTime_ = LocalTime(r.end);
    when_ = Duration(Seconds(r.start, r.end)) + " \xC2\xB7 ended " + endTime_;
    copied_ = false;
    if (hwnd_) {
        Raise(activate);
        return;
    }
    Create(instance, app::kSummaryClass, std::wstring(app::kAppName) + L" session summary", kWidth,
           kInitialHeight, activate);
}

void SummaryWindow::Close() {
    if (hwnd_) KillTimer(hwnd_, kCopiedTimer);
    Destroy();
}

bool SummaryWindow::OnMessage(UINT msg, WPARAM wp, LPARAM, LRESULT& result) {
    if (msg == WM_TIMER && wp == kCopiedTimer) {
        KillTimer(hwnd_, kCopiedTimer);
        copied_ = false;
        RequestFrames();
        result = 0;
        return true;
    }
    return false;
}

float SummaryWindow::Build() {
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::Begin("summary", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();

    const float w = io.DisplaySize.x, px = K(kPad), right = w - K(kPad);
    const frames::SessionResult& r = s_.session;
    float y = K(14);

    // The game and when.
    ImGui::PushFont(semibold_, 15);
    const float titleH = ImGui::GetFontSize();
    Draw()->PushClipRect({px, y}, {right - K(150), y + titleH + K(4)}, true);
    Text(px, y, exe_.c_str(), kText);
    Draw()->PopClipRect();
    ImGui::PopFont();
    ImGui::PushFont(regular_, kSmall);
    TextRight(right, y, titleH, when_.c_str(), kMuted);
    ImGui::PopFont();
    y += titleH + K(14);

    // Average, 1% low, 0.1% low.
    const float colW = (right - px) / 3;
    const std::string values[] = {Whole(r.avgFps), Whole(r.low1), Whole(r.low01)};
    const char* labels[] = {"Average", "1% low", "0.1% low"};
    ImGui::PushFont(regular_, kSmall);
    const float labelH = SmallLine();
    for (int i = 0; i < 3; ++i) Text(px + colW * i, y, labels[i], kMuted);
    ImGui::PopFont();
    y += labelH + K(2);
    ImGui::PushFont(semibold_, 24);
    const float bigH = ImGui::GetFontSize();
    for (int i = 0; i < 3; ++i) Text(px + colW * i, y, values[i].c_str(), kText);
    const float avgW = TextW(values[0].c_str());
    ImGui::PopFont();
    ImGui::PushFont(regular_, kSmall);
    // With frame generation, the real rate after the shown one: "238 (60) fps" (M8).
    const std::string unit = r.frameGen ? "(" + Whole(r.realFps) + ") fps" : std::string("fps");
    Text(px + avgW + K(4), y + bigH - ImGui::GetFontSize() - K(3), unit.c_str(), kMuted);
    ImGui::PopFont();
    y += bigH + K(6);

    // FPS over the session.
    y = Chart(px, y, right - px, K(kChartH)) + K(10);

    // Stutters and peaks, wrapping onto a second line if they don't fit.
    ImGui::PushFont(regular_, kSmall);
    std::vector<std::pair<std::string, std::string>> items;
    items.push_back({"Stutters over 50 ms", std::to_string(r.stutters)});
    char buf[32];
    if (!std::isnan(s_.gpuTempPeak)) items.push_back({"GPU peak", Whole(s_.gpuTempPeak) + "\xC2\xB0" "C"});
    if (!std::isnan(s_.cpuTempPeak)) items.push_back({"CPU peak", Whole(s_.cpuTempPeak) + "\xC2\xB0" "C"});
    if (!std::isnan(s_.vramPeakGB)) {
        snprintf(buf, sizeof(buf), "%.1f GB", s_.vramPeakGB);
        items.push_back({"VRAM peak", buf});
    }
    float x = px;
    const float lineH = SmallLine();
    for (const auto& [label, value] : items) {
        const float itemW = TextW(label.c_str()) + K(5) + TextW(value.c_str());
        if (x > px && x + itemW > right) {
            x = px;
            y += lineH + K(4);
        }
        Text(x, y, label.c_str(), kMuted);
        Text(x + TextW(label.c_str()) + K(5), y, value.c_str(), kText);
        x += itemW + K(16);
    }
    y += lineH + K(14);

    // Copy, Close.
    const char* copyLabel = copied_ ? "Copied" : "Copy";
    const float closeW = std::round(TextW("Close") + K(20));
    const float copyW = std::round(TextW("Copied") + K(20));  // wide enough for both labels
    if (OutlineButton("Close", right - closeW, y)) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    ImGui::PushID("copy");
    const Hit copy = Button("copy", right - closeW - K(8) - copyW, y, copyW, K(26));
    ImGui::PopID();
    const float cx = right - closeW - K(8) - copyW;
    if (copy.hovered) Draw()->AddRectFilled({cx, y}, {cx + copyW, y + K(26)}, kHover, K(kRadius));
    Draw()->AddRect({cx, y}, {cx + copyW, y + K(26)}, kBorderStrong, K(kRadius));
    TextMid(cx + (copyW - TextW(copyLabel)) / 2, y, K(26), copyLabel, kText);
    if (copy.clicked) Copy();
    ImGui::PopFont();
    y += K(26) + K(14);

    ImGui::End();
    return y;
}

// FPS over the session: each pixel column is the average of its seconds; paused stretches
// (no frames) leave a gap.
float SummaryWindow::Chart(float x, float y, float w, float h) {
    const std::vector<uint16_t>& per = s_.session.perSecond;
    ImGui::PushFont(regular_, kSmall);
    const float labelH = SmallLine();
    y += labelH;  // room for the top gridline's label
    const int cols = std::max(1, static_cast<int>(w));
    std::vector<float> fps(static_cast<size_t>(cols), 0.0f);
    float max = 0;
    if (!per.empty()) {
        for (int c = 0; c < cols; ++c) {
            size_t a = per.size() * static_cast<size_t>(c) / static_cast<size_t>(cols);
            size_t b = per.size() * static_cast<size_t>(c + 1) / static_cast<size_t>(cols);
            b = std::max(b, a + 1);
            double sum = 0;
            int n = 0;
            for (size_t i = a; i < b && i < per.size(); ++i) {
                if (per[i] == 0) continue;
                sum += per[i];
                ++n;
            }
            fps[static_cast<size_t>(c)] = n ? static_cast<float>(sum / n) : 0.0f;
            max = std::max(max, fps[static_cast<size_t>(c)]);
        }
    }
    const float top = NiceTop(max);
    char buf[16];
    for (float v : {top, top / 2}) {
        const float ly = std::round(y + h * (1 - v / top));
        Draw()->AddLine({x, ly}, {x + w, ly}, kBorder);
        snprintf(buf, sizeof(buf), "%d", static_cast<int>(v));
        Text(x, ly - labelH, buf, kMuted);
    }
    Draw()->AddLine({x, y + h}, {x + w, y + h}, kBorder);

    std::vector<ImVec2> run;
    auto flush = [&] {
        if (run.size() >= 2) Draw()->AddPolyline(run.data(), static_cast<int>(run.size()), kLine, K(1.5f));
        run.clear();
    };
    for (int c = 0; c < cols; ++c) {
        const float v = fps[static_cast<size_t>(c)];
        if (v <= 0) {
            flush();
            continue;
        }
        run.push_back({x + static_cast<float>(c) + 0.5f, y + h * (1 - std::min(v, top) / top)});
    }
    flush();

    Text(x, y + h + K(3), startTime_.c_str(), kMuted);
    TextRight(x + w, y + h + K(3), labelH, endTime_.c_str(), kMuted);
    ImGui::PopFont();
    return y + h + K(3) + labelH;
}

void SummaryWindow::Copy() {
    const frames::SessionResult& r = s_.session;
    std::string text = exe_ + ", " + when_ + "\r\n";
    text += "Average " + Whole(r.avgFps) + (r.frameGen ? " (" + Whole(r.realFps) + " real)" : std::string()) +
            " fps, 1% low " + Whole(r.low1) + ", 0.1% low " + Whole(r.low01) + "\r\n";
    text += "Stutters over 50 ms: " + std::to_string(r.stutters);
    std::string peaks;
    auto add = [&peaks](const std::string& item) { peaks += (peaks.empty() ? "" : ", ") + item; };
    if (!std::isnan(s_.gpuTempPeak)) add("GPU peak " + Whole(s_.gpuTempPeak) + "\xC2\xB0" "C");
    if (!std::isnan(s_.cpuTempPeak)) add("CPU peak " + Whole(s_.cpuTempPeak) + "\xC2\xB0" "C");
    if (!std::isnan(s_.vramPeakGB)) {
        char buf[32];
        snprintf(buf, sizeof(buf), "VRAM peak %.1f GB", s_.vramPeakGB);
        add(buf);
    }
    if (!peaks.empty()) text += "\r\n" + peaks;

    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (n <= 0 || !OpenClipboard(hwnd_)) return;
    EmptyClipboard();
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, static_cast<size_t>(n) * sizeof(wchar_t))) {
        if (auto* p = static_cast<wchar_t*>(GlobalLock(mem))) {
            MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, p, n);
            GlobalUnlock(mem);
            if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
        } else {
            GlobalFree(mem);
        }
    }
    CloseClipboard();
    copied_ = true;
    SetTimer(hwnd_, kCopiedTimer, kCopiedMs, nullptr);
}

}  // namespace ui
