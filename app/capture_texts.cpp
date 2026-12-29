#include "app/capture_texts.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <set>
#include <unordered_map>

namespace stc::app {
namespace {

struct Glyph {
    ImWchar code;
    float u1, v1;
};

std::uint64_t key(float u, float v) {
    return (static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(u)) << 32) | std::bit_cast<std::uint32_t>(v);
}

// Glyphs drawn next to each other on one line.
struct Run {
    std::string text;
    ImRect rect;
    ImRect clip;
    bool cut = false;
};

std::string line(const char* kind, const Run& run, const char* other = "") {
    char head[64];
    std::snprintf(head, sizeof(head), "%s %.0f,%.0f ", kind, static_cast<double>(run.rect.Min.x), static_cast<double>(run.rect.Min.y));
    return std::string(head) + run.text + other;
}

// The texts of one draw list. Read back from the vertices, because a text is drawn in many places
// (Facet's controls, tables, plain text) and all of them end up there.
std::vector<Run> read_runs(const ImDrawList* list, const std::unordered_map<std::uint64_t, Glyph>& glyphs) {
    std::vector<Run> runs;
    for (const ImDrawCmd& cmd : list->CmdBuffer) {
        const ImRect clip(cmd.ClipRect.x, cmd.ClipRect.y, cmd.ClipRect.z, cmd.ClipRect.w);
        bool open = false;
        for (unsigned int i = 0; i + 5 < cmd.ElemCount;) {
            const ImDrawIdx* index = list->IdxBuffer.Data + cmd.IdxOffset + i;
            const ImDrawVert& a = list->VtxBuffer[static_cast<int>(index[0] + cmd.VtxOffset)];
            const ImDrawVert& c = list->VtxBuffer[static_cast<int>(index[2] + cmd.VtxOffset)];
            const auto it = glyphs.find(key(a.uv.x, a.uv.y));
            if (it == glyphs.end() || c.uv.x != it->second.u1 || c.uv.y != it->second.v1) {
                open = false;
                i += 3;
                continue;
            }
            i += 6;
            const ImRect box(a.pos, c.pos);
            const float size = std::max(box.GetHeight(), 8.0F);
            if (open) {
                const ImRect& last = runs.back().rect;
                const bool same_line = box.Min.x >= last.Max.x - size && box.Min.x < last.Max.x + size &&
                                       box.Min.y < last.Max.y + size * 0.5F && box.Max.y > last.Min.y - size * 0.5F;
                open = same_line;
            }
            if (!open) {
                runs.push_back({.rect = box, .clip = clip});
                open = true;
            } else if (box.Min.x > runs.back().rect.Max.x + 2.0F) {
                runs.back().text += ' ';
            }
            char text[5];
            ImTextCharToUtf8(text, it->second.code);
            runs.back().text += text;
            runs.back().rect.Add(box);
            if (it->second.code == 0x2026) {
                runs.back().cut = true;
            }
        }
    }
    return runs;
}

}  // namespace

std::vector<std::string> find_text_problems() {
    std::unordered_map<std::uint64_t, Glyph> glyphs;
    ImFontAtlasBuilder* builder = ImGui::GetIO().Fonts->Builder;
    for (int i = 0; i < builder->BakedPool.Size; ++i) {
        for (const ImFontGlyph& g : builder->BakedPool[i].Glyphs) {
            if (g.Visible) {
                glyphs[key(g.U0, g.V0)] = {static_cast<ImWchar>(g.Codepoint), g.U1, g.V1};
            }
        }
    }
    std::set<std::string> found;
    for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists) {
        std::vector<Run> runs = read_runs(list, glyphs);
        // Scrolled out of view.
        std::erase_if(runs, [](const Run& r) { return !r.clip.Overlaps(r.rect) || r.rect.GetWidth() < 1.0F; });
        for (const Run& run : runs) {
            if (run.cut) {
                found.insert(line("cut", run));
            }
            if (run.rect.Max.x > run.clip.Max.x + 1.5F || run.rect.Min.x < run.clip.Min.x - 1.5F) {
                found.insert(line("clip", run));
            }
        }
        for (std::size_t i = 0; i < runs.size(); ++i) {
            for (std::size_t j = i + 1; j < runs.size(); ++j) {
                const ImRect& a = runs[i].rect;
                const ImRect& b = runs[j].rect;
                const float w = std::min(a.Max.x, b.Max.x) - std::max(a.Min.x, b.Min.x);
                const float h = std::min(a.Max.y, b.Max.y) - std::max(a.Min.y, b.Min.y);
                if (w > 2.0F && h > 3.0F && runs[i].text != runs[j].text) {
                    found.insert(line("over", runs[i], (" | " + runs[j].text).c_str()));
                }
            }
        }
    }
    return {found.begin(), found.end()};
}

}  // namespace stc::app
