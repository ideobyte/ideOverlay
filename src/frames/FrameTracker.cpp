#include "frames/FrameTracker.h"

#include <evntrace.h>

#include <algorithm>
#include <limits>

#pragma warning(push, 1)
#include "PresentData/PresentMonTraceConsumer.hpp"
#include "PresentData/PresentMonTraceSession.hpp"
#pragma warning(pop)

namespace frames {
namespace {

constexpr float kNA = std::numeric_limits<float>::quiet_NaN();
constexpr ULONGLONG kRetryMs = 10000;
constexpr ULONGLONG kRestartMs = 1000;      // after the session died under us
constexpr DWORD kGraphPollMs = 33;          // ~30 Hz while the graph is shown
constexpr DWORD kPollMs = 100;              // otherwise (numbers update 4 times a second)
// A realtime ETW session hands its buffers over only when one fills or once a second, so
// presents arrived 1-2 s late (measured; up to 2.9 s). Flushing ourselves keeps the
// counter current.
constexpr ULONGLONG kFlushMs = 100;
constexpr ULONGLONG kSummaryMs = 250;       // FPS, frame time and lows: 4 times a second
constexpr double kAliveSeconds = 2.0;       // a swapchain counts as presenting for this long
// ...measured from the newest present delivered by anyone, not from the clock, so late
// delivery (ETW, or PresentData holding presents back) never makes every game look
// stopped; the games had flickered off whenever delivery ran over 2 s. Bounded, for when
// nothing presents at all.
constexpr double kMaxStallSeconds = 2.0;
// How long PresentData may hold all presents back waiting for one's missing event. Intel's
// tool uses 2 s, which an overlay would show as a frozen counter; 0.5 s is still far
// longer than those events normally take.
constexpr double kDeferralSeconds = 0.5;
constexpr double kForgetSeconds = 10.0;     // drop a swapchain idle this long
constexpr size_t kGraphFrames = 240;
constexpr int kGameFps = 10;                // a new game must sustain this...
constexpr int kGameSeconds = 2;             // ...for this long before it is picked
constexpr size_t kRecentGames = 4;
// A game's exit normally arrives as an ETW process event; this catches one missed while
// the session was restarting.
constexpr ULONGLONG kAliveCheckMs = 2000;

// Windows' own processes that present but are never the game.
constexpr const wchar_t* kIgnored[] = {
    L"dwm.exe",          L"explorer.exe",          L"ShellExperienceHost.exe",
    L"SearchHost.exe",   L"StartMenuExperienceHost.exe", L"TextInputHost.exe",
    L"LockApp.exe",
};

uint64_t NowQpc() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}

bool SameText(const std::wstring& a, const wchar_t* b) { return _wcsicmp(a.c_str(), b) == 0; }

std::wstring FileName(const std::wstring& path) {
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

}  // namespace

FrameTracker::FrameTracker() = default;
FrameTracker::~FrameTracker() { Stop(); }

bool FrameTracker::Start(const wchar_t* sessionName) {
    sessionName_ = sessionName;
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake_) return false;
    stop_ = false;
    thread_ = std::thread([this] { Run(); });
    return true;
}

void FrameTracker::Stop() {
    if (thread_.joinable()) {
        stop_ = true;
        SetEvent(wake_);
        thread_.join();
    }
    if (wake_) CloseHandle(wake_);
    wake_ = nullptr;
}

void FrameTracker::SetWanted(bool wanted, bool graph) {
    graph_ = graph;
    if (wanted_.exchange(wanted) != wanted && wake_) SetEvent(wake_);
}

void FrameTracker::SetRecording(bool on) {
    if (recording_.exchange(on) != on && wake_) SetEvent(wake_);
}

std::vector<SessionResult> FrameTracker::TakeEnded() {
    std::lock_guard lock(mutex_);
    std::vector<SessionResult> out;
    out.swap(ended_);
    return out;
}

void FrameTracker::ToggleLock() {
    toggleLock_ = true;
    if (wake_) SetEvent(wake_);
}

FrameValues FrameTracker::Latest() {
    std::lock_guard lock(mutex_);
    return latest_;
}

