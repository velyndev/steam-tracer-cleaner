#include "ui/pages/settings_widgets.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <facet/facet.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "core/i18n/i18n.hpp"
#include "ui/common.hpp"

namespace stc::ui::pages::settings_widgets {

void align_to_control(float height_px) {
    const float control = facet::ControlHeight(facet::ControlSize::Inherit);
    const float offset = std::round((control - height_px) * 0.5F);
    if (offset > 0.0F) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + offset);
    }
}

namespace {

struct RowContent {
    bool active = false;
    float slot = 0.0F;
    ImVector<float> stack;
    float item_width = 0.0F;
};

RowContent g_row;

// The narrowest control column beside a label column that is wider than the English one (units):
// a slider, or a button with a long label.
constexpr float kMinControlColumn = 280.0F;

}  // namespace

float column_for(std::span<const char* const> labels, float at_least) {
    float widest = 0.0F;
    for (const char* label : labels) {
        widest = std::max(widest, facet::MeasureText(facet::TextStyle::Body, label, ImGui::FindRenderedTextEnd(label)).x);
    }
    // One unit more than the text, so rounding at a fractional scale never cuts it.
    return std::max(at_least, std::ceil(widest / facet::Scale()) + facet::T().spacing.sm + 1.0F);
}

float label_column(std::span<const char* const> labels) {
    const float column = column_for(labels, kLabelWidth);
    if (column <= kLabelWidth) {
        return kLabelWidth;
    }
    // Facet stacks a row whose label column leaves no room for a control.
    const float row = ImGui::GetContentRegionAvail().x / facet::Scale();
    return row - column >= kMinControlColumn ? column : row;
}

void begin_row_content() {
    IM_ASSERT(!g_row.active && "row content does not nest");  // i18n: not shown
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    g_row.active = true;
    g_row.slot = ImGui::CalcItemWidth();
    // Workaround (see the header): hide the slot's pushed width so widgets use their natural one.
    g_row.stack = window->DC.ItemWidthStack;
    g_row.item_width = window->DC.ItemWidth;
    window->DC.ItemWidthStack.clear();
    window->DC.ItemWidth = window->DC.ItemWidthDefault;
}

void end_row_content() {
    if (!g_row.active) {
        return;
    }
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    window->DC.ItemWidthStack = g_row.stack;
    window->DC.ItemWidth = g_row.item_width;
    g_row.active = false;
}

float slot_width() { return g_row.active ? g_row.slot : ImGui::GetContentRegionAvail().x; }

float fit_width(float wanted) {
    const float room = g_row.active ? g_row.slot : ImGui::CalcItemWidth();
    return std::min(wanted, room / facet::Scale());
}

void align_text_to_control() { align_to_control(InlineLine::text_height()); }

InlineLine::InlineLine() : top_(ImGui::GetCursorPosY()), right_(ImGui::GetCursorScreenPos().x + slot_width()) {}

float InlineLine::text_height() { return facet::MeasureText(facet::TextStyle::Body, "Ag").y; }  // i18n: not shown

void InlineLine::next(float item_height_px, float gap_px, float item_width_px) {
    const float control = facet::ControlHeight(facet::ControlSize::Inherit);
    if (!first_) {
        const float gap = gap_px >= 0.0F ? gap_px : facet::Px(facet::T().spacing.md);
        if (item_width_px > 0.0F && ImGui::GetItemRectMax().x + gap + item_width_px > right_ + 0.5F) {
            top_ = std::max(ImGui::GetCursorPosY(), top_ + control + facet::Px(facet::T().spacing.xs));
        } else {
            ImGui::SameLine(0.0F, gap);
        }
    }
    first_ = false;
    const float height = item_height_px > 0.0F ? item_height_px : control;
    ImGui::SetCursorPosY(top_ + std::max(0.0F, std::round((control - height) * 0.5F)));
    // Links and pills move down to the text line of what stands before them. Here the line has
    // placed them already.
    ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset = 0.0F;
}

void InlineLine::next_pill() { next(small_pill_height()); }

void InlineLine::next_text(const char* text, facet::TextStyle style) {
    const ImVec2 size = facet::MeasureText(style, text, ImGui::FindRenderedTextEnd(text));
    next(size.y, -1.0F, size.x);
}

void InlineLine::next_web_link(const char* label) {
    const ImVec2 size = facet::MeasureText(facet::TextStyle::Body, label, ImGui::FindRenderedTextEnd(label));
    next(size.y, -1.0F, size.x + size.y + facet::Px(facet::T().spacing.xs));
}

void InlineLine::next_button(const char* label, const facet::ButtonOptions& options) {
    next(0.0F, -1.0F, facet::MeasureButton(label, options).x);
}

void path_value(const char* id, const std::filesystem::path& path, bool copy) {
    ImGui::PushID(id);
    const facet::Theme& t = facet::T();
    const std::string text = path_to_utf8(path);
    const float button = facet::ControlHeight(facet::ControlSize::Inherit);
    const float gap = facet::Px(t.spacing.xs);
    const float buttons = (copy ? 2.0F : 1.0F) * (button + gap);
    const float text_w = std::max(facet::Px(40.0F), slot_width() - buttons);

    InlineLine line;
    line.next_text();
    facet::TruncatedText(text.c_str(),
                         {.mode = facet::TruncateMode::Middle, .focusable = true, .width = text_w / facet::Scale()});
    if (copy) {
        line.next(0.0F, gap);
        facet::CopyButton(trl("Copy path###copy"), text.c_str());
    }
    line.next(0.0F, gap);
    if (facet::IconButton(trl("Show in Explorer###show"), facet::Icon("folder"))) {
        if (!open_in_explorer(path)) {
            facet::ShowToast(tr("This folder does not exist yet"), {.tone = facet::Tone::Warning,
                                                                    .description = text.c_str()});
        }
    }
    ImGui::PopID();
}

}  // namespace stc::ui::pages::settings_widgets
