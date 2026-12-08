#pragma once
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "frames/FrameHistory.h"
#include "frames/Session.h"

struct PMTraceConsumer;
struct PMTraceSession;

namespace frames {

enum class Status : uint8_t {
    Off,       // no frame stat is shown, so no session runs
    Starting,
    Running,
    NoAccess,  // needs administrator (or the Performance Log Users group)
    Failed,    // could not start; retried every 10 s
};

// What the overlay shows about frames.
struct FrameValues {
    Status status = Status::Off;
    uint32_t pid = 0;           // the game being measured, 0 if none
    std::wstring process;       // its exe name
    bool locked = false;        // pinned with the lock hotkey
    FrameSummary summary{};     // NaN fields when there is no game
    std::vector<float> frameTimes;  // newest frame times (ms), oldest first, for the graph
    uint64_t framesRev = 0;     // changes when frameTimes changes
    uint64_t summaryRev = 0;    // changes when summary or the target changes

    // Diagnostic (the test log): how far the newest delivered present trailed the clock,
    // worst since the last summary.
    float lagMs = 0;
};

// Reads every process's frames from Windows' ETW graphics events through Intel's
// PresentData (nothing is injected into games), and picks the game to show: the
// foreground window's process if it renders steadily, else the current game while it
// still presents, else the most recent earlier game that does. Runs only while frame
// stats are wanted.
//
// Robustness: a session left behind by a crash is stopped before starting ours; if the
// session dies (someone stops it, the ETW thread exits) it is restarted; if it can't be
// started it is retried every 10 seconds.
class FrameTracker {
public:
    FrameTracker();  // out of line: the PresentData types are incomplete here
    ~FrameTracker();
    FrameTracker(const FrameTracker&) = delete;
    FrameTracker& operator=(const FrameTracker&) = delete;

    bool Start(const wchar_t* sessionName);
    void Stop();

    void SetWanted(bool wanted, bool graph);  // any frame stat shown; the graph among them
    void ToggleLock();            // pin / unpin the current game

    // Session summaries: record every game picked from now on, for its whole session.
    // Off drops what was being recorded.
    void SetRecording(bool on);
    // Sessions whose game has exited since the last call, oldest first.
    std::vector<SessionResult> TakeEnded();

    FrameValues Latest();

private:
    struct Chain {
        uint32_t pid;
        uint64_t swapchain;
        FrameHistory history;
    };
    struct Recording {
        SessionRecorder recorder;
        uint64_t swapchain = 0;  // the game's main swapchain (BestChain), followed as it changes
    };

    void Run();
    ULONG StartSession();
    void StopSession();
    void Flush();
    void Consume(double qpcFreq);
    void Publish(bool summarize);
    void PickTarget(uint64_t nowQpc);
    uint64_t AliveSince(uint64_t nowQpc) const;
    const Chain* BestChain(uint32_t pid, uint64_t nowQpc) const;
    bool IsGame(uint32_t pid, uint64_t nowQpc);
    void Remember(uint32_t pid);
    const std::wstring& ProcessName(uint32_t pid);
    bool Ignored(uint32_t pid);
    void UpdateSessions(uint64_t nowQpc);
    void CheckSessionsAlive();
    void EndSession(uint32_t pid);

    std::wstring sessionName_;
    std::thread thread_;
    HANDLE wake_ = nullptr;
    std::atomic<bool> stop_{false}, wanted_{false}, toggleLock_{false};
    std::atomic<bool> graph_{false};
    std::atomic<bool> recording_{false};

    // Owned by the frames thread.
    std::unique_ptr<PMTraceConsumer> consumer_;
    std::unique_ptr<PMTraceSession> session_;
    std::thread etwThread_;
    std::atomic<bool> etwExited_{false};
    std::map<std::pair<uint32_t, uint64_t>, Chain> chains_;  // (pid, swapchain)
    std::unordered_map<uint32_t, std::wstring> names_;
    double qpcFreq_ = 0;
    uint32_t target_ = 0;
    bool locked_ = false;
    std::vector<uint32_t> recent_;  // earlier games, newest first
    uint64_t streamQpc_ = 0;        // newest present delivered, from any process
    float maxLagMs_ = 0;
    uint64_t targetCount_ = 0, summaryRev_ = 0, framesRev_ = 0;
    Status status_ = Status::Off;
    std::unordered_map<uint32_t, Recording> sessions_;  // by pid; kept across session restarts

    std::mutex mutex_;
    FrameValues latest_;
    std::vector<SessionResult> ended_;
};

}  // namespace frames