void FrameTracker::Run() {
    SetThreadDescription(GetCurrentThread(), L"ideOverlay frames");
    ULONGLONG retryAt = 0, lastSummary = 0, lastFlush = 0, lastAliveCheck = 0;
    Status shown = Status::Off;

    while (!stop_) {
        const ULONGLONG now = GetTickCount64();
        const bool wanted = wanted_;

        if (session_ && etwExited_) {
            // The session died under us (stopped from outside, or ProcessTrace failed).
            StopSession();
            status_ = Status::Starting;
            retryAt = now + kRestartMs;
        }
        if (wanted && !session_ && now >= retryAt) {
            const ULONG st = StartSession();
            if (st == ERROR_SUCCESS) {
                status_ = Status::Running;
            } else {
                status_ = st == ERROR_ACCESS_DENIED ? Status::NoAccess : Status::Failed;
                retryAt = now + kRetryMs;
            }
        } else if (!wanted && session_) {
            StopSession();
        }
        if (!wanted) status_ = Status::Off;
        if (!recording_ && !sessions_.empty()) sessions_.clear();
        if (!sessions_.empty() && now - lastAliveCheck >= kAliveCheckMs) {
            lastAliveCheck = now;
            CheckSessionsAlive();
        }

        if (session_ && now - lastFlush >= kFlushMs) {
            lastFlush = now;
            Flush();
        }
        if (session_) Consume(qpcFreq_);
        const bool summarize = now - lastSummary >= kSummaryMs || status_ != shown ||
                               toggleLock_;
        if (summarize) lastSummary = now;
        Publish(summarize);
        shown = status_;

        WaitForSingleObject(wake_, !session_ ? static_cast<DWORD>(kSummaryMs) : graph_ ? kGraphPollMs : kPollMs);
    }
    StopSession();
}

ULONG FrameTracker::StartSession() {
    consumer_ = std::make_unique<PMTraceConsumer>();
    // Presents complete when Present() returns, not when they reach the screen: FPS needs
    // only their start times, and following them to the screen cost 0.13% of a core more
    // (measured) for the present mode alone. M5 detects exclusive fullscreen another way.
    consumer_->mTrackDisplay = false;
    consumer_->mTrackGPU = false;
    consumer_->mTrackGPUVideo = false;
    consumer_->mTrackInput = false;

    session_ = std::make_unique<PMTraceSession>();
    session_->mPMConsumer = consumer_.get();

    // A session left behind by a crash (ours or an earlier run) blocks a new one with the
    // same name, which is a common reason overlays stop reading FPS. Always clear it.
    StopNamedTraceSession(sessionName_.c_str());
    ULONG st = session_->Start(nullptr, sessionName_.c_str());
    if (st == ERROR_ALREADY_EXISTS) {
        StopNamedTraceSession(sessionName_.c_str());
        st = session_->Start(nullptr, sessionName_.c_str());
    }
    if (st != ERROR_SUCCESS) {
        session_.reset();
        consumer_.reset();
        return st;
    }

    qpcFreq_ = static_cast<double>(session_->mTimestampFrequency.QuadPart);
    consumer_->mDeferralTimeLimit = static_cast<uint64_t>(qpcFreq_ * kDeferralSeconds);
    etwExited_ = false;
    const TRACEHANDLE handle = session_->mTraceHandle;
    etwThread_ = std::thread([this, handle] {
        SetThreadDescription(GetCurrentThread(), L"ideOverlay ETW");
        TRACEHANDLE h = handle;
        ProcessTrace(&h, 1, nullptr, nullptr);  // blocks until the session stops
        etwExited_ = true;
        SetEvent(wake_);
    });
    return ERROR_SUCCESS;
}

void FrameTracker::Flush() {
    struct {
        EVENT_TRACE_PROPERTIES props;
        wchar_t name[MAX_PATH];
    } p{};
    p.props.Wnode.BufferSize = sizeof(p);
    p.props.LoggerNameOffset = offsetof(decltype(p), name);
    ControlTraceW(session_->mSessionHandle, nullptr, &p.props, EVENT_TRACE_CONTROL_FLUSH);
}

void FrameTracker::StopSession() {
    if (session_) session_->Stop();
    if (etwThread_.joinable()) etwThread_.join();
    session_.reset();
    consumer_.reset();
    chains_.clear();
    names_.clear();
    recent_.clear();
    streamQpc_ = 0;
    target_ = 0;
    locked_ = false;
}

