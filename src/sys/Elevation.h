#pragma once
#include <windows.h>

#include <string>

namespace sys {

// True when this process runs with an elevated (administrator) token.
bool IsElevated();

// Full path of this exe.
std::wstring ExePath();

// Starts this exe elevated with `args`, which shows one UAC prompt. Returns the new
// process (close it when done), or nullptr if the prompt was refused or the start failed.
HANDLE StartElevated(const std::wstring& args);

}  // namespace sys
