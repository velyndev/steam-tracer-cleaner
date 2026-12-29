#include "ui/fonts.hpp"

#include <windows.h>

#include <imgui.h>

#include <facet/core/text.h>
#include <facet/core/theme.h>

#include <spdlog/spdlog.h>

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <map>
#include <span>
#include <string>

#include "platform/paths.hpp"

namespace stc::ui::fonts {
namespace {

constexpr char kFallbackPrefix[] = "stc-fallback ";

struct FallbackFace {
    const char* file;
    int face_index;
    const char* bold = nullptr;  // drawn in Semibold and Bold while the UI is in this face's language
};

constexpr FallbackFace kChinese{"msyh.ttc", 0, "msyhbd.ttc"};
constexpr FallbackFace kKorean{"malgun.ttf", 0, "malgunbd.ttf"};
constexpr FallbackFace kJapanese{"YuGothM.ttc", 0, "YuGothB.ttc"};
constexpr FallbackFace kSymbols{"seguisym.ttf", 0};

// Which faces are merged, in order: the first one with a glyph draws it. Chinese, Japanese and
// Korean share code points but not letter shapes, so the UI language's own face comes first.
struct Order {
    FallbackFace faces[4];
    int count;
    int native;  // the first `native` faces belong to the UI language and use their bold file
};

Order order_for(std::string_view language) {
    if (language == "ja") {
        return {{kJapanese, kChinese, kKorean, kSymbols}, 4, 1};
    }
    if (language == "ko") {
        return {{kKorean, kChinese, kSymbols}, 3, 1};
    }
    return {{kChinese, kKorean, kSymbols}, 3, language == "zh-CN" ? 1 : 0};
}

std::string g_language = "en";

// A font file mapped into memory for the rest of the run. Mapped and not read: the files are up to
// 20 MB, and a run in English touches only the few pages with their tables.
std::span<const std::byte> mapped_font(const char* filename) {
    static std::map<std::string, std::span<const std::byte>> cache;
    const auto [it, added] = cache.try_emplace(filename);
    if (!added) {
        return it->second;
    }
    std::filesystem::path path;
    try {
        path = stc::platform::windows_dir() / "Fonts" / filename;
    } catch (const std::exception& e) {
        spdlog::warn("fonts: {}", e.what());
        return {};
    }
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return {};
    }
    LARGE_INTEGER size{};
    const bool sized = GetFileSizeEx(file, &size) != FALSE && size.QuadPart > 0 && size.QuadPart < 0x7FFFFFFF;
    const HANDLE mapping = sized ? CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr) : nullptr;
    CloseHandle(file);
    if (mapping == nullptr) {
        return {};
    }
    const void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(mapping);  // the view keeps the mapping alive
    if (view != nullptr) {
        it->second = {static_cast<const std::byte*>(view), static_cast<std::size_t>(size.QuadPart)};
    }
    return it->second;
}

bool has_fallbacks(const ImFont* font) {
    for (const ImFontConfig* source : font->Sources) {
        if (source != nullptr && std::strncmp(source->Name, kFallbackPrefix, sizeof(kFallbackPrefix) - 1) == 0) {
            return true;
        }
    }
    return false;
}

void merge_into(ImFontAtlas* atlas, ImFont* font, bool bold) {
    const Order order = order_for(g_language);
    for (int i = 0; i < order.count; ++i) {
        const FallbackFace& face = order.faces[i];
        const char* file = bold && i < order.native && face.bold != nullptr ? face.bold : face.file;
        const std::span<const std::byte> bytes = mapped_font(file);
        if (bytes.empty()) {
            continue;
        }
        ImFontConfig config;
        config.MergeMode = true;
        config.DstFont = font;
        config.FontDataOwnedByAtlas = false;
        config.FontNo = static_cast<ImU32>(face.face_index);
        std::snprintf(config.Name, sizeof(config.Name), "%s%s", kFallbackPrefix, file);
        // Dear ImGui takes a pointer to non-const but only reads data it does not own.
        atlas->AddFontFromMemoryTTF(const_cast<std::byte*>(bytes.data()), static_cast<int>(bytes.size()), 0.0F, &config);
    }
}

// Chinese, Japanese and Korean change the order of the faces; every other language shares one.
std::string_view native(std::string_view code) {
    return code == "ja" || code == "ko" || code == "zh-CN" ? code : std::string_view();
}

}  // namespace

void attach_fallbacks() {
    if (ImGui::GetCurrentContext() == nullptr) {
        return;
    }
    ImFontAtlas* atlas = ImGui::GetIO().Fonts;
    if (atlas == nullptr || atlas->Locked) {
        return;
    }
    for (const facet::FontWeight weight : {facet::FontWeight::Regular, facet::FontWeight::Semibold, facet::FontWeight::Bold}) {
        for (const bool display : {false, true}) {
            ImFont* font = facet::WeightFont(weight, display);
            if (font != nullptr && !has_fallbacks(font)) {
                merge_into(atlas, font, weight != facet::FontWeight::Regular);
            }
        }
    }
}

void set_language(std::string_view code) {
    const bool same = native(code) == native(g_language);
    g_language = code;
    if (same || ImGui::GetCurrentContext() == nullptr) {
        return;
    }
    facet::SetFontSet({});  // the same system fonts again, without the faces merged into them
    attach_fallbacks();
}

}  // namespace stc::ui::fonts
