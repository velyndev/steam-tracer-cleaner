#include "ui/pages/cleanup_page.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <facet/facet.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "app/app_state.hpp"
#include "core/appid_map.hpp"
#include "core/dry_run.hpp"
#include "core/i18n/i18n.hpp"
#include "core/targets.hpp"
#include "ui/common.hpp"
#include "ui/pages/cleanup_state.hpp"
#include "ui/pages/cleanup_view.hpp"
#include "ui/tour.hpp"

// --- Shared helpers (cleanup_view.hpp) -------------------------------------------------------------

namespace stc::ui::pages::cleanup {

float units(float pixels) {
    return pixels / facet::Scale();
}

float line_height(facet::TextStyle style) {
    return facet::MeasureText(style, "Ag").y;  // i18n: not shown
}

// The cursor already sits ItemSpacing.y under the previous item, and a Dummy adds that once more.
// It moves the cursor back up to the item's bottom edge first (never down, which Dear ImGui
// reports as growing the window without an item) and always ends with an item.
void gap(float design_units) {
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float height = facet::Px(design_units) - spacing;  // the Dummy adds `spacing` after itself
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - spacing + std::min(0.0F, height));
    ImGui::Dummy(ImVec2(0.0F, std::max(0.0F, height)));
}

void reset_line_baseline() {
    ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset = 0.0F;
}

std::string items_text(std::uint64_t n) {
    return trn("{n} item", "{n} items", static_cast<std::int64_t>(n));
}

std::string clean_items_text(std::uint64_t n) {
    return trn("Clean {n} item", "Clean {n} items", static_cast<std::int64_t>(n));
}

std::string included_saves_text(const stc::app::AppState& state) {
    if (!state.selected_target_ids.contains("steam.userdata") || is_game_reset(state)) {
        return {};
    }
    const AccountCounts counts = account_counts(state);
    const int affected = counts.total - counts.excluded;
    if (affected <= 0) {
        return {};
    }
    return trn("The game saves of {n} account are included.", "The game saves of {n} accounts are included.", affected);
}

const char* backup_text(bool backup_first) {
    return backup_first ? tr("A backup is saved in Backups, so you can restore everything.")
                        : tr("No backup is made, so this cannot be undone.");
}

void add_sentence(std::string& paragraph, std::string_view sentence) {
    // Chinese and Japanese put no space after their full stop.
    if (!paragraph.empty() && !sentence.empty() && !paragraph.ends_with("\xE3\x80\x82")) {
        paragraph += ' ';
    }
    paragraph += sentence;
}

AccountCounts account_counts(const stc::app::AppState& state) {
    AccountCounts counts;
    counts.total = static_cast<int>(state.accounts.size());
    for (const auto& account : state.accounts) {
        if (state.ignore_list.preserves_account(account.steamid64)) {
            ++counts.excluded;
        }
    }
    return counts;
}

void update_shares(const stc::app::AppState& state, PageState& ps) {
    if (ps.shares_version == ps.plan_version) {
        return;
    }
    ps.shares_version = ps.plan_version;
    ps.shares.clear();
    if (!state.last_plan) {
        return;
    }
    for (const auto& step : state.last_plan->steps) {
        auto& share = ps.shares[step.target_id];
        share.bytes += step.op.size_bytes;
        ++share.steps;
    }
}

bool plan_is_current(PlanStatus status) {
    return status == PlanStatus::Ready;
}

void request_run(stc::app::AppState& state, PageState& ps) {
    // A dialog when the cleanup cannot be undone, or for Full Wipe when Settings asks for one.
    const bool needs_confirm = !ps.backup_first || (is_full_wipe(state) && state.confirm_full_wipe);
    if (needs_confirm) {
        ps.confirm_open = true;
    } else {
        start_cleanup(state, ps, ps.backup_first);
    }
}

}  // namespace stc::ui::pages::cleanup

