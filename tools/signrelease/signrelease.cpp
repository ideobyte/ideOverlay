// Release signing for ideOverlay's updates (PLAN.md M11). Build: tools\build-tools.ps1.
//
//   signrelease keygen <private-key-file> [<ReleaseKey.h>]
//       Makes the key pair once. The private key goes to a new file (never overwritten):
//       keep it off GitHub and back it up. The public key is printed, and written as
//       src\sys\ReleaseKey.h when a path is given.
//   signrelease pubkey <private-key-file> [<ReleaseKey.h>]
//       Prints (or writes) the public key again.
//   signrelease sign <private-key-file> <setup.exe> <version>
//       Writes <setup.exe>.sig, a signature over the setup and its version ("0.11.0").
//   signrelease verify <private-key-file> <setup.exe> <version>
//       Checks a .sig the way the app does.
#include <windows.h>
#include <bcrypt.h>

#include <cstdio>
#include <string>
#include <vector>

#include "sys/ReleaseSig.h"

namespace {

namespace rs = sys::releasesig;

bool ReadFileAll(const wchar_t* path, std::vector<uint8_t>& out) {
    const HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart < (512ll << 20);
    if (ok) {
        out.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        ok = out.empty() || (ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &read, nullptr) &&
                             read == out.size());
    }
    CloseHandle(f);
    return ok;
}

bool WriteFileAll(const wchar_t* path, const void* data, size_t size, bool mustBeNew) {
    const HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, mustBeNew ? CREATE_NEW : CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    const bool ok = WriteFile(f, data, static_cast<DWORD>(size), &wrote, nullptr) && wrote == size;
    CloseHandle(f);
    return ok;
}

BCRYPT_KEY_HANDLE LoadPrivate(const wchar_t* path) {
    std::vector<uint8_t> blob;
    if (!ReadFileAll(path, blob)) {
        fwprintf(stderr, L"Can't read the key file %ls\n", path);
        return nullptr;
    }
    BCRYPT_KEY_HANDLE key = nullptr;
    if (!BCRYPT_SUCCESS(BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPRIVATE_BLOB, &key,
                                            blob.data(), static_cast<ULONG>(blob.size()), 0))) {
        fwprintf(stderr, L"%ls is not a signrelease private key\n", path);
        return nullptr;
    }
    SecureZeroMemory(blob.data(), blob.size());
    return key;
}

bool PublicXY(BCRYPT_KEY_HANDLE key, uint8_t (&xy)[rs::kKeySize]) {
    uint8_t blob[sizeof(BCRYPT_ECCKEY_BLOB) + rs::kKeySize];
    ULONG size = 0;
    if (!BCRYPT_SUCCESS(BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, blob, sizeof(blob), &size, 0)) ||
        size != sizeof(blob))
        return false;
    memcpy(xy, blob + sizeof(BCRYPT_ECCKEY_BLOB), rs::kKeySize);
    return true;
}

// The public key as src\sys\ReleaseKey.h.
std::string Header(const uint8_t (&xy)[rs::kKeySize]) {
    std::string s =
        "#pragma once\n#include <cstdint>\n\n"
        "// The public half of the release-signing key (X then Y; see sys/ReleaseSig.h). Written by\n"
        "// `tools\\signrelease\\signrelease.exe keygen`. All zero means no key yet: no update installs.\n"
        "namespace sys {\n\ninline constexpr uint8_t kReleaseKey[64] = {\n";
    char b[8];
    for (size_t i = 0; i < rs::kKeySize; ++i) {
        if (i % 16 == 0) s += "   ";
        snprintf(b, sizeof(b), " 0x%02x,", xy[i]);
        s += b;
        if (i % 16 == 15) s += "\n";
    }
    s += "};\n\n}  // namespace sys\n";
    return s;
}

int ShowPublic(BCRYPT_KEY_HANDLE key, const wchar_t* headerPath) {
    uint8_t xy[rs::kKeySize];
    if (!PublicXY(key, xy)) {
        fwprintf(stderr, L"Can't export the public key\n");
        return 1;
    }
    const std::string header = Header(xy);
    if (headerPath) {
        if (!WriteFileAll(headerPath, header.data(), header.size(), false)) {
            fwprintf(stderr, L"Can't write %ls\n", headerPath);
            return 1;
        }
        wprintf(L"Wrote the public key to %ls\n", headerPath);
    } else {
        printf("%s", header.c_str());
    }
    return 0;
}

