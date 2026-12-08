#include "sensors/CpuTemp.h"

#include <intrin.h>
#include <sddl.h>

#include <cmath>
#include <cstring>
#include <limits>

#include "app/Resources.h"
#include "sys/Elevation.h"

namespace sensors {
namespace {

// PawnIO's device and control codes (as LibreHardwareMonitor uses them): load a module,
// then call its functions by name.
constexpr wchar_t kDevice[] = L"\\\\?\\GLOBALROOT\\Device\\PawnIO";
constexpr DWORD kDeviceType = 41394u << 16;
constexpr DWORD kIoctlLoad = kDeviceType | (0x821u << 2);
constexpr DWORD kIoctlExecute = kDeviceType | (0x841u << 2);
constexpr size_t kNameLength = 32;  // a function name, zero-padded, before the inputs

// THM_TCON_CUR_TMP in the System Management Network: CUR_TEMP in bits 31:21, 0.125 °C a
// step; 49 °C lower when RANGE_SEL (bit 19) is set or TJ_SEL (bits 17:16) is 3.
constexpr uint64_t kThmTconCurTmp = 0x00059800;

constexpr wchar_t kPciMutex[] = L"Global\\Access_PCI";
constexpr DWORD kPciWaitMs = 10;

bool SupportedCpu() {
    int r[4];
    __cpuid(r, 0);
    char vendor[13];
    std::memcpy(vendor, &r[1], 4);
    std::memcpy(vendor + 4, &r[3], 4);
    std::memcpy(vendor + 8, &r[2], 4);
    vendor[12] = '\0';
    if (std::strcmp(vendor, "AuthenticAMD") != 0) return false;
    __cpuid(r, 1);
    const unsigned eax = static_cast<unsigned>(r[0]);
    unsigned family = (eax >> 8) & 0xF;
    if (family == 0xF) family += (eax >> 20) & 0xFF;
    // The module covers Zen: families 17h (Zen, Zen 2), 19h (Zen 3, Zen 4) and 1Ah (Zen 5).
    return family >= 0x17 && family <= 0x1A;
}

// PawnIO's installer registers itself like any program, with its version.
bool PawnIoInstalled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PawnIO",
                      0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0, size = 0;
    const bool ok = RegQueryValueExW(key, L"DisplayVersion", nullptr, &type, nullptr, &size) == ERROR_SUCCESS &&
                    type == REG_SZ && size > sizeof(wchar_t);
    RegCloseKey(key);
    return ok;
}

// The lock hardware monitors (HWiNFO, LibreHardwareMonitor and others) hold around PCI
// configuration access, so two of them never interleave an SMN address and its read.
HANDLE OpenPciMutex() {
    // Anyone may wait on it and release it; administrators and SYSTEM own it.
    SECURITY_ATTRIBUTES sa{sizeof(sa)};
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;0x100001;;;WD)(A;;GA;;;BA)(A;;GA;;;SY)",
                                                             SDDL_REVISION_1, &sd, nullptr))
        sa.lpSecurityDescriptor = sd;
    HANDLE m = CreateMutexW(&sa, FALSE, kPciMutex);
    if (sd) LocalFree(sd);
    if (!m) m = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, kPciMutex);
    return m;
}

bool LoadModule(HANDLE device) {
    const HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_PAWNIO_AMD17), RT_RCDATA);
    const HGLOBAL loaded = res ? LoadResource(nullptr, res) : nullptr;
    const void* data = loaded ? LockResource(loaded) : nullptr;
    const DWORD size = res ? SizeofResource(nullptr, res) : 0;
    if (!data || !size) return false;
    DWORD returned = 0;
    return DeviceIoControl(device, kIoctlLoad, const_cast<void*>(data), size, nullptr, 0, &returned,
                           nullptr) != FALSE;
}

// Calls a function of the loaded module: up to 4 inputs and 4 outputs.
bool Execute(HANDLE device, const char* name, const uint64_t* in, size_t inCount, uint64_t* out,
             size_t outCount) {
    if (inCount > 4 || std::strlen(name) >= kNameLength) return false;
    unsigned char buffer[kNameLength + 4 * sizeof(uint64_t)] = {};
    std::memcpy(buffer, name, std::strlen(name));
    if (inCount) std::memcpy(buffer + kNameLength, in, inCount * sizeof(uint64_t));
    DWORD returned = 0;
    return DeviceIoControl(device, kIoctlExecute, buffer, static_cast<DWORD>(kNameLength + inCount * sizeof(uint64_t)),
                           out, static_cast<DWORD>(outCount * sizeof(uint64_t)), &returned, nullptr) &&
           returned >= outCount * sizeof(uint64_t);
}

}  // namespace

TempStatus ProbeCpuTemp() {
    if (!SupportedCpu()) return TempStatus::Unsupported;
    if (!PawnIoInstalled()) return TempStatus::NotInstalled;
    if (!sys::IsElevated()) return TempStatus::NeedsAdmin;
    return TempStatus::Reading;
}

bool CpuTemp::Open() {
    Release();
    status_ = ProbeCpuTemp();
    if (status_ != TempStatus::Reading) return false;

    device_ = CreateFileW(kDevice, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, 0, nullptr);
    if (device_ == INVALID_HANDLE_VALUE) {
        // Installed but no device: its driver starts after the restart the installer asks for.
        status_ = GetLastError() == ERROR_ACCESS_DENIED ? TempStatus::NeedsAdmin : TempStatus::NotRunning;
        return false;
    }
    if (!LoadModule(device_)) {
        Release();
        status_ = TempStatus::Failed;
        return false;
    }
    pciMutex_ = OpenPciMutex();
    return true;
}

void CpuTemp::Close() { Release(); }

void CpuTemp::Release() {
    if (device_ != INVALID_HANDLE_VALUE) CloseHandle(device_);  // unloads the module
    device_ = INVALID_HANDLE_VALUE;
    if (pciMutex_) CloseHandle(pciMutex_);
    pciMutex_ = nullptr;
}

bool CpuTemp::Sample(float& celsius) {
    celsius = std::numeric_limits<float>::quiet_NaN();
    if (!IsOpen()) return false;
    // Another monitor is using the bus: skip this second rather than wait on it.
    if (pciMutex_ && WaitForSingleObject(pciMutex_, kPciWaitMs) == WAIT_TIMEOUT) return true;
    uint64_t raw = 0;
    const bool ok = Execute(device_, "ioctl_read_smn", &kThmTconCurTmp, 1, &raw, 1);
    if (pciMutex_) ReleaseMutex(pciMutex_);
    if (!ok) {
        Release();
        status_ = TempStatus::Failed;
        return false;
    }
    const uint32_t v = static_cast<uint32_t>(raw);
    float t = static_cast<float>(v >> 21) * 0.125f;
    if ((v & 0x80000) != 0 || (v & 0x30000) == 0x30000) t -= 49.0f;
    // Shown in whole degrees, so a steady reading doesn't redraw the overlay.
    if (t > 0.0f && t < 125.0f) celsius = std::round(t);
    return true;
}

}  // namespace sensors