void FrameTracker::Consume(double freq) {
    thread_local std::vector<ProcessEvent> processes;
    thread_local std::vector<std::shared_ptr<PresentEvent>> presents;

    processes.clear();
    consumer_->DequeueProcessEvents(processes);
    for (const ProcessEvent& e : processes) {
        if (e.IsStartEvent) {
            if (!e.ImageFileName.empty()) names_[e.ProcessId] = FileName(e.ImageFileName);
            continue;
        }
        if (sessions_.count(e.ProcessId)) EndSession(e.ProcessId);
        names_.erase(e.ProcessId);
        std::erase(recent_, e.ProcessId);
        std::erase_if(chains_, [&](const auto& kv) { return kv.first.first == e.ProcessId; });
        if (e.ProcessId == target_) {
            target_ = 0;
            locked_ = false;
        }
    }

    presents.clear();
    consumer_->DequeuePresentEvents(presents);
    for (const auto& p : presents) {
        streamQpc_ = std::max(streamQpc_, p->PresentStartTime);
        if (p->PresentFailed) continue;
        auto [it, added] = chains_.try_emplace(std::make_pair(p->ProcessId, p->SwapChainAddress),
                                               Chain{p->ProcessId, p->SwapChainAddress, FrameHistory(freq)});
        it->second.history.Add(p->PresentStartTime);
        if (!sessions_.empty()) {
            auto s = sessions_.find(p->ProcessId);
            if (s != sessions_.end() && s->second.swapchain == p->SwapChainAddress)
                s->second.recorder.Add(p->PresentStartTime, p->SwapChainAddress,
                                       it->second.history.StartedGroup(), it->second.history.FrameGen());
        }
    }

    const uint64_t now = NowQpc();
    const uint64_t forget = static_cast<uint64_t>(kForgetSeconds * freq);
    std::erase_if(chains_, [&](const auto& kv) {
        const uint64_t last = kv.second.history.LastQpc();
        return now > last && now - last > forget;
    });

    if (streamQpc_ && now > streamQpc_)
        maxLagMs_ = std::max(maxLagMs_, static_cast<float>((now - streamQpc_) * 1000.0 / freq));
}

// Presents newer than this count as "still presenting".
uint64_t FrameTracker::AliveSince(uint64_t now) const {
    const uint64_t stall = static_cast<uint64_t>(kMaxStallSeconds * qpcFreq_);
    const uint64_t alive = static_cast<uint64_t>(kAliveSeconds * qpcFreq_);
    uint64_t ref = now > stall ? now - stall : 0;
    ref = std::max(ref, std::min(streamQpc_, now));
    return ref > alive ? ref - alive : 0;
}

const FrameTracker::Chain* FrameTracker::BestChain(uint32_t pid, uint64_t now) const {
    const uint64_t since = AliveSince(now);
    const Chain* best = nullptr;
    int bestFrames = -1;
    for (const auto& [key, chain] : chains_) {
        if (key.first != pid) continue;
        if (chain.history.LastQpc() < since) continue;
        const int frames = chain.history.FramesInLastSecond();
        if (frames > bestFrames) {
            best = &chain;
            bestFrames = frames;
        }
    }
    return best;
}

const std::wstring& FrameTracker::ProcessName(uint32_t pid) {
    auto it = names_.find(pid);
    if (it != names_.end()) return it->second;
    std::wstring name;
    // Limited query access only: enough for the image name, nothing an anti-cheat minds.
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t path[MAX_PATH];
        DWORD len = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, path, &len)) name = FileName(path);
        CloseHandle(h);
    }
    return names_.emplace(pid, std::move(name)).first->second;
}

bool FrameTracker::Ignored(uint32_t pid) {
    if (pid == GetCurrentProcessId()) return true;
    const std::wstring& name = ProcessName(pid);
    for (const wchar_t* n : kIgnored)
        if (SameText(name, n)) return true;
    return false;
}

// A process that renders steadily: the current target only needs to still be presenting,
// a new one must sustain a frame rate (so a desktop app's opening animation isn't a game).
bool FrameTracker::IsGame(uint32_t pid, uint64_t now) {
    if (!pid || Ignored(pid)) return false;
    const Chain* chain = BestChain(pid, now);
    if (!chain) return false;
    return pid == target_ || chain->history.Sustained(kGameFps, kGameSeconds);
}

