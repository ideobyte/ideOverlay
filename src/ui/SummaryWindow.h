#pragma once
#include <windows.h>

#include <limits>
#include <string>

#include "frames/Session.h"
#include "ui/ImGuiWindow.h"

namespace ui {

// A finished session and the sensor peaks seen while it ran (NaN: that stat wasn't read).
struct SessionSummary {
    frames::SessionResult session;
    float gpuTempPeak = std::numeric_limits<float>::quiet_NaN();
    float cpuTempPeak = std::numeric_limits<float>::quiet_NaN();
    float vramPeakGB = std::numeric_limits<float>::quiet_NaN();
};

// The session summary (PLAN.md, "Session summary"): opens when a game closes, with its
// average FPS, lows, FPS over the session, stutters and peaks, and Copy / Close.
class SummaryWindow : public ImGuiWindow {
public:
    SummaryWindow() = default;
    ~SummaryWindow() override;

    // Opens the window, or shows this session in the open one. `activate` false when it
    // opens by itself as a game closes: it must not take the keyboard from whatever is in front.
    void Show(HINSTANCE instance, const SessionSummary& summary, bool activate);
    void Close();

private:
    float Build() override;
    void OnCloseRequested() override { Close(); }
    bool OnMessage(UINT msg, WPARAM wp, LPARAM lp, LRESULT& result) override;

    float Chart(float x, float y, float w, float h);
    void Copy();

    SessionSummary s_;
    std::string exe_, when_, startTime_, endTime_;
    bool copied_ = false;  // "Copied" on the button for a moment
};

}  // namespace ui
