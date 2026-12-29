#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace stc::core::update_check {

struct Result {
    std::string latest_tag;
    bool newer_than_current = false;
    // The release's exe (kExeAsset). Empty and 0 when the release has none, or when GitHub lists no
    // SHA-256 for it.
    std::string exe_url;
    std::string exe_sha256;  // lowercase hex
    std::size_t exe_size = 0;
};

// The file name of the exe on a release, as the release workflow uploads it.
inline constexpr std::string_view kExeAsset = "steam-tracer-cleaner.exe";

// Hits GitHub's /repos/<owner_repo>/releases/latest. Returns nullopt on any failure
// (offline, non-200, malformed JSON). owner_repo is the path part, e.g. "luminary-cloud/foo".
std::optional<Result> fetch_latest_release(std::string_view owner_repo,
                                           std::string_view current_version);

// What fetch_latest_release makes of GitHub's answer.
std::optional<Result> parse_release(std::string_view json, std::string_view owner_repo, std::string_view current_version);

// Visible for testing. Strips a leading 'v', compares dotted integer segments. Returns false
// on any parse failure so a malformed tag never trips an update prompt.
bool semver_less(std::string_view lhs, std::string_view rhs);

}  // namespace stc::core::update_check
