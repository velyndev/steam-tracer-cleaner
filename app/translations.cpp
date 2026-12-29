#include "app/translations.hpp"

#include <windows.h>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "app/app_state.hpp"
#include "app/resource.h"
#include "core/http.hpp"
#include "core/i18n/i18n.hpp"
#include "core/version.hpp"
#include "platform/fs.hpp"

namespace stc::app::translations {
namespace {

constexpr std::size_t kMaxFile = 4 * 1024 * 1024;
// GitHub refuses longer links (HTTP 414 at about 8 KiB).
constexpr std::size_t kMaxIssueUrl = 7000;

bool g_downloaded = false;

std::string repo_url() { return std::string("https://github.com/") + stc::core::kRepoSlug; }

std::filesystem::path file_of(const AppState& state, const std::string& code, const char* ending) {
    return state.data_dir / "translations" / (code + ending);
}

std::string read(const std::filesystem::path& path) {
    return stc::platform::fsx::read_text(path, kMaxFile).value_or(std::string());
}

// The file built into the exe; the resources are numbered in the order of i18n::languages().
std::string_view built_in(const std::string& code) {
    const std::span<const i18n::Language> all = i18n::languages();
    for (std::size_t i = 1; i < all.size(); ++i) {
        if (code != all[i].code) {
            continue;
        }
        const HMODULE exe = GetModuleHandleW(nullptr);
        const HRSRC found = FindResourceW(exe, MAKEINTRESOURCEW(IDR_TRANSLATION_BASE + i), MAKEINTRESOURCEW(10));  // RT_RCDATA
        const HGLOBAL loaded = found != nullptr ? LoadResource(exe, found) : nullptr;
        const void* data = loaded != nullptr ? LockResource(loaded) : nullptr;
        if (data == nullptr) {
            break;
        }
        return {static_cast<const char*>(data), SizeofResource(exe, found)};
    }
    return {};
}

// The ETag of the downloaded file, "" when there is none or another version fetched it.
std::string downloaded_etag(const AppState& state, const std::string& code) {
    const nlohmann::json j = nlohmann::json::parse(read(file_of(state, code, ".json")), nullptr, false);
    const auto text = [&j](const char* key) {
        const auto it = j.is_object() ? j.find(key) : j.end();
        return j.is_object() && it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    return text("version") == stc::core::kAppVersion ? text("etag") : std::string();
}

std::vector<i18n::PoEntry> downloaded(const AppState& state, const std::string& code) {
    if (downloaded_etag(state, code).empty()) {
        return {};
    }
    return i18n::parse_po(read(file_of(state, code, ".po")));
}

std::string key_of(const i18n::PoEntry& e) { return e.context + '\x04' + e.id; }

std::string url_encode(std::string_view text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if ((u >= '0' && u <= '9') || (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || c == '-' || c == '_' ||
            c == '.' || c == '~') {
            out.push_back(c);
        } else {
            out.push_back('%');
            out.push_back(kHex[u >> 4]);
            out.push_back(kHex[u & 15]);
        }
    }
    return out;
}

// What the fetch job brings back; `body` is empty when there is nothing new.
struct Fetched {
    std::string body;
    std::string etag;
};

}  // namespace

std::string windows_language() {
    ULONG count = 0;
    ULONG size = 0;
    if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &size) && size > 1) {
        std::wstring names(size, L'\0');
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, names.data(), &size)) {
            std::string first;
            for (const wchar_t c : names) {
                if (c == L'\0') {
                    break;
                }
                first.push_back(static_cast<char>(c));  // language names are ASCII
            }
            return i18n::match_language(first);
        }
    }
    return "en";
}

std::string resolve(std::string_view setting) {
    if (setting.empty()) {
        return windows_language();
    }
    return i18n::find_language(setting) != nullptr || setting == i18n::kPseudoLanguage ? std::string(setting) : "en";
}

void show(const AppState& state, const std::string& code) {
    const std::vector<i18n::PoEntry> layers[] = {i18n::parse_po(built_in(code)), downloaded(state, code),
                                                 corrections(state, code)};
    i18n::install(code, layers);
}

