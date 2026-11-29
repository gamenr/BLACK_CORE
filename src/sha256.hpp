// Streaming SHA-256 using Windows CNG (bcrypt.dll). No third-party crypto.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <string>
#include <vector>

namespace bc {
class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return;
        DWORD objLen = 0, got = 0;
        if (BCryptGetProperty(alg_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof objLen, &got, 0) < 0) return;
        obj_.resize(objLen);
        ok_ = BCryptCreateHash(alg_, &h_, obj_.data(), objLen, nullptr, 0, 0) >= 0;
    }
    ~Sha256() { if (h_) BCryptDestroyHash(h_); if (alg_) BCryptCloseAlgorithmProvider(alg_, 0); }
    Sha256(const Sha256&) = delete; Sha256& operator=(const Sha256&) = delete;
    bool ok() const { return ok_; }
    bool Update(const void* data, size_t len) {
        if (!ok_) return false;
        const UCHAR* p = static_cast<const UCHAR*>(data);
        while (len) { ULONG n = len > 0x40000000u ? 0x40000000u : static_cast<ULONG>(len); if (BCryptHashData(h_, const_cast<PUCHAR>(p), n, 0) < 0) { ok_ = false; return false; } p += n; len -= n; }
        return true;
    }
    bool Final(std::string& hexLower) {
        if (!ok_) return false;
        UCHAR d[32]; if (BCryptFinishHash(h_, d, sizeof d, 0) < 0) { ok_ = false; return false; }
        static const char* x = "0123456789abcdef"; hexLower.clear();
        for (UCHAR b : d) { hexLower += x[b >> 4]; hexLower += x[b & 15]; }
        return true;
    }
private:
    BCRYPT_ALG_HANDLE alg_ = nullptr; BCRYPT_HASH_HANDLE h_ = nullptr; std::vector<UCHAR> obj_; bool ok_ = false;
};
} // namespace bc
