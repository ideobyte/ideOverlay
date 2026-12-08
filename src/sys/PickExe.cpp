#include "sys/PickExe.h"

#include <shobjidl.h>

#include "sys/Elevation.h"

namespace sys::pickexe {

HANDLE StartPicker(HWND owner) {
    std::wstring cmd = L"\"" + ExePath() + L"\" " + kArg + L" " +
                       std::to_wstring(reinterpret_cast<ULONG_PTR>(owner));
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        return nullptr;
    CloseHandle(pi.hThread);
    // Let the helper's dialog take the foreground from us.
    AllowSetForegroundWindow(pi.dwProcessId);
    return pi.hProcess;
}

void RunPicker(HWND owner) {
    if (!IsWindow(owner)) return;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
        return;
    const COMDLG_FILTERSPEC filter[] = {{L"Programs (*.exe)", L"*.exe"}};
    dialog->SetFileTypes(1, filter);
    dialog->SetTitle(L"Choose the game's .exe");
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FILEMUSTEXIST | FOS_FORCEFILESYSTEM);
    std::wstring name;
    IShellItem* item = nullptr;
    if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
            name = path;
            name = name.substr(name.find_last_of(L"\\/") + 1);
            CoTaskMemFree(path);
        }
        item->Release();
    }
    dialog->Release();
    if (name.empty()) return;
    COPYDATASTRUCT cds{kCopyDataId, static_cast<DWORD>((name.size() + 1) * sizeof(wchar_t)),
                       name.data()};
    DWORD_PTR result = 0;
    SendMessageTimeoutW(owner, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds), SMTO_ABORTIFHUNG,
                        5000, &result);
}

std::wstring FromCopyData(const COPYDATASTRUCT* cds) {
    if (!cds || cds->dwData != kCopyDataId || !cds->lpData || cds->cbData < sizeof(wchar_t) ||
        cds->cbData > MAX_PATH * sizeof(wchar_t) || cds->cbData % sizeof(wchar_t))
        return {};
    const auto* s = static_cast<const wchar_t*>(cds->lpData);
    std::wstring name(s, cds->cbData / sizeof(wchar_t));
    name.resize(wcsnlen(name.c_str(), name.size()));
    // A bare file name only, as the settings file stores it.
    if (name.empty() || name.find_first_of(L"\\/:") != std::wstring::npos) return {};
    return name;
}

}  // namespace sys::pickexe
