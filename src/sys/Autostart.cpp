#include "sys/Autostart.h"

#include <windows.h>
#include <sddl.h>
#include <taskschd.h>
#include <wrl/client.h>

#include "app/AppInfo.h"

namespace sys::autostart {
namespace {

using Microsoft::WRL::ComPtr;

// A BSTR that frees itself.
class Bstr {
public:
    explicit Bstr(const wchar_t* s) : b_(SysAllocString(s)) {}
    Bstr() = default;
    ~Bstr() { SysFreeString(b_); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    operator BSTR() const { return b_; }
    BSTR* Out() { return &b_; }
    std::wstring Str() const { return b_ ? std::wstring(b_, SysStringLen(b_)) : std::wstring(); }

private:
    BSTR b_ = nullptr;
};

std::wstring TaskPath() { return std::wstring(L"\\") + app::kAppName; }

ComPtr<ITaskFolder> RootFolder() {
    ComPtr<ITaskService> service;
    if (FAILED(CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&service))))
        return nullptr;
    VARIANT empty;
    VariantInit(&empty);
    if (FAILED(service->Connect(empty, empty, empty, empty))) return nullptr;
    ComPtr<ITaskFolder> folder;
    Bstr root(L"\\");
    if (FAILED(service->GetFolder(root, &folder))) return nullptr;
    return folder;
}

ComPtr<IRegisteredTask> FindTask() {
    ComPtr<ITaskFolder> folder = RootFolder();
    if (!folder) return nullptr;
    ComPtr<IRegisteredTask> task;
    Bstr path(TaskPath().c_str());
    if (FAILED(folder->GetTask(path, &task))) return nullptr;
    return task;
}

// The current user's SID as text, for the task's trigger and principal.
std::wstring UserSid() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    std::wstring result;
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    if (size) {
        std::string buffer(size, '\0');
        if (GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
            wchar_t* text = nullptr;
            if (ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &text)) {
                result = text;
                LocalFree(text);
            }
        }
    }
    CloseHandle(token);
    return result;
}

std::wstring XmlEscape(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        switch (c) {
            case L'&': out += L"&amp;"; break;
            case L'<': out += L"&lt;"; break;
            case L'>': out += L"&gt;"; break;
            case L'"': out += L"&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

std::wstring Normalize(const std::wstring& path) {
    std::wstring p = path;
    if (p.size() >= 2 && p.front() == L'"' && p.back() == L'"') p = p.substr(1, p.size() - 2);
    wchar_t expanded[MAX_PATH * 2];
    if (ExpandEnvironmentStringsW(p.c_str(), expanded, static_cast<DWORD>(std::size(expanded)))) p = expanded;
    wchar_t full[MAX_PATH * 2];
    if (GetFullPathNameW(p.c_str(), static_cast<DWORD>(std::size(full)), full, nullptr)) p = full;
    return p;
}

bool SamePath(const std::wstring& a, const std::wstring& b) {
    const std::wstring x = Normalize(a), y = Normalize(b);
    return CompareStringOrdinal(x.c_str(), static_cast<int>(x.size()), y.c_str(),
                                static_cast<int>(y.size()), TRUE) == CSTR_EQUAL;
}

std::wstring ExePath() {
    wchar_t path[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    return std::wstring(path, n);
}

}  // namespace

Info Query() {
    Info info;
    ComPtr<IRegisteredTask> task = FindTask();
    if (!task) return info;
    info.state = State::Unknown;
    ComPtr<ITaskDefinition> def;
    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> exec;
    Bstr path;
    if (SUCCEEDED(task->get_Definition(&def)) && SUCCEEDED(def->get_Actions(&actions)) &&
        SUCCEEDED(actions->get_Item(1, &action)) && SUCCEEDED(action.As(&exec)) &&
        SUCCEEDED(exec->get_Path(path.Out()))) {
        info.path = Normalize(path.Str());
        info.state = SamePath(info.path, ExePath()) ? State::Ok : State::OtherPath;
    }
    return info;
}

bool Create(const std::wstring& exe) {
    ComPtr<ITaskFolder> folder = RootFolder();
    const std::wstring sid = UserSid();
    if (!folder || sid.empty()) return false;
    // Logon trigger for this user, full rights, no time limit (the default 72 h would stop
    // the overlay), runs on battery, one copy at a time, normal priority (the default 7 is
    // below normal).
    const std::wstring xml =
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>"
        L"<Task version=\"1.3\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
        L"<RegistrationInfo><Description>Starts " + std::wstring(app::kAppName) +
        L" with administrator rights when you log in, so it can read game frame rates."
        L"</Description></RegistrationInfo>"
        L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>" + sid + L"</UserId></LogonTrigger></Triggers>"
        L"<Principals><Principal id=\"Author\"><UserId>" + sid + L"</UserId>"
        L"<LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
        L"<Settings>"
        L"<MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
        L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
        L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
        L"<AllowHardTerminate>true</AllowHardTerminate>"
        L"<StartWhenAvailable>false</StartWhenAvailable>"
        L"<RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>"
        L"<IdleSettings><StopOnIdleEnd>false</StopOnIdleEnd><RestartOnIdle>false</RestartOnIdle></IdleSettings>"
        L"<AllowStartOnDemand>true</AllowStartOnDemand>"
        L"<Enabled>true</Enabled><Hidden>false</Hidden><RunOnlyIfIdle>false</RunOnlyIfIdle>"
        L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>"
        L"<Priority>4</Priority>"
        L"</Settings>"
        L"<Actions Context=\"Author\"><Exec><Command>\"" + XmlEscape(exe) + L"\"</Command>"
        L"<Arguments>" + kArg + L"</Arguments></Exec></Actions>"
        L"</Task>";
    Bstr path(TaskPath().c_str()), text(xml.c_str());
    VARIANT empty;
    VariantInit(&empty);
    ComPtr<IRegisteredTask> task;
    return SUCCEEDED(folder->RegisterTask(path, text, TASK_CREATE_OR_UPDATE, empty, empty,
                                          TASK_LOGON_INTERACTIVE_TOKEN, empty, &task));
}

bool Remove() {
    ComPtr<ITaskFolder> folder = RootFolder();
    if (!folder) return false;
    Bstr path(TaskPath().c_str());
    const HRESULT hr = folder->DeleteTask(path, 0);
    return SUCCEEDED(hr) || hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
}

bool Run() {
    ComPtr<IRegisteredTask> task = FindTask();
    if (!task) return false;
    VARIANT empty;
    VariantInit(&empty);
    ComPtr<IRunningTask> running;
    return SUCCEEDED(task->Run(empty, &running));
}

}  // namespace sys::autostart
