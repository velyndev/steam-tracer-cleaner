#include "core/update_check.hpp"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <array>
#include <charconv>
#include <string>

#include "core/http.hpp"

namespace stc::core::update_check {
namespace {

std::optional<std::array<int, 3>> parse_semver(std::string_view s) {
    if (!s.empty() && (s.front() == 'v' || s.front() == 'V')) {
        s.remove_prefix(1);
    }
    std::array<int, 3> out{0, 0, 0};
    std::size_t pos = 0;
    for (int i = 0; i < 3; ++i) {
        std::size_t start = pos;
        while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
            ++pos;
        }
        if (start == pos) {
            return std::nullopt;
        }
        int v = 0;
        auto [_, ec] = std::from_chars(s.data() + start, s.data() + pos, v);
        if (ec != std::errc{}) {
            return std::nullopt;
        }
        out[i] = v;
        if (i < 2) {
            if (pos >= s.size() || s[pos] != '.') {
                return std::nullopt;
            }
            ++pos;
        }
    }
    return out;
}

// Only a file of this repository's own releases counts, and only with the checksum GitHub took when
// it was uploaded: what is accepted here can replace the app.
void read_exe_asset(const nlohmann::json& release, std::string_view owner_repo, Result& out) {
    const std::string releases = "https://github.com/" + std::string(owner_repo) + "/releases/download/";
    constexpr std::string_view kSha256 = "sha256:";
    const auto assets = release.find("assets");
    if (assets == release.end() || !assets->is_array()) {
        return;
    }
    for (const nlohmann::json& a : *assets) {
        if (!a.is_object() || a.value("name", std::string()) != kExeAsset) {
            continue;
        }
        const auto digest = a.find("digest");
        const auto size = a.find("size");
        const std::string url = a.value("browser_download_url", std::string());
        if (digest == a.end() || !digest->is_string() || size == a.end() || !size->is_number_unsigned()) {
            return;
        }
        const std::string sum = digest->get<std::string>();
        if (!url.starts_with(releases) || !sum.starts_with(kSha256) || sum.size() != kSha256.size() + 64) {
            return;
        }
        out.exe_url = url;
        out.exe_sha256 = sum.substr(kSha256.size());
        out.exe_size = size->get<std::size_t>();
        return;
    }
}

}  // namespace

bool semver_less(std::string_view lhs, std::string_view rhs) {
    auto a = parse_semver(lhs);
    auto b = parse_semver(rhs);
    if (!a || !b) {
        return false;
    }
    return *a < *b;
}

std::optional<Result> fetch_latest_release(std::string_view owner_repo,
                                           std::string_view current_version) {
    const http::Response response =
        http::get({.url = "https://api.github.com/repos/" + std::string(owner_repo) + "/releases/latest",
                   .headers = {{"Accept", "application/vnd.github+json"}, {"X-GitHub-Api-Version", "2022-11-28"}},
                   .max_bytes = 512 * 1024});
    if (response.status != 200) {
        spdlog::warn("update_check: HTTP {} {}", response.status, response.error);
        return std::nullopt;
    }

    return parse_release(response.body, owner_repo, current_version);
}

std::optional<Result> parse_release(std::string_view json, std::string_view owner_repo, std::string_view current_version) {
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(json);
    } catch (const std::exception& e) {
        spdlog::warn("update_check: JSON parse failed: {}", e.what());
        return std::nullopt;
    }

    const auto it = j.is_object() ? j.find("tag_name") : j.end();
    if (it == j.end() || !it->is_string()) {
        spdlog::warn("update_check: response missing tag_name");
        return std::nullopt;
    }

    Result out;
    out.latest_tag = it->get<std::string>();
    out.newer_than_current = semver_less(current_version, out.latest_tag);
    try {
        read_exe_asset(j, owner_repo, out);
    } catch (const std::exception& e) {
        spdlog::warn("update_check: the release's files are not readable: {}", e.what());
    }
    spdlog::info("update_check: latest={} current={} newer={}", out.latest_tag, current_version,
                 out.newer_than_current);
    return out;
}

}  // namespace stc::core::update_check
