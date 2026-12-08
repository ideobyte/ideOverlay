// ideOverlay shim for Intel's logging framework (CommonUtilities/log).
//
// PresentData only logs a few diagnostics. The real framework brings ~50 files plus
// cereal, a lock-free queue and stack-trace capture, so here every log statement
// compiles to nothing: the macro arguments are not even evaluated.
#pragma once

namespace pmon::util::log {

enum class Level { None, Fatal, Error, Warning, Info, Performance, Debug, Verbose };

// Accepts and ignores the builder calls PresentData chains onto a log statement.
struct NullEntry {
    template <typename... T> NullEntry& note(T&&...) { return *this; }
    template <typename... T> NullEntry& watch(T&&...) { return *this; }
    template <typename... T> NullEntry& hr(T&&...) { return *this; }
    template <typename... T> NullEntry& first(T&&...) { return *this; }
    template <typename... T> NullEntry& every(T&&...) { return *this; }
    template <typename... T> NullEntry& code(T&&...) { return *this; }
    template <typename... T> NullEntry& diag(T&&...) { return *this; }
    template <typename... T> NullEntry& raise(T&&...) { return *this; }
    // DebugAssert is written as `cond || pmlog_warn(...)`.
    explicit operator bool() const { return false; }
};

struct GlobalPolicy {
    static GlobalPolicy& Get() {
        static GlobalPolicy p;
        return p;
    }
    Level GetLogLevel() const { return Level::None; }
};

}  // namespace pmon::util::log

#define pmlog_(...) ::pmon::util::log::NullEntry{}
#define pmlog_fatal(...) ::pmon::util::log::NullEntry{}
#define pmlog_error(...) ::pmon::util::log::NullEntry{}
#define pmlog_warn(...) ::pmon::util::log::NullEntry{}
#define pmlog_info(...) ::pmon::util::log::NullEntry{}
#define pmlog_perf(...) ::pmon::util::log::NullEntry{}
#define pmlog_dbg(...) ::pmon::util::log::NullEntry{}
#define pmlog_verb(...) ::pmon::util::log::NullEntry{}
#define pmwatch(...) watch()