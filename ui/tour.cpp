#include "ui/tour.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include <facet/facet.h>

#include "app/app_state.hpp"
#include "core/i18n/i18n.hpp"
#include "ui/common.hpp"
#include "ui/language_menu.hpp"

namespace stc::ui::tour {
namespace {

using stc::app::AppState;
using stc::app::Page;

constexpr int kWelcome = -1;
constexpr float kBubbleUnits = 340.0F;
constexpr float kPageBubbleUnits = 460.0F;  // under a part of the page: wide and flat, so it fits below it
constexpr float kWelcomeUnits = 440.0F;
constexpr float kArrowUnits = 10.0F;  // how far the arrow reaches from the bubble; its base is twice that
// The window is seen on its own for a moment before the tour opens over it.
constexpr float kOpenAfterSeconds = 0.6F;

// Windows of the tour: no look of their own and never the keyboard focus.
constexpr ImGuiWindowFlags kLayerFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                                         ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;

struct Tour {
    bool open = false;
    int step = kWelcome;
    Page from = Page::Cleanup;  // the page it was started on
    float waited = 0.0F;
    // The bubble's height as last drawn, and what it was drawn for (step, language, scale).
    float height = 0.0F;
    ImGuiID height_key = 0;
    Mark shown = Mark::Count;  // what the bubble points at
};
Tour g;
Placement g_placement;

struct MarkRect {
    ImRect rect;
    int frame = -1;
};
std::array<MarkRect, static_cast<std::size_t>(Mark::Count)> g_marks;

const MarkRect& rect_of(Mark m) { return g_marks[static_cast<std::size_t>(m)]; }
bool shown(Mark m) { return rect_of(m).frame == ImGui::GetFrameCount(); }

// Why this order: a cleanup from the choice to the button, then down the sidebar in the order of
// its items, and the settings last.
std::vector<Mark> steps(const AppState& state) {
    std::vector<Mark> all;
    if (state.install) {
        all = {Mark::Profiles, Mark::Clean};
    } else {
        all = {Mark::Cleanup};
    }
    all.insert(all.end(), {Mark::Backups, Mark::Exclusions, Mark::Audit, Mark::Configs, Mark::TitleItems, Mark::Settings});
    return all;
}

const char* title(Mark m) {
    switch (m) {
        case Mark::Cleanup: return tr("Cleanup");
        case Mark::Profiles: return tr("Choose how much to remove");
        case Mark::Clean: return tr("Look first, then clean");
        case Mark::Backups: return tr("Backups");
        case Mark::Exclusions: return tr("Exclusions");
        case Mark::Audit: return tr("Audit");
        case Mark::Configs: return tr("Configs");
        case Mark::TitleItems: return tr("Commands and language");
        case Mark::Settings: return tr("Settings");
        case Mark::Count: break;
    }
    return "";
}

const char* text(Mark m) {
    switch (m) {
        case Mark::Cleanup:
            return tr("Removes what Steam leaves on this PC, from caches to saved sign-ins. Steam was not found yet: "
                      "install it or start it once, then re-detect it here.");
        case Mark::Profiles:
            return tr("Quick Clean removes only what Steam rebuilds by itself. Account Reset also signs accounts out, "
                      "Full Wipe deletes game saves too, and Game Reset clears the games you pick.");
        case Mark::Clean:
            return tr("Here you see how much goes before anything happens. Review items lists every file, and with "
                      "Back up first on you can undo the cleanup.");
        case Mark::Backups:
            return tr("Every cleanup with a backup shows up here. Restore puts its files and settings back where they "
                      "were.");
        case Mark::Exclusions:
            return tr("What no cleanup may touch: the accounts you want to keep, and any file, folder or registry "
                      "entry.");
        case Mark::Audit:
            return tr("Shows what Steam and your browsers keep about your accounts on this PC. It only looks and "
                      "changes nothing.");
        case Mark::Configs:
            return tr("Keep your autoexec files and CS2 video settings in one place and install them into a game with "
                      "one click.");
        case Mark::TitleItems:
            return tr("The magnifier finds every page and command, also with Ctrl+K. The flag changes the language and "
                      "the theme.");
        case Mark::Settings:
            return tr("Choose how many backups to keep, whether Quick Clean runs when you sign in to Windows, and how "
                      "the app looks. You can start this tour again here.");
        case Mark::Count: break;
    }
    return "";
}

Page page_of(Mark m) {
    switch (m) {
        case Mark::Backups: return Page::Backups;
        case Mark::Exclusions: return Page::Exclusions;
        case Mark::Audit: return Page::Audit;
        case Mark::Configs: return Page::Configs;
        case Mark::Settings: return Page::Settings;
        default: return Page::Cleanup;
    }
}

void go(AppState& state, int step) {
    const std::vector<Mark> all = steps(state);
    g.step = std::clamp(step, 0, static_cast<int>(all.size()) - 1);
    g.shown = all[static_cast<std::size_t>(g.step)];
    state.current_page = page_of(g.shown);
}

// Every end goes back to where the tour was started.
void finish(AppState& state) {
    if (g.step != kWelcome) {
        state.current_page = g.from;
    }
    g = Tour{};
    state.tour_seen = true;
    state.save_app_settings();
}

// Dear ImGui leaves Enter alone until the keyboard moved the focus once; here it stands for the main
// button from the start.
bool enter_pressed() {
    return !ImGui::GetIO().NavVisible &&
           (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
}

// Read from the key itself: Facet keeps Escape to itself while one of its dialogs is open, also
// when the dialog does not close with it.
bool escape_pressed() { return ImGui::GetKeyData(ImGuiKey_Escape)->DownDuration == 0.0F; }

// Called on every frame, also while the dialog is closed: Facet takes a dialog that is just no
// longer drawn for a dismissed one the next time it opens.
void welcome(AppState& state) {
    const bool show = g.open && g.step == kWelcome;
    bool open = show;
    bool begin = false;
    const facet::Theme& t = facet::T();
    const float buttons = button_width(trl("Skip tour")) + button_width(trl("Start the tour")) + 2.0F * t.spacing.xl +
                          t.spacing.lg;
    // A click beside it does not close it: the tour comes by itself only once.
    if (facet::BeginModal(trl("Welcome to Steam Tracer Cleaner"), &open,
                          {.dismissible = false, .width = std::max(kWelcomeUnits, buttons)})) {
        facet::StyledText(tr("A short tour shows you the main parts of the app and what they are for. You can leave it "
                             "at any time and start it again in Settings, under About."),
                          {.wrap = true});
        ImGui::Spacing();
        facet::BeginStack("##welcome-actions", {.orientation = facet::Orientation::Horizontal,
                                                .width = facet::AvailableWidthUnits()});
        if (facet::Button(trl("Skip tour"), {.variant = facet::ButtonVariant::Plain})) {
            open = false;
        }
        facet::StackSpacer();
        if (facet::Button(trl("Start the tour"), {.variant = facet::ButtonVariant::Primary})) {
            begin = true;
        }
        ImGui::SetItemDefaultFocus();
        facet::EndStack();
        if (enter_pressed()) {
            begin = true;
        }
        if (escape_pressed()) {
            open = false;
        }
        facet::EndModal();
    }
    if (!show) {
        return;
    }
    if (begin) {
        go(state, 0);
    } else if (!open) {
        finish(state);
    }
}

// Dims the window but for `hole`, which gets an accent ring. Drawn in a window that takes no
// input, so the title bar keeps its drag area and its window buttons.
void dim(const ImRect& hole) {
    const facet::Theme& t = facet::T();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    if (ImGui::Begin("##tour-dim", nullptr, kLayerFlags | ImGuiWindowFlags_NoInputs)) {
        // The cut-out glides from one control to the next, so the eye can follow it.
        const ImGuiID id = ImGui::GetID("##hole");
        const auto glide = [&](int sub, float to) {
            return std::round(facet::Tween(id, sub, to, t.motion.durationSlow, facet::Ease::InOutCubic));
        };
        const ImRect cut(glide(0, hole.Min.x), glide(1, hole.Min.y), glide(2, hole.Max.x), glide(3, hole.Max.y));
        const ImVec2 lo = viewport->Pos;
        const ImVec2 hi(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y);
        const float r = std::min(facet::Px(t.radii.control), std::min(cut.GetWidth(), cut.GetHeight()) * 0.5F);
        const ImU32 color = facet::ToU32(t.colors.scrim);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        // Without anti-aliasing: the edges of the pieces would add up to visible seams. The ring
        // covers the stepped corners.
        dl->PushDrawFlag(ImDrawFlags_AAFill, false);
        dl->AddRectFilled(lo, ImVec2(hi.x, cut.Min.y), color);
        dl->AddRectFilled(ImVec2(lo.x, cut.Max.y), hi, color);
        dl->AddRectFilled(ImVec2(lo.x, cut.Min.y), ImVec2(cut.Min.x, cut.Max.y), color);
        dl->AddRectFilled(ImVec2(cut.Max.x, cut.Min.y), ImVec2(hi.x, cut.Max.y), color);
        constexpr int kArc = 8;
        const ImVec2 corners[4] = {cut.Min, ImVec2(cut.Max.x, cut.Min.y), cut.Max, ImVec2(cut.Min.x, cut.Max.y)};
        for (int c = 0; c < 4; ++c) {
            const ImVec2 center(c == 0 || c == 3 ? cut.Min.x + r : cut.Max.x - r, c < 2 ? cut.Min.y + r : cut.Max.y - r);
            const float from = IM_PI + static_cast<float>(c) * IM_PI * 0.5F;
            ImVec2 last(center.x + std::cos(from) * r, center.y + std::sin(from) * r);
            for (int i = 1; i <= kArc; ++i) {
                const float a = from + IM_PI * 0.5F * static_cast<float>(i) / static_cast<float>(kArc);
                const ImVec2 next(center.x + std::cos(a) * r, center.y + std::sin(a) * r);
                dl->AddTriangleFilled(corners[c], last, next, color);
                last = next;
            }
        }
        dl->PopDrawFlag();
        const float line = std::max(1.0F, std::round(facet::Px(2.0F)));
        facet::StrokeRoundRect(dl, ImVec2(cut.Min.x - line * 0.5F, cut.Min.y - line * 0.5F),
                               ImVec2(cut.Max.x + line * 0.5F, cut.Max.y + line * 0.5F), facet::ToU32(t.colors.accent), r,
                               line);
    }
    ImGui::End();
}

// An empty window that keeps the pointer from what is under it.
void cover(const char* id, const ImRect& area) {
    ImGui::SetNextWindowPos(area.Min);
    ImGui::SetNextWindowSize(ImVec2(std::max(1.0F, area.GetWidth()), std::max(1.0F, area.GetHeight())));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.0F, 1.0F));
    ImGui::Begin(id, nullptr, kLayerFlags);
    ImGui::PopStyleVar(2);
    ImGui::End();
}

// Where a bubble stands: right of the sidebar, else under the part it is about, or over it when
// there is no room below.
enum class Side { Right, Below, Above };

// The card of a bubble with its shadow and the arrow, whose tip touches the ring around the part.
void draw_card(ImDrawList* dl, const ImRect& card, const ImRect& target, Side side) {
    const facet::Theme& t = facet::T();
    const float radius = facet::Px(t.radii.popover);
    const float size = facet::Px(kArrowUnits);
    const float hairline = facet::HairlineThickness();
    const ImU32 fill = facet::ToU32(t.colors.ElevatedSurface(3));
    const ImU32 line = facet::ToU32(t.colors.separator);
    facet::DrawElevation(dl, card.Min, card.Max, radius, 3);
    facet::FillRect(dl, card.Min, card.Max, fill, radius);
    facet::StrokeRect(dl, card.Min, card.Max, line, radius, hairline);

    const bool upright = side != Side::Right;
    const float lo = (upright ? card.Min.x : card.Min.y) + radius + size;
    const float hi = (upright ? card.Max.x : card.Max.y) - radius - size;
    const float at = std::round(std::clamp(upright ? target.GetCenter().x : target.GetCenter().y, lo, std::max(lo, hi)));
    // The base lies inside the card's edge, so the hairline under it is gone.
    ImVec2 tip(card.Min.x - size, at);
    ImVec2 a(card.Min.x + hairline, at + size);
    ImVec2 b(card.Min.x + hairline, at - size);
    if (upright) {
        const float edge = side == Side::Below ? card.Min.y : card.Max.y;
        const float out = side == Side::Below ? -1.0F : 1.0F;
        tip = ImVec2(at, edge + out * size);
        a = ImVec2(at - out * size, edge - out * hairline);
        b = ImVec2(at + out * size, edge - out * hairline);
    }
    dl->AddTriangleFilled(a, tip, b, fill);
    dl->AddLine(a, tip, line, hairline);
    dl->AddLine(tip, b, line, hairline);
}

// Why not a Facet popover: its glass takes the color of what is behind it, and over the dimmed
// window in the dark theme that is black on black, arrow included.
void bubble(AppState& state, Mark m, int count, const ImRect& target, const ImRect& window) {
    const facet::Theme& t = facet::T();
    const bool last = g.step == count - 1;
    const char* const skip = trl("Skip tour");
    const char* const back = trl("Back");
    const char* const next = last ? trl("Done") : trl("Next");
    const float forward = button_width(next) + (g.step > 0 ? button_width(back) + t.spacing.sm : 0.0F);
    const float padding = facet::Px(t.spacing.lg);
    const bool in_page = m == Mark::Profiles || m == Mark::Clean;
    const float units = std::max(in_page ? kPageBubbleUnits : kBubbleUnits, forward + 2.0F * t.spacing.lg +
                                                   (last ? 0.0F : button_width(skip) + t.spacing.lg));
    const float margin = facet::Px(t.overlay.viewportMargin);
    const float width = std::min(std::round(facet::Px(units)), window.GetWidth() - 2.0F * margin);

    // The height comes from the frame before; the first frame of a step is laid out unseen.
    const struct {
        int step;
        std::uint32_t texts;
        float scale;
        float width;
    } drawn_for{g.step, i18n::generation(), facet::Scale(), width};
    const ImGuiID key = ImHashData(&drawn_for, sizeof(drawn_for));
    const bool measured = g.height_key == key;
    const float height = measured ? g.height : facet::Px(160.0F);

    const float reach = facet::Px(kArrowUnits + 2.0F);  // the ring lies between the arrow and the part
    Side side = in_page || m == Mark::TitleItems ? Side::Below : Side::Right;
    if (side == Side::Below && target.Max.y + reach + height > window.Max.y - margin &&
        target.Min.y - reach - height >= window.Min.y + margin) {
        side = Side::Above;
    }
    ImVec2 pos(target.Max.x + reach, target.GetCenter().y - height * 0.5F);
    if (side != Side::Right) {
        pos = ImVec2(target.GetCenter().x - width * 0.5F,
                     side == Side::Below ? target.Max.y + reach : target.Min.y - reach - height);
    }
    pos.x = std::round(std::max(window.Min.x + margin, std::min(pos.x, window.Max.x - margin - width)));
    pos.y = std::round(std::max(window.Min.y + margin, std::min(pos.y, window.Max.y - margin - height)));
    const ImRect card(pos, ImVec2(pos.x + width, pos.y + height));
    g_placement = {card.Min, card.Max, target.Min, target.Max};

    int to = g.step;
    bool leave = false;
    // Every step has a window of its own: it opens with the keyboard on its main button.
    char id[32];
    std::snprintf(id, sizeof(id), "##tour-bubble-%d", g.step);
    ImGui::SetNextWindowPos(card.Min);
    ImGui::SetNextWindowSize(card.GetSize());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padding, padding));
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                  ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float seen = facet::Tween(ImGui::GetID("##seen"), 0, measured ? 1.0F : 0.0F, t.motion.durationStandard);
        const float slide = (1.0F - seen) * facet::Px(t.spacing.sm);
        const facet::DrawGroup group(dl, measured ? seen : 0.0F, 1.0F, card.Min,
                                     side == Side::Right ? ImVec2(slide, 0.0F) : ImVec2(0.0F, side == Side::Below ? slide : -slide));
        dl->PushClipRect(window.Min, window.Max, false);
        draw_card(dl, card, target, side);
        dl->PopClipRect();

        facet::BeginStack("##head", {.orientation = facet::Orientation::Horizontal,
                                     .align = facet::LayoutAlign::Center,
                                     .width = facet::AvailableWidthUnits()});
        facet::StyledText(trf("{step} of {total}", g.step + 1, count).c_str(),
                          {.style = facet::TextStyle::Footnote, .secondary = true});
        facet::StackSpacer();
        if (facet::IconButton(trl("Close"), facet::Icon("close"), {.size = facet::ControlSize::Small})) {
            leave = true;
        }
        facet::EndStack();
        facet::StyledText(title(m), {.style = facet::TextStyle::Headline, .wrap = true});
        facet::StyledText(text(m), {.wrap = true});
        ImGui::Spacing();
        // Without "Skip tour" the cursor moves right: a row that begins with a spacer comes out too wide.
        if (last) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - facet::Px(forward));
        }
        facet::BeginStack("##actions", {.orientation = facet::Orientation::Horizontal,
                                        .width = last ? 0.0F : facet::AvailableWidthUnits()});
        if (!last) {
            if (facet::Button(skip, {.variant = facet::ButtonVariant::Plain})) {
                leave = true;
            }
            facet::StackSpacer();
        }
        if (g.step > 0 && facet::Button(back)) {
            --to;
        }
        if (facet::Button(next, {.variant = facet::ButtonVariant::Primary})) {
            ++to;
        }
        ImGui::SetItemDefaultFocus();
        facet::EndStack();
        g.height = std::round(ImGui::GetItemRectMax().y - card.Min.y + padding);
        g.height_key = key;
    }
    // A click beside the bubble takes the keyboard from it: it comes back at once, so Tab, Enter
    // and Escape keep working.
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        ImGui::SetWindowFocus();
    }
    ImGui::End();

    if (escape_pressed()) {
        leave = true;
    }
    if (to == g.step && enter_pressed()) {
        ++to;
    }
    if (leave || to >= count) {
        finish(state);
    } else if (to != g.step) {
        go(state, to);
    }
}