void fetch(AppState& state, const std::string& code) {
    if (!state.update_translations || state.offline || state.read_only || code == "en" ||
        i18n::find_language(code) == nullptr) {
        return;
    }
    stc::core::http::Request request;
    request.url = std::string("https://raw.githubusercontent.com/") + stc::core::kRepoSlug + "/main/translations/" + code + ".po";
    request.max_bytes = kMaxFile;
    request.timeout_ms = 15000;
    if (std::string etag = downloaded_etag(state, code); !etag.empty()) {
        request.headers.emplace_back("If-None-Match", std::move(etag));
    }
    state.tasks.submit<Fetched>(
        JobKind::Translations, N_("Updating the translations"),
        [request, code](JobContext&) -> Fetched {
            stc::core::http::Response response = stc::core::http::get(request);
            if (response.status == 304) {
                return {};
            }
            if (response.status != 200) {
                spdlog::info("translations: no newer {} file (HTTP {} {})", code, response.status, response.error);
                return {};
            }
            if (i18n::parse_po(response.body).empty()) {
                spdlog::warn("translations: the {} file from the repository has no texts; keeping the old one", code);
                return {};
            }
            return {std::move(response.body), response.etag.empty() ? std::string("none") : std::move(response.etag)};
        },
        [&state, code](const Fetched& file) {
            if (file.body.empty()) {
                return;
            }
            const std::filesystem::path path = file_of(state, code, ".po");
            const bool changed = read(path) != file.body || downloaded_etag(state, code).empty();
            const nlohmann::json about{{"etag", file.etag}, {"version", stc::core::kAppVersion}};
            if (!stc::platform::fsx::write_text(path, file.body) ||
                !stc::platform::fsx::write_text(file_of(state, code, ".json"), about.dump())) {
                return;  // logged there
            }
            g_downloaded = g_downloaded || changed;
            spdlog::info("translations: {} file fetched ({} bytes, {})", code, file.body.size(),
                         changed ? "changed" : "unchanged");
        });
}

bool take_downloaded() { return std::exchange(g_downloaded, false); }

std::vector<i18n::PoEntry> shipped(const AppState& state, const std::string& code) {
    std::vector<i18n::PoEntry> out = i18n::parse_po(built_in(code));
    std::unordered_map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < out.size(); ++i) {
        index.emplace(key_of(out[i]), i);
        if (out[i].fuzzy || !i18n::usable(out[i], code)) {
            out[i].str.clear();
        }
    }
    for (i18n::PoEntry& e : downloaded(state, code)) {
        const auto it = index.find(key_of(e));
        if (it != index.end() && !e.fuzzy && i18n::usable(e, code)) {
            out[it->second].str = std::move(e.str);
        }
    }
    return out;
}

std::vector<i18n::PoEntry> corrections(const AppState& state, const std::string& code) {
    return i18n::parse_po(read(file_of(state, code, ".corrections.po")));
}

bool save_corrections(const AppState& state, const std::string& code, const std::vector<i18n::PoEntry>& entries) {
    if (state.read_only) {
        return true;
    }
    const std::filesystem::path path = file_of(state, code, ".corrections.po");
    if (entries.empty()) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return !ec;
    }
    return stc::platform::fsx::write_text(path, i18n::write_po(entries));
}

std::string issue_url(const std::string& code, const std::vector<i18n::PoEntry>& entries, bool* complete) {
    const i18n::Language* language = i18n::find_language(code);
    const std::string base = repo_url() + "/issues/new?title=" +
                             url_encode(std::string("Translation: ") + (language != nullptr ? language->english_name : code)) +
                             "&body=";
    const std::string url = base + url_encode("```po\n" + i18n::write_po(entries) + "```\n");
    if (complete != nullptr) {
        *complete = url.size() <= kMaxIssueUrl;
    }
    if (url.size() <= kMaxIssueUrl) {
        return url;
    }
    return base + url_encode("Paste the corrections here (they are in the clipboard).\n");
}

std::string edit_url(const std::string& code) { return repo_url() + "/edit/main/translations/" + code + ".po"; }

}  // namespace stc::app::translations