bool DigestOf(const wchar_t* setup, const wchar_t* version, uint8_t (&digest)[32]) {
    std::vector<uint8_t> data;
    if (!ReadFileAll(setup, data)) {
        fwprintf(stderr, L"Can't read %ls\n", setup);
        return false;
    }
    char v[64] = {};
    WideCharToMultiByte(CP_UTF8, 0, version, -1, v, sizeof(v) - 1, nullptr, nullptr);
    return rs::Digest(data.data(), data.size(), v, digest);
}

int Usage() {
    fwprintf(stderr,
             L"signrelease keygen <private-key-file> [<ReleaseKey.h>]\n"
             L"signrelease pubkey <private-key-file> [<ReleaseKey.h>]\n"
             L"signrelease sign   <private-key-file> <setup.exe> <version>\n"
             L"signrelease verify <private-key-file> <setup.exe> <version>\n");
    return 2;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) return Usage();
    const std::wstring cmd = argv[1];
    const wchar_t* keyPath = argv[2];

    if (cmd == L"keygen") {
        BCRYPT_KEY_HANDLE key = nullptr;
        if (!BCRYPT_SUCCESS(BCryptGenerateKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, &key, 256, 0)) ||
            !BCRYPT_SUCCESS(BCryptFinalizeKeyPair(key, 0))) {
            fwprintf(stderr, L"Can't make a key pair\n");
            return 1;
        }
        uint8_t blob[sizeof(BCRYPT_ECCKEY_BLOB) + 96];
        ULONG size = 0;
        const bool exported =
            BCRYPT_SUCCESS(BCryptExportKey(key, nullptr, BCRYPT_ECCPRIVATE_BLOB, blob, sizeof(blob), &size, 0));
        const bool written = exported && WriteFileAll(keyPath, blob, size, /*mustBeNew=*/true);
        SecureZeroMemory(blob, sizeof(blob));
        if (!written) {
            fwprintf(stderr, L"Can't write %ls (it must not exist yet)\n", keyPath);
            BCryptDestroyKey(key);
            return 1;
        }
        wprintf(L"Wrote the private key to %ls. Keep it off GitHub and back it up.\n", keyPath);
        const int r = ShowPublic(key, argc > 3 ? argv[3] : nullptr);
        BCryptDestroyKey(key);
        return r;
    }

    const BCRYPT_KEY_HANDLE key = LoadPrivate(keyPath);
    if (!key) return 1;
    int result = 0;
    if (cmd == L"pubkey") {
        result = ShowPublic(key, argc > 3 ? argv[3] : nullptr);
    } else if ((cmd == L"sign" || cmd == L"verify") && argc == 5) {
        uint8_t digest[32];
        const std::wstring sigPath = std::wstring(argv[3]) + L".sig";
        if (!DigestOf(argv[3], argv[4], digest)) {
            result = 1;
        } else if (cmd == L"sign") {
            uint8_t sig[rs::kSigSize];
            ULONG size = 0;
            if (!BCRYPT_SUCCESS(BCryptSignHash(key, nullptr, digest, sizeof(digest), sig, sizeof(sig), &size, 0)) ||
                size != sizeof(sig) || !WriteFileAll(sigPath.c_str(), sig, sizeof(sig), false)) {
                fwprintf(stderr, L"Can't sign %ls\n", argv[3]);
                result = 1;
            } else {
                wprintf(L"Wrote %ls (version %ls)\n", sigPath.c_str(), argv[4]);
            }
        } else {
            uint8_t xy[rs::kKeySize];
            std::vector<uint8_t> sig;
            const bool ok = PublicXY(key, xy) && ReadFileAll(sigPath.c_str(), sig) &&
                            rs::Verify(xy, digest, sig.data(), sig.size());
            wprintf(ok ? L"Signature OK\n" : L"Signature does NOT match\n");
            result = ok ? 0 : 1;
        }
    } else {
        result = Usage();
    }
    BCryptDestroyKey(key);
    return result;
}