void open_when_ready(AppState& state) {
    if (state.tour_seen) {
        return;
    }
    const bool ready = !translations_intro_pending(state) &&
                       !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    g.waited = ready ? g.waited + ImGui::GetIO().DeltaTime : 0.0F;
    if (g.waited >= kOpenAfterSeconds) {
        start(state);
    }
}

}  // namespace

void mark(Mark what) {
    MarkRect& m = g_marks[static_cast<std::size_t>(what)];
    const ImRect item(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    if (m.frame == ImGui::GetFrameCount()) {
        m.rect.Add(item);
    } else {
        m = {item, ImGui::GetFrameCount()};
    }
    // A part of a page that is scrolled away comes into view with its bubble.
    if (g.open && g.step != kWelcome && what == g.shown) {
        ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleEdgeY);
    }
}

void start(AppState& state) {
    g = Tour{};
    g.open = true;
    g.from = state.current_page;
}

bool active() { return g.open; }

bool pending(const AppState& state) { return g.open || !state.tour_seen; }

int step() { return g.open ? g.step : -2; }
int step_count(const AppState& state) { return static_cast<int>(steps(state).size()); }
const Placement& placement() { return g_placement; }

void show_step(AppState& state, int step) {
    start(state);
    if (step >= 0) {
        go(state, step);
    }
}