namespace stc::ui::pages {
namespace {

using stc::app::AppState;
using namespace stc::ui::pages::cleanup;

// Profile cards sit four in a row from this content width (units) while their names fit, else two
// by two.
constexpr float kFourCardWidth = 800.0F;

// What a profile means for the person in plain words, derived from its targets.
const char* profile_consequence(const stc::core::Profile& profile) {
    const auto has = [&](const char* id) {
        return std::find(profile.target_ids.begin(), profile.target_ids.end(), id) != profile.target_ids.end();
    };
    const bool signs_out = has("steam.config_vdf") || has("steam.local_vdf") || has("steam.loginusers") ||
                           has("steam.reg.autologin");
    const bool saves = has("steam.userdata");
    const bool game_only = profile.name == "Game Reset";  // i18n: not shown
    if (saves && game_only) {
        return tr("Removes saves of the games you pick. You stay signed in.");
    }
    if (signs_out && saves) {
        return tr("Signs accounts out and removes their saves.");
    }
    if (signs_out) {
        return tr("Signs accounts out. Game saves stay.");
    }
    if (saves) {
        return tr("Removes local game saves. You stay signed in.");
    }
    return tr("You stay signed in. Game saves stay.");
}

// The width of the text inside one of `columns` option cards, as facet::OptionCardGroup lays them
// out: spacing.md between the cards and as padding inside them.
float card_text_width(float width_px, int columns) {
    const float md = std::round(facet::Px(facet::T().spacing.md));
    const auto n = static_cast<float>(columns);
    return std::max(1.0F, std::floor((width_px - md * (n - 1.0F)) / n) - md * 2.0F);
}

void draw_profile_section(AppState& state, float width_px) {
    if (state.profiles.empty()) {
        return;
    }
    const facet::Theme& t = facet::T();
    const ImVec2 row = ImGui::GetCursorScreenPos();
    facet::StyledText(tr("Profile"), {.style = facet::TextStyle::Headline});
    const ImVec2 after = ImGui::GetCursorScreenPos();
    if (profile_modified(state)) {
        // The pill says the ticked set left the profile; the link puts it back. Both sit on the
        // heading row, next to the cards they refer to.
        const float title_w = facet::MeasureText(facet::TextStyle::Headline, tr("Profile")).x;
        const float title_h = line_height(facet::TextStyle::Headline);
        const float pill_h = stc::ui::small_pill_height();
        reset_line_baseline();
        ImGui::SetCursorScreenPos(
            ImVec2(row.x + title_w + facet::Px(t.spacing.sm), row.y + (title_h - pill_h) * 0.5F));
        facet::StatusPill(trl("Modified"), {.size = facet::ControlSize::Small});
        const float link_w = facet::MeasureText(facet::TextStyle::Body, tr("Reset to profile")).x;
        const float body_h = line_height(facet::TextStyle::Body);
        reset_line_baseline();
        ImGui::SetCursorScreenPos(ImVec2(row.x + width_px - link_w, row.y + (title_h - body_h) * 0.5F));
        if (facet::Link(trl("Reset to profile"))) {
            apply_profile(state);
        }
        ImGui::SetCursorScreenPos(after);
    }
    gap(t.spacing.sm);

    std::vector<std::string> names;
    std::vector<std::string> texts;
    names.reserve(state.profiles.size());
    texts.reserve(state.profiles.size());
    for (const auto& profile : state.profiles) {
        names.emplace_back(tr(profile.name.c_str()));
        texts.push_back(std::string(tr(profile.description.c_str())) + "\n\n" + profile_consequence(profile));
    }
    // Four in a row while every name fits beside its radio mark: a cut name would be worse than a
    // second row.
    int columns = units(width_px) >= kFourCardWidth ? 4 : 2;
    const float name_room =
        card_text_width(width_px, columns) - facet::Px(t.metrics.checkboxSize) - facet::Px(t.spacing.sm);
    if (std::any_of(names.begin(), names.end(), [&](const std::string& name) {
            return facet::MeasureText(facet::TextStyle::Headline, name.c_str()).x > name_room;
        })) {
        columns = 2;
    }
    // Facet gives the cards of one row the same height. Empty lines at the end of the shorter texts
    // do the same for the two rows.
    if (static_cast<int>(texts.size()) > columns) {
        const float text_w = card_text_width(width_px, columns);
        const auto height = [&](const std::string& text) {
            return facet::MeasureText(facet::TextStyle::Footnote, text.c_str(), nullptr, text_w).y;
        };
        float tallest = 0.0F;
        for (const auto& text : texts) {
            tallest = std::max(tallest, height(text));
        }
        for (auto& text : texts) {
            for (int line = 0; line < 32 && height(text) < tallest - 0.5F; ++line) {
                text += '\n';
            }
        }
    }
    std::vector<facet::OptionCard> cards;
    cards.reserve(names.size());
    for (std::size_t i = 0; i < names.size(); ++i) {
        cards.push_back({.label = names[i].c_str(), .description = texts[i].c_str()});
    }
    int index = std::clamp(state.selected_profile_index, 0, static_cast<int>(state.profiles.size()) - 1);
    if (facet::OptionCardGroup("##profile", &index, cards, {.columns = columns, .width = units(width_px)})) {
        state.selected_profile_index = index;
        apply_profile(state);
    }
    tour::mark(tour::Mark::Profiles);
}

void draw_full_wipe_alert(AppState& state, float width_px) {
    const AccountCounts counts = account_counts(state);
    std::string message;
    if (counts.total > 0) {
        message = trn("Game saves and settings, controller layouts, screenshots and non-Steam games in the library "
                      "are removed for {affected} of {n} account.",
                      "Game saves and settings, controller layouts, screenshots and non-Steam games in the library "
                      "are removed for {affected} of {n} accounts.",
                      counts.total, i18n::format_number(counts.total - counts.excluded));
        add_sentence(message, counts.excluded > 0 ? trn("{n} excluded account is kept.",
                                                        "{n} excluded accounts are kept.", counts.excluded)
                                                  : std::string(tr("No account is excluded yet.")));
    } else {
        message = tr("Game saves and settings, controller layouts, screenshots and non-Steam games in the library "
                     "are removed for every account that is not excluded.");
    }
    const auto action = facet::InlineAlert(trl("Full Wipe removes personal data###full-wipe"), nullptr, message.c_str(),
                                           {.tone = facet::Tone::Warning,
                                            .actionLabel = trl("Edit exclusions"),
                                            .width = units(width_px)});
    if (action == facet::InlineAlertAction::Action) {
        state.current_page = stc::app::Page::Exclusions;
    }
}

bool parse_appid(const std::string& text, std::uint32_t* out) {
    if (text.empty() || text.size() > 10) {
        return false;
    }
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return false;
        }
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
    }
    if (value == 0 || value > 0xFFFFFFFFULL) {
        return false;
    }
    *out = static_cast<std::uint32_t>(value);
    return true;
}

