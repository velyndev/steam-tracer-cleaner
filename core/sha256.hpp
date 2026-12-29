#pragma once

#include <string>
#include <string_view>

namespace stc::core {

// The SHA-256 of `bytes` as 64 lowercase hex digits, "" when Windows could not compute it.
std::string sha256_hex(std::string_view bytes);

}  // namespace stc::core