void reset() { g = Tour{}; }

void draw(AppState& state, float bar_bottom) {
    if (!g.open) {
        open_when_ready(state);
    }
    const bool bubbles = g.open && g.step != kWelcome;
    welcome(state);
    if (!bubbles) {
        return;
    }

    const std::vector<Mark> all = steps(state);
    g.step = std::min(g.step, static_cast<int>(all.size()) - 1);
    const Mark m = all[static_cast<std::size_t>(g.step)];
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImRect window(viewport->Pos, ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y));
    ImRect target = shown(m) ? rect_of(m).rect : ImRect(window.GetCenter(), window.GetCenter());
    target.Expand(facet::Px(facet::T().spacing.xs));
    // In a low window the summary lies over the lower profile cards: the ring ends above it.
    if (m == Mark::Profiles && shown(Mark::Clean)) {
        const float summary = rect_of(Mark::Clean).rect.Min.y - facet::Px(facet::T().spacing.xs);
        target.Max.y = std::max(target.Min.y, std::min(target.Max.y, summary));
    }
    target.ClipWith(window);
    dim(target);

    // The buttons of the title bar on their own, so the bar can still move the window, and all under
    // the bar but for the band that resizes the window.
    if (shown(Mark::TitleItems)) {
        cover("##tour-cover-bar", rect_of(Mark::TitleItems).rect);
    }
    const float band = facet::Px(facet::T().containers.resizeBorder);
    cover("##tour-cover", ImRect(window.Min.x + band, bar_bottom, window.Max.x - band, window.Max.y - band));
    bubble(state, m, static_cast<int>(all.size()), target, window);
}

}  // namespace stc::ui::tour
