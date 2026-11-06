// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <vector>
#include "Common/Crypto/sha256.h"
#if defined(_WIN32) && !defined(PSPLLR_NO_SYSTEM_SHA)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Common/CommonWindows.h"
#include <bcrypt.h>
#endif

namespace PspllrDigest {
inline constexpr bool Native=true;
inline std::atomic<const char*> lastBackend{"unused"};
// Host-only image admission: every byte is still read and hashed. No digest
// cache, timestamp trust, guest clock change or replacement of image bytes.
class Stream {
    sha256_context portable_{};
    bool native_=false;
#if defined(_WIN32) && !defined(PSPLLR_NO_SYSTEM_SHA)
    HMODULE library_=nullptr;
    BCRYPT_ALG_HANDLE algorithm_=nullptr;
    BCRYPT_HASH_HANDLE hash_=nullptr;
    std::vector<std::uint8_t> object_;
    decltype(&BCryptOpenAlgorithmProvider) open_=nullptr;
    decltype(&BCryptGetProperty) property_=nullptr;
    decltype(&BCryptCreateHash) create_=nullptr;
    decltype(&BCryptHashData) update_=nullptr;
    decltype(&BCryptFinishHash) finish_=nullptr;
    decltype(&BCryptDestroyHash) destroy_=nullptr;
    decltype(&BCryptCloseAlgorithmProvider) close_=nullptr;
#endif
public:
    explicit Stream(bool requestNative) {
        sha256_starts(&portable_);
#if defined(_WIN32) && !defined(PSPLLR_NO_SYSTEM_SHA)
        if(requestNative) {
            library_=LoadLibraryExW(L"bcrypt.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
            if(library_) {
#define MHX_HASH_API(member,name) member=reinterpret_cast<decltype(member)>(GetProcAddress(library_,#name))
                MHX_HASH_API(open_,BCryptOpenAlgorithmProvider);
                MHX_HASH_API(property_,BCryptGetProperty);
                MHX_HASH_API(create_,BCryptCreateHash);
                MHX_HASH_API(update_,BCryptHashData);
                MHX_HASH_API(finish_,BCryptFinishHash);
                MHX_HASH_API(destroy_,BCryptDestroyHash);
                MHX_HASH_API(close_,BCryptCloseAlgorithmProvider);
#undef MHX_HASH_API
                ULONG bytes=0,returned=0;
                if(open_ && property_ && create_ && update_ && finish_ && destroy_ && close_ &&
                        open_(&algorithm_,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0 &&
                        property_(algorithm_,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&bytes),
                            sizeof(bytes),&returned,0)>=0 && returned==sizeof(bytes) && bytes && bytes<=65536) {
                    object_.resize(bytes);
                    native_=create_(algorithm_,&hash_,object_.data(),bytes,nullptr,0,0)>=0;
                }
            }
        }
#else
        (void)requestNative;
#endif
        lastBackend=native_?"system-sha256":"portable-sha256";
    }
    Stream(const Stream&)=delete;
    Stream &operator=(const Stream&)=delete;
    ~Stream() {
#if defined(_WIN32) && !defined(PSPLLR_NO_SYSTEM_SHA)
        if(hash_ && destroy_)destroy_(hash_);
        if(algorithm_ && close_)close_(algorithm_,0);
        if(library_)FreeLibrary(library_);
#endif
    }
    bool native() const {return native_;}
    bool update(const std::uint8_t *data,std::uint32_t bytes) {
#if defined(_WIN32) && !defined(PSPLLR_NO_SYSTEM_SHA)
        if(native_)return update_(hash_,const_cast<PUCHAR>(data),bytes,0)>=0;
#endif
        sha256_update(&portable_,data,bytes);return true;
    }
    bool finish(std::array<std::uint8_t,32> &digest) {
#if defined(_WIN32) && !defined(PSPLLR_NO_SYSTEM_SHA)
        if(native_)return finish_(hash_,digest.data(),32,0)>=0;
#endif
        sha256_finish(&portable_,digest.data());return true;
    }
};
}
