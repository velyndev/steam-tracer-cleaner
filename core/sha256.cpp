#include "core/sha256.hpp"

#include <windows.h>

#include <bcrypt.h>

#include <array>
#include <limits>

namespace stc::core {

std::string sha256_hex(std::string_view bytes) {
    std::array<UCHAR, 32> digest{};
    if (bytes.size() > std::numeric_limits<ULONG>::max() ||
        !BCRYPT_SUCCESS(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0,
                                   reinterpret_cast<UCHAR*>(const_cast<char*>(bytes.data())),  // only read
                                   static_cast<ULONG>(bytes.size()), digest.data(), static_cast<ULONG>(digest.size())))) {
        return {};
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(digest.size() * 2);
    for (const UCHAR b : digest) {
        out.push_back(kHex[b >> 4]);
        out.push_back(kHex[b & 15]);
    }
    return out;
}

}  // namespace stc::core