void draw_games_section(AppState& state, PageState& ps) {
    const facet::Theme& t = facet::T();
    const auto games = stc::core::appid::all_games();
    if (!ps.appids_synced) {
        // Tags hold the chosen AppIDs that are not in the known list.
        ps.other_appids.clear();
        for (const auto appid : state.selected_appids) {
            if (stc::core::appid::find_by_appid(appid) == nullptr) {
                ps.other_appids.push_back(std::to_string(appid));
            }
        }
        ps.appids_synced = true;
    }

    stc::ui::begin_page_card("games", tr("Games to reset"),
                             tr("Only the saves and settings of these games are removed, for every account that is "
                                "not excluded."));

    std::vector<std::string> names;
    std::vector<std::string> details;
    names.reserve(games.size());
    details.reserve(games.size());
    for (const auto& game : games) {
        names.push_back(stc::ui::to_utf8(game.display_name));
        details.push_back(std::to_string(game.appid));
    }
    std::vector<facet::ChoiceItem> items;
    items.reserve(games.size());
    std::array<bool, 64> checked{};
    const std::size_t count = std::min(games.size(), checked.size());
    for (std::size_t i = 0; i < count; ++i) {
        items.push_back({.label = names[i].c_str(), .detail = details[i].c_str()});
        checked[i] = state.selected_appids.contains(games[i].appid);
    }

    // The label column of both fields, wider than the common one when a label needs it.
    float widest = 0.0F;
    for (const char* label : {tr("Known games"), tr("Other AppIDs")}) {
        widest = std::max(widest, facet::MeasureText(facet::TextStyle::Body, label).x);
    }
    const float label_width = std::max(t.layout.labelColumn, std::ceil(units(widest)) + t.spacing.sm);

    bool changed = false;
    facet::BeginSettingsRow(trl("Known games"), {.labelWidth = label_width});
    if (facet::MultiDropdown("##value", std::span<bool>(checked.data(), count),
                             std::span<const facet::ChoiceItem>(items.data(), count),
                             {.placeholder = tr("None chosen"), .searchable = true})) {
        changed = true;
    }
    facet::EndSettingsRow();
    gap(t.spacing.sm);
    const std::string error =
        ps.bad_appid.empty() ? std::string() : trf("\"{entry}\" is not an AppID. Use digits only.", ps.bad_appid);
    facet::BeginSettingsRow(trl("Other AppIDs"), {.labelWidth = label_width});
    if (facet::TagInput("##value", &ps.other_appids,
                        {.placeholder = tr("Type an AppID, then Enter"),
                         .error = error.empty() ? nullptr : error.c_str(),
                         .helpText = tr("The number in the game's store address, for example 730.")})) {
        changed = true;
        ps.bad_appid.clear();
        std::vector<std::string> kept;
        for (const auto& tag : ps.other_appids) {
            std::uint32_t appid = 0;
            if (!parse_appid(tag, &appid)) {
                ps.bad_appid = tag;
                continue;
            }
            // A known game moves into the dropdown instead of staying a tag.
            if (const auto* game = stc::core::appid::find_by_appid(appid)) {
                const auto it = std::find_if(games.begin(), games.end(),
                                             [&](const auto& g) { return g.appid == game->appid; });
                if (it != games.end()) {
                    checked[static_cast<std::size_t>(it - games.begin())] = true;
                }
                continue;
            }
            kept.push_back(std::to_string(appid));
        }
        ps.other_appids = std::move(kept);
    }
    facet::EndSettingsRow();
    stc::ui::end_page_card();

    if (changed) {
        state.selected_appids.clear();
        for (std::size_t i = 0; i < count; ++i) {
            if (checked[i]) {
                state.selected_appids.insert(games[i].appid);
            }
        }
        for (const auto& tag : ps.other_appids) {
            std::uint32_t appid = 0;
            if (parse_appid(tag, &appid)) {
                state.selected_appids.insert(appid);
            }
        }
    }
}

