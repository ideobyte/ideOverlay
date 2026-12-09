#pragma once
#include <windows.h>
#include <bcrypt.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

// Release signatures (PLAN.md M11): each setup on GitHub has a `.sig` next to it, an ECDSA
// P-256 signature made with a private key that never leaves the developer's PC
// (tools/signrelease). The app holds the public half (sys/ReleaseKey.h) and installs an
// update only if its signature matches. Header-only, so the tool shares it.
namespace sys::releasesig {

inline constexpr size_t kKeySize = 64;  // the public key: X then Y
inline constexpr size_t kSigSize = 64;  // the signature: r then s

// What a signature covers: the setup's SHA-256 and its version together, so a properly
// signed older setup can't be passed off as a newer one.
inline bool Digest(const uint8_t* data, size_t size, std::string_view version, uint8_t (&digest)[32]) {
    uint8_t fileHash[32];
    if (!BCRYPT_SUCCESS(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<uint8_t*>(data),
                                   static_cast<ULONG>(size), fileHash, sizeof(fileHash))))
        return false;
    std::string message = "ideOverlay-setup ";
    message += version;
    message += '\n';
    message.append(reinterpret_cast<const char*>(fileHash), sizeof(fileHash));
    return BCRYPT_SUCCESS(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                                     reinterpret_cast<PUCHAR>(message.data()),
                                     static_cast<ULONG>(message.size()), digest, sizeof(digest)));
}

// True if `sig` is a signature of `digest` by the key. An all-zero key never matches.
inline bool Verify(const uint8_t* key, const uint8_t (&digest)[32], const uint8_t* sig, size_t sigSize) {
    if (sigSize != kSigSize) return false;
    bool any = false;
    for (size_t i = 0; i < kKeySize; ++i) any |= key[i] != 0;
    if (!any) return false;
    struct {
        BCRYPT_ECCKEY_BLOB header;
        uint8_t xy[kKeySize];
    } blob{{BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32}, {}};
    std::memcpy(blob.xy, key, kKeySize);
    BCRYPT_KEY_HANDLE handle = nullptr;
    if (!BCRYPT_SUCCESS(BCryptImportKeyPair(BCRYPT_ECDSA_P256_ALG_HANDLE, nullptr, BCRYPT_ECCPUBLIC_BLOB, &handle,
                                            reinterpret_cast<PUCHAR>(&blob), sizeof(blob), 0)))
        return false;
    const bool ok = BCRYPT_SUCCESS(BCryptVerifySignature(handle, nullptr, const_cast<uint8_t*>(digest),
                                                         sizeof(digest), const_cast<uint8_t*>(sig),
                                                         static_cast<ULONG>(sigSize), 0));
    BCryptDestroyKey(handle);
    return ok;
}

}  // namespace sys::releasesig
