#pragma once
#include <string>

// "Start with Windows" (PLAN.md, "Admin rights and autostart"): a Task Scheduler task that
// starts the app at logon with the user's full (administrator) rights and no prompt.
// The task itself is the setting: nothing about it is kept in settings.ini.
// Needs COM initialized on the calling thread.
namespace sys::autostart {

enum class State {
    None,       // no task
    Ok,         // a task that starts this exe
    OtherPath,  // a task that starts an exe somewhere else (the app was moved)
    Unknown,    // a task exists but couldn't be read
};

struct Info {
    State state = State::None;
    std::wstring path;  // what the task starts
};

Info Query();

// Creates or replaces the task so it starts `exe`. Needs an elevated process.
bool Create(const std::wstring& exe);

// Deletes the task. False if it couldn't (for example, not elevated enough).
bool Remove();

// Starts the task now: the app comes up elevated without a prompt. Works unelevated.
bool Run();

// The argument the task passes, so a task launch never hands off to the task again.
inline constexpr wchar_t kArg[] = L"--autostart";

}  // namespace sys::autostart