void draw_confirm(AppState& state, PageState& ps) {
    if (!ps.confirm_open || !state.last_plan) {
        ps.confirm_open = false;
        return;
    }
    const auto& plan = *state.last_plan;
    std::string message =
        trn("{n} item ({size}) will be removed.", "{n} items ({size}) will be removed.",
            static_cast<std::int64_t>(plan.steps.size()), stc::ui::format_bytes(plan.total_bytes));
    add_sentence(message, included_saves_text(state));
    add_sentence(message, tr("Steam and any running games are closed first."));
    add_sentence(message, backup_text(ps.backup_first));
    const char* title =
        ps.backup_first ? trl("Run Full Wipe?###confirm-clean") : trl("Clean without a backup?###confirm-clean");
    const std::string confirm = clean_items_text(plan.steps.size()) + "###confirm";
    const auto result = facet::ConfirmDialog(title, &ps.confirm_open, message.c_str(),
                                             {.confirmLabel = confirm.c_str(),
                                              .cancelLabel = trl("Keep everything"),
                                              .destructive = true});
    if (result == facet::DialogResult::Confirmed) {
        start_cleanup(state, ps, ps.backup_first);
    }
}

// The summary card in the page flow at the cursor, kept inside the visible part of the scroll area:
// where it fits it sits between the profiles and the categories; scrolled past, it stays at the top
// edge; below the fold (a short window, an open Game Reset block) it waits at the bottom edge. It is
// a child window, so it draws over the rows that scroll under it and takes their pointer input.
void draw_pinned_summary(AppState& state, PageState& ps, PlanStatus status, float width_px) {
    static float s_height = 0.0F;  // the card's height last frame (px), to place it before drawing
    const facet::Theme& t = facet::T();
    const ImVec2 natural = ImGui::GetCursorScreenPos();
    const ImRect view = ImGui::GetCurrentWindow()->InnerRect;
    float y = natural.y;
    if (s_height > 0.0F) {
        y = std::clamp(natural.y, view.Min.y, std::max(view.Min.y, view.Max.y - s_height));
    }
    y = std::round(y);
    reset_line_baseline();
    ImGui::SetCursorScreenPos(ImVec2(natural.x, y));
    const bool child = ImGui::BeginChild("##summary", ImVec2(width_px, 0.0F),
                                         ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_NavFlattened,
                                         ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
    if (child) {
        // The page background behind the card hides the rows that scroll under it; the band above
        // and below the card is that background too.
        // While the card floats over rows, the band on the side the rows come from fades in, so
        // the rows read as passing under the card instead of being cut off.
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImVec2 min = window->Pos;
        const ImVec2 max(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y);
        const float band_px = std::min(facet::Px(t.spacing.xl), window->Size.y * 0.5F);
        const ImU32 solid = facet::ToU32(t.colors.bg);
        const ImU32 clear = facet::ToU32(ImVec4(t.colors.bg.x, t.colors.bg.y, t.colors.bg.z, 0.0F));
        const bool over_top = y < natural.y - 0.5F;     // pinned to the bottom edge, rows above
        const bool over_bottom = y > natural.y + 0.5F;  // pinned to the top edge, rows below
        const float solid_top = over_top ? min.y + band_px : min.y;
        const float solid_bottom = over_bottom ? max.y - band_px : max.y;
        if (over_top) {
            facet::FillGradientRect(window->DrawList, min, ImVec2(max.x, solid_top), clear, solid);
        }
        facet::FillRect(window->DrawList, ImVec2(min.x, solid_top), ImVec2(max.x, solid_bottom), solid);
        if (over_bottom) {
            facet::FillGradientRect(window->DrawList, ImVec2(min.x, solid_bottom), max, solid, clear);
        }
        // The bands are the page's block gap, so the gaps around the card match every other block.
        stc::ui::page_block_gap();
        draw_summary_card(state, ps, status, width_px);
        tour::mark(tour::Mark::Clean);
        stc::ui::page_block_gap();
    }
    ImGui::EndChild();
    s_height = ImGui::GetItemRectSize().y;
    // The flow continues under the card's place in the page, wherever the card is drawn.
    reset_line_baseline();
    ImGui::SetCursorScreenPos(ImVec2(natural.x, natural.y + s_height));
}

}  // namespace