void FrameTracker::Remember(uint32_t pid) {
    std::erase(recent_, pid);
    recent_.insert(recent_.begin(), pid);
    if (recent_.size() > kRecentGames) recent_.pop_back();
}

void FrameTracker::PickTarget(uint64_t now) {
    if (toggleLock_.exchange(false)) locked_ = !locked_ && target_ != 0;
    if (locked_ && target_) return;  // pinned until its process exits

    DWORD fgPid = 0;
    if (HWND fg = GetForegroundWindow()) GetWindowThreadProcessId(fg, &fgPid);
    if (IsGame(fgPid, now)) {
        target_ = fgPid;
        Remember(fgPid);
        return;
    }
    // Not a game in front (alt-tabbed to a browser, say): keep showing the current game
    // while it still presents, else the most recent earlier one that does.
    if (target_ && BestChain(target_, now)) return;
    target_ = 0;
    for (uint32_t pid : recent_) {
        if (BestChain(pid, now)) {
            target_ = pid;
            break;
        }
    }
}

void FrameTracker::UpdateSessions(uint64_t now) {
    // A game is recorded from the moment it is first picked.
    if (recording_ && target_ && !sessions_.count(target_))
        sessions_.emplace(target_, Recording{SessionRecorder(target_, ProcessName(target_), qpcFreq_)});
    for (auto& [pid, rec] : sessions_)
        if (const Chain* c = BestChain(pid, now)) rec.swapchain = c->swapchain;
}

void FrameTracker::CheckSessionsAlive() {
    std::vector<uint32_t> gone;
    for (const auto& [pid, rec] : sessions_) {
        // Limited query access only, as for the name.
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        DWORD code = STILL_ACTIVE;
        if (h) {
            GetExitCodeProcess(h, &code);
            CloseHandle(h);
        } else if (GetLastError() == ERROR_INVALID_PARAMETER) {
            code = 0;  // no such process
        }
        if (code != STILL_ACTIVE) gone.push_back(pid);
    }
    for (uint32_t pid : gone) EndSession(pid);
}

void FrameTracker::EndSession(uint32_t pid) {
    auto it = sessions_.find(pid);
    if (it == sessions_.end()) return;
    SessionResult r = it->second.recorder.Finish();
    sessions_.erase(it);
    std::lock_guard lock(mutex_);
    ended_.push_back(std::move(r));
}

void FrameTracker::Publish(bool summarize) {
    const uint64_t now = NowQpc();
    if (session_ && summarize) {
        PickTarget(now);
        UpdateSessions(now);
    }
    const Chain* chain = session_ && target_ ? BestChain(target_, now) : nullptr;

    std::lock_guard lock(mutex_);
    FrameValues& v = latest_;
    // Compared with what was last published, so every change is seen, whatever caused it
    // (a pick, the game's process exiting, the session stopping).
    bool changed = v.pid != target_ || v.status != status_ || v.locked != locked_;
    if (v.pid != target_) targetCount_ = 0;
    v.status = status_;
    v.pid = target_;
    v.process = target_ ? ProcessName(target_) : std::wstring();
    v.locked = locked_;

    if (!chain) {
        if (!v.frameTimes.empty()) {
            v.frameTimes.clear();
            ++framesRev_;
        }
        targetCount_ = 0;
    } else {
        if (chain->history.Count() != targetCount_) {
            targetCount_ = chain->history.Count();
            chain->history.Recent(kGraphFrames, v.frameTimes);
            ++framesRev_;
        }
    }
    if (summarize || changed) {
        const FrameSummary s = chain ? chain->history.Summarize() : FrameSummary{kNA, kNA, kNA, kNA};
        auto same = [](float a, float b) { return a == b || (a != a && b != b); };
        changed |= !same(s.fps, v.summary.fps) || !same(s.frameMs, v.summary.frameMs) ||
                   !same(s.low1, v.summary.low1) || !same(s.low01, v.summary.low01) ||
                   !same(s.realFps, v.summary.realFps);
        v.summary = s;
    }
    if (changed) {
        ++summaryRev_;
        v.lagMs = maxLagMs_;  // diagnostics, reported with each new summary
        maxLagMs_ = 0;
    }
    v.framesRev = framesRev_;
    v.summaryRev = summaryRev_;
}

}  // namespace frames