void draw_cleanup_page(stc::app::AppState& state) {
    stc::ui::page_header(tr("Cleanup"), tr("Pick how much to remove, see what it frees, then clean."));
    if (!state.install) {
        stc::ui::steam_not_found_state(state);
        return;
    }

    PageState& ps = page_state();
    const facet::Theme& t = facet::T();
    if (!ps.initialized) {
        ps.backup_first = state.backup_by_default;
        ps.seen_backup_default = state.backup_by_default;
        ps.initialized = true;
    }
    if (ps.seen_backup_default != state.backup_by_default) {
        // The Settings default changed: the per-run choice follows it.
        ps.seen_backup_default = state.backup_by_default;
        ps.backup_first = state.backup_by_default;
    }
    if (!state.profiles.empty()) {
        state.selected_profile_index =
            std::clamp(state.selected_profile_index, 0, static_cast<int>(state.profiles.size()) - 1);
    }

    PlanStatus status = update_plan(state, ps);
    apply_dev_state(state, ps, status);  // capture-only; no effect when state.dev_state is empty
    if (ps.dev.plan_loading) {
        status = PlanStatus::Building;  // capture-only, as above
    } else if (ps.dev.plan_error) {
        status = PlanStatus::Failed;
    }
    update_shares(state, ps);
    if (ps.dev.nothing) {
        ps.shares.clear();  // capture-only: the "Already clean" state shows no shares
        ps.shares_version = ~0ULL;
    }
    const bool running = run_active(state, ps);

    if (stc::ui::begin_page_body("cleanup-body")) {
        const float width = std::max(1.0F, ImGui::GetContentRegionAvail().x);

        ImGui::BeginDisabled(running);
        draw_profile_section(state, width);
        if (is_full_wipe(state)) {
            stc::ui::page_block_gap();
            draw_full_wipe_alert(state, width);
        }
        if (is_game_reset(state)) {
            stc::ui::page_block_gap();
            draw_games_section(state, ps);
        }
        ImGui::EndDisabled();

        // The summary card brings its own block gaps (see draw_pinned_summary).
        draw_pinned_summary(state, ps, status, width);

        ImGui::BeginDisabled(running);
        draw_targets_section(state, ps, status, width);
        ImGui::EndDisabled();
        // Room under the last card; an item, so the scroll range includes it.
        ImGui::Dummy(ImVec2(0.0F, facet::Px(t.spacing.xl)));
        if (ps.dev.scrolled) {
            ImGui::SetScrollY(ImGui::GetScrollMaxY());  // capture-only (cleanup_dev_states.cpp)
        }
        stc::ui::end_page_body();
    }

    draw_details_drawer(state, ps);
    draw_confirm(state, ps);
}

}  // namespace stc::ui::pages
