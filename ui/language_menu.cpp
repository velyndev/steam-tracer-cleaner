#include "ui/language_menu.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <facet/facet.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/app_state.hpp"
#include "app/translations.hpp"
#include "core/i18n/i18n.hpp"
#include "ui/appearance.hpp"
#include "ui/assets.hpp"
#include "ui/common.hpp"
#include "ui/flags.hpp"
#include "ui/language.hpp"
#include "ui/tour.hpp"

namespace stc::ui {
namespace {

namespace files = stc::app::translations;
using i18n::PoEntry;
using stc::app::AppState;

constexpr float kFlagUnits = 14.0F;

// --- Corrections: state ------------------------------------------------------------------------

enum class Show : int { All, Corrected, Untranslated };

struct Corrections {
    bool open = false;
    std::string language;               // the one the entries below belong to
    std::vector<PoEntry> entries;       // as shipped
    std::vector<std::string> haystack;  // lower-case English and translation of each entry
    std::map<std::size_t, std::vector<std::string>> mine;  // entry -> the user's text
    std::string query;
    Show show = Show::All;
    std::vector<int> shown;
    std::vector<std::string> labels;    // of `shown`
    bool filter = true;                 // `shown` is out of date
    int row = -1;                       // into `shown`
    int editing = -1;                   // the entry the fields hold
    std::vector<std::string> fields;
    std::string error;
};
Corrections g;

bool g_menu_open = false;
ShellRect g_menu_button;
bool g_intro_open = false;

std::string one_line(std::string text) {
    std::replace(text.begin(), text.end(), '\n', ' ');
    return text;
}

const std::vector<std::string>& current_text(std::size_t entry) {
    const auto it = g.mine.find(entry);
    return it != g.mine.end() ? it->second : g.entries[entry].str;
}

void index_entry(std::size_t i) {
    std::string text = g.entries[i].id + "\n" + g.entries[i].id_plural;
    for (const std::string& s : current_text(i)) {
        text += "\n" + s;
    }
    g.haystack[i] = to_lower(text);
}

void load(const AppState& state, const std::string& language) {
    g.language = language;
    g.entries = files::shipped(state, language);
    g.haystack.assign(g.entries.size(), {});
    g.mine.clear();
    std::map<std::pair<std::string, std::string>, std::size_t> index;
    for (std::size_t i = 0; i < g.entries.size(); ++i) {
        index[{g.entries[i].context, g.entries[i].id}] = i;
    }
    for (PoEntry& e : files::corrections(state, language)) {
        const auto it = index.find({e.context, e.id});
        // One that the project took over, or whose text is gone, needs no correction any more.
        if (it != index.end() && e.str != g.entries[it->second].str) {
            g.mine[it->second] = std::move(e.str);
        }
    }
    for (std::size_t i = 0; i < g.entries.size(); ++i) {
        index_entry(i);
    }
    g.filter = true;
    g.row = -1;
    g.editing = -1;
}

std::vector<PoEntry> my_entries() {
    std::vector<PoEntry> out;
    for (const auto& [i, text] : g.mine) {
        PoEntry e = g.entries[i];
        e.str = text;
        e.fuzzy = false;
        out.push_back(std::move(e));
    }
    return out;
}

void store(const AppState& state) {
    if (!files::save_corrections(state, g.language, my_entries())) {
        facet::ShowToast(tr("The corrections could not be saved"), {.tone = facet::Tone::Destructive});
    }
    language::reload();
}

void run_filter() {
    g.filter = false;
    const int kept = g.row >= 0 && g.row < static_cast<int>(g.shown.size()) ? g.shown[static_cast<std::size_t>(g.row)] : -1;
    const std::string wanted = to_lower(g.query);
    g.shown.clear();
    g.labels.clear();
    g.row = -1;
    for (std::size_t i = 0; i < g.entries.size(); ++i) {
        if (g.show == Show::Corrected && g.mine.count(i) == 0) {
            continue;
        }
        if (g.show == Show::Untranslated && !current_text(i).empty()) {
            continue;
        }
        if (!wanted.empty() && g.haystack[i].find(wanted) == std::string::npos) {
            continue;
        }
        if (static_cast<int>(i) == kept) {
            g.row = static_cast<int>(g.shown.size());
        }
        g.shown.push_back(static_cast<int>(i));
        const std::vector<std::string>& text = current_text(i);
        g.labels.push_back(one_line(text.empty() || text.back().empty() ? g.entries[i].id : text.back()) + "###" +
                           std::to_string(i));
    }
}

void edit(int entry) {
    g.editing = entry;
    g.error.clear();
    g.fields.clear();
    if (entry < 0) {
        return;
    }
    const PoEntry& e = g.entries[static_cast<std::size_t>(entry)];
    const i18n::Language* language = i18n::find_language(g.language);
    g.fields = current_text(static_cast<std::size_t>(entry));
    g.fields.resize(e.id_plural.empty() || language == nullptr ? 1 : static_cast<std::size_t>(language->plural_forms));
}

// The names in braces of the English text, as the user has to keep them.
std::string placeholders(const PoEntry& e) {
    const std::string& text = e.id_plural.empty() ? e.id : e.id_plural;
    std::string out;
    for (std::size_t at = text.find('{'); at != std::string::npos; at = text.find('{', at + 1)) {
        const std::size_t end = text.find('}', at);
        if (end == std::string::npos) {
            break;
        }
        const std::string name = text.substr(at, end - at + 1);
        if (out.find(name) == std::string::npos) {
            out += (out.empty() ? "" : ", ") + name;
        }
    }
    return out;
}

// --- Corrections: dialog -----------------------------------------------------------------------

// Which counts a plural field stands for, by example: "1", "2, 3, 4", "5, 6, 7".
std::string example_counts(std::size_t form) {
    std::string out;
    int found = 0;
    for (int n = 1; n <= 30 && found < 3; ++n) {
        if (static_cast<std::size_t>(i18n::plural_index(g.language, n)) != form) {
            continue;
        }
        out += (out.empty() ? "" : ", ") + std::to_string(n);
        ++found;
    }
    return out;
}

void editor(const AppState& state) {
    if (g.editing < 0) {
        facet::EmptyState(trl("Choose a text"),
                          {.message = tr("Search for the wrong text as you see it in the app, then choose it in the list."),
                           .icon = facet::Icon("edit")});
        return;
    }
    const auto index = static_cast<std::size_t>(g.editing);
    const PoEntry& e = g.entries[index];
    facet::StyledText(tr("English"), {.style = facet::TextStyle::Footnote, .secondary = true});
    facet::StyledText((e.id_plural.empty() ? e.id : e.id_plural).c_str(), {.wrap = true});
    ImGui::Spacing();
    const std::string keep = placeholders(e);
    const std::string help = keep.empty() ? std::string() : trf("Keep these parts exactly as they are: {parts}", keep);
    for (std::size_t i = 0; i < g.fields.size(); ++i) {
        const bool last = i + 1 == g.fields.size();
        const std::string label = g.fields.size() == 1
                                      ? std::string(trl("Translation"))
                                      : trf("Translation for {counts}", example_counts(i)) + "###form" + std::to_string(i);
        facet::TextArea(label.c_str(), &g.fields[i],
                        {.minLines = g.fields.size() > 1 ? 1 : 3,
                         .maxLines = g.fields.size() > 1 ? 3 : 6,
                         .error = last && !g.error.empty() ? g.error.c_str() : nullptr,
                         .helpText = last && !help.empty() ? help.c_str() : nullptr});
    }
    ImGui::Spacing();
    std::vector<std::string> before = current_text(index);
    before.resize(g.fields.size());
    const bool changed = g.fields != before;
    ImGui::BeginDisabled(!changed);
    if (facet::Button(trl("Use this translation"), {.variant = facet::ButtonVariant::Primary})) {
        PoEntry candidate = e;
        candidate.str = g.fields;
        if (std::any_of(g.fields.begin(), g.fields.end(), [](const std::string& s) { return s.empty(); })) {
            g.error = tr("Enter a translation.");
        } else if (!i18n::usable(candidate, g.language)) {
            g.error = keep.empty() ? std::string(tr("A translation cannot contain braces or two # in a row."))
                                   : trf("The translation needs these parts, unchanged: {parts}", keep);
        } else {
            g.error.clear();
            if (g.fields == e.str) {
                g.mine.erase(index);
            } else {
                g.mine[index] = g.fields;
            }
            index_entry(index);
            g.filter = true;
            store(state);
        }
    }
    ImGui::EndDisabled();
    if (g.mine.count(index) != 0) {
        ImGui::SameLine();
        if (facet::Button(trl("Undo my correction"))) {
            g.mine.erase(index);
            index_entry(index);
            g.filter = true;
            edit(g.editing);
            store(state);
        }
    }
}

void send() {
    const std::vector<PoEntry> entries = my_entries();
    bool complete = false;
    const std::string url = files::issue_url(g.language, entries, &complete);
    if (!complete) {
        ImGui::SetClipboardText(i18n::write_po(entries).c_str());
        facet::ShowToast(tr("The corrections are in the clipboard. Paste them into the issue on GitHub."), {.duration = 12.0F});
    }
    open_url(url);
}

void corrections_dialog(const AppState& state) {
    if (g.open && g.language != i18n::current_language()) {
        if (i18n::find_language(i18n::current_language()) == nullptr || i18n::current_language() == "en") {
            g.open = false;
        } else {
            load(state, i18n::current_language());
        }
    }
    const float window_w = ImGui::GetMainViewport()->WorkSize.x / facet::Scale();
    const float window_h = ImGui::GetMainViewport()->WorkSize.y / facet::Scale();
    const float width = std::min(820.0F, window_w - 48.0F);
    if (!facet::BeginModal(trl("Correct a translation"), &g.open, {.width = width})) {
        return;
    }
    if (g.filter) {
        run_filter();
    }

    facet::StyledText(tr("Your corrections show at once on this PC. Send them to the project so that everyone gets them."),
                      {.secondary = true, .wrap = true});
    ImGui::Spacing();

    const float gap = facet::T().spacing.lg;
    const float left = std::floor((facet::AvailableWidthUnits() - gap) * 0.46F);
    const float right = facet::AvailableWidthUnits() - gap - left;
    const int rows = std::clamp(static_cast<int>((window_h - 380.0F) / 32.0F), 5, 12);

    ImGui::BeginGroup();
    if (facet::SearchField("##query", &g.query, {.placeholder = tr("Search for a text"), .width = left})) {
        g.filter = true;
    }
    int show = static_cast<int>(g.show);
    const char* const filters[] = {trl("All##corrections-filter"), trl("Corrected##corrections-filter"),
                                   trl("Not translated##corrections-filter")};
    if (facet::SegmentedControl("##show", &show, filters, {.width = left})) {
        g.show = static_cast<Show>(show);
        g.filter = true;
    }
    if (g.filter) {
        run_filter();
    }
    const auto item = [](void*, int i, facet::ChoiceItem* out) -> bool {
        const auto row = static_cast<std::size_t>(i);
        out->label = g.labels[row].c_str();
        if (g.mine.count(static_cast<std::size_t>(g.shown[row])) != 0) {
            out->icon = facet::Icon("edit");
        }
        return true;
    };
    facet::ListBox("##texts", &g.row, static_cast<int>(g.shown.size()), item, nullptr,
                   {.visibleRows = rows, .emptyText = tr("No text matches"), .width = left});
    ImGui::EndGroup();
    const float height = ImGui::GetItemRectSize().y;
    if (g.row >= 0 && g.shown[static_cast<std::size_t>(g.row)] != g.editing) {
        edit(g.shown[static_cast<std::size_t>(g.row)]);
    }

    ImGui::SameLine(0.0F, facet::Px(gap));
    if (facet::BeginScrollArea("##editor", {.width = right, .height = height / facet::Scale()})) {
        editor(state);
        facet::EndScrollArea();
    }

    ImGui::Spacing();
    facet::BeginStack("##corrections-actions", {.orientation = facet::Orientation::Horizontal,
                                                .align = facet::LayoutAlign::Center,
                                                .width = facet::AvailableWidthUnits()});
    const std::string file = files::edit_url(g.language);
    facet::Link(trl("Edit the whole file on GitHub"), {.url = file.c_str()});
    facet::StackSpacer();
    ImGui::BeginDisabled(g.mine.empty());
    const std::string label = g.mine.empty() ? std::string(trl("Send to GitHub###send-corrections"))
                                             : trn("Send {n} correction to GitHub", "Send {n} corrections to GitHub",
                                                   static_cast<int>(g.mine.size())) + "###send-corrections";
    if (facet::Button(label.c_str(), {.variant = facet::ButtonVariant::Primary, .icon = facet::Icon("external-link")})) {
        send();
    }
    ImGui::EndDisabled();
    facet::EndStack();
    facet::EndModal();
}

// --- Introduction ------------------------------------------------------------------------------

// Why the tiles are in the dialog and not only described: the reader can take the new language
// right there, and the dialog itself then shows what it looks like.
void intro_dialog(AppState& state) {
    if (!state.translations_intro_seen) {
        g_intro_open = true;
    }
    const bool was_open = g_intro_open;
    bool done = false;
    if (facet::BeginModal(trl("Choose your language"), &g_intro_open,
                          {.width = std::min(620.0F, ImGui::GetMainViewport()->WorkSize.x / facet::Scale() - 48.0F)})) {
        facet::StyledText(tr("Steam Tracer Cleaner is now translated. You can change the language and the theme at any "
                             "time with the flag button at the top right."),
                          {.wrap = true});
        ImGui::Spacing();
        draw_language_tiles(state, 3);
        ImGui::Spacing();
        (void)facet::InlineAlert(
            trl("The translations are AI generated"), nullptr,
            tr("They can contain mistakes. To fix one, choose \"Correct a translation\" under the flag button. The "
               "corrected text shows at once, and you can send it to the project on GitHub for everyone."),
            {.tone = facet::Tone::Warning});
        ImGui::Spacing();
        facet::BeginStack("##intro-actions", {.orientation = facet::Orientation::Horizontal, .width = facet::kFill});
        facet::StackSpacer();
        if (facet::Button(trl("Done"), {.variant = facet::ButtonVariant::Primary})) {
            done = true;
        }
        facet::EndStack();
        facet::EndModal();
    }
    if (done) {
        g_intro_open = false;
    }
    if (was_open && !g_intro_open) {
        state.translations_intro_seen = true;
        state.save_app_settings();
    }
}

// --- Tiles -------------------------------------------------------------------------------------

// One language: a row with its flag, its own name and a check mark. `code` empty for "follow
// Windows". Drawn here because no Facet row takes a picture.
bool language_tile(const char* code, const char* name, bool selected, float width) {
    const facet::Theme& t = facet::T();
    const facet::Colors& c = t.colors;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImGuiID id = window->GetID(*code == '\0' ? "windows" : code);
    const ImVec2 pos = window->DC.CursorPos;
    const ImRect rect(pos, ImVec2(pos.x + width, pos.y + facet::Px(30.0F)));
    ImGui::ItemSize(rect.GetSize());
    if (!ImGui::ItemAdd(rect, id)) {
        return false;
    }
    bool hovered = false;
    bool held = false;
    const bool pressed = ImGui::ButtonBehavior(rect, id, &hovered, &held);
    if (hovered) {
        facet::SetHandCursor();
    }

    ImDrawList* dl = window->DrawList;
    const float radius = facet::Px(t.radii.element);
    const float hover = facet::Smooth(id, 0, hovered || held ? 1.0F : 0.0F, 18.0F);
    if (selected) {
        facet::FillRect(dl, rect.Min, rect.Max, facet::ToU32(c.accentSubtle), radius);
    }
    if (hover > 0.0F) {
        const ImVec4 tint = held ? c.fill[1] : c.fill[2];
        facet::FillRect(dl, rect.Min, rect.Max, facet::ToU32(facet::WithAlpha(tint, tint.w * hover)), radius);
    }
    if (ImGui::GetFocusID() == id && GImGui->NavCursorVisible) {
        const float ring = facet::Px(t.metrics.focusRingWidth);
        facet::StrokeRect(dl, ImVec2(rect.Min.x + ring * 0.5F, rect.Min.y + ring * 0.5F),
                          ImVec2(rect.Max.x - ring * 0.5F, rect.Max.y - ring * 0.5F), facet::ToU32(c.focusRing), radius, ring);
    }

    const float pad = facet::Px(t.spacing.sm);
    const float flag_h = facet::Px(kFlagUnits);
    const float flag_w = std::round(flag_h * 4.0F / 3.0F);
    const float middle = (rect.Min.y + rect.Max.y) * 0.5F;
    const float check = facet::Px(14.0F);
    if (*code == '\0') {
        const float d = facet::Px(16.0F);
        facet::DrawIcon(dl, facet::Icon("monitor"), ImVec2(rect.Min.x + pad + (flag_w - d) * 0.5F, std::round(middle - d * 0.5F)),
                        d, facet::ToU32(c.labelSecondary));
    } else {
        draw_flag(dl, code, ImVec2(rect.Min.x + pad + flag_w * 0.5F, middle), flag_h);
    }
    facet::PushTextStyle(facet::TextStyle::Body);
    const float x = rect.Min.x + pad + flag_w + pad;
    const float right = rect.Max.x - pad - (selected ? check + facet::Px(t.spacing.xs) : 0.0F);
    const ImVec2 size = ImGui::CalcTextSize(name);
    const ImVec2 at(x, std::round(middle - size.y * 0.5F));
    ImGui::PushStyleColor(ImGuiCol_Text, c.label);
    ImGui::RenderTextEllipsis(dl, at, ImVec2(right, rect.Max.y), right, name, nullptr, &size);
    ImGui::PopStyleColor();
    facet::PopTextStyle();
    if (selected) {
        facet::DrawIcon(dl, facet::Icon("check"), ImVec2(rect.Max.x - pad - check, std::round(middle - check * 0.5F)), check,
                        facet::ToU32(c.accentText));
    }
    return pressed;
}

}  // namespace

void draw_language_tiles(AppState& state, int columns) {
    const float gap = facet::Px(facet::T().spacing.xs);
    const float width = std::floor((ImGui::GetContentRegionAvail().x - gap * static_cast<float>(columns - 1)) /
                                   static_cast<float>(columns));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, facet::Px(2.0F)));
    ImGui::PushID("languages");
    int column = 0;
    const auto tile = [&](const char* code, const char* name) {
        if (column != 0) {
            ImGui::SameLine(0.0F, gap);
        }
        column = (column + 1) % columns;
        if (language_tile(code, name, state.language == code, width)) {
            language::choose(state, code);
        }
    };
    tile("", tr("Same as Windows"));
    for (const i18n::Language& l : i18n::languages()) {
        tile(l.code, l.native_name);
    }
    ImGui::PopID();
    ImGui::PopStyleVar();
}

// Why the flag is the button: it is the one sign for "language" that also reads for someone who
// cannot read the language the app happens to show.
void draw_language_menu(AppState& state) {
    if (facet::IconButton(trl("Language and theme##language-menu"), assets::app_icon_slot(), {.selected = g_menu_open})) {
        g_menu_open = !g_menu_open;
    }
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    g_menu_button = {min, max};
    tour::mark(tour::Mark::TitleItems);
    std::string code = i18n::current_language();
    if (i18n::find_language(code) == nullptr) {
        code = "en";
    }
    draw_flag(ImGui::GetWindowDrawList(), code, ImVec2((min.x + max.x) * 0.5F, (min.y + max.y) * 0.5F), facet::Px(kFlagUnits));

    if (!facet::BeginPopover("##language-popover", &g_menu_open,
                             {.placement = facet::PopoverPlacement::Below, .arrow = false, .width = 360.0F})) {
        return;
    }
    facet::StyledText(tr("Theme"), {.style = facet::TextStyle::Footnote, .secondary = true});
    facet::ThemeMode mode = to_facet(state.theme_mode);
    if (facet::ThemeModeControl("##theme-mode", &mode, {.width = facet::AvailableWidthUnits()})) {
        state.theme_mode = from_facet(mode);
        state.save_app_settings();
    }
    ImGui::Spacing();
    facet::StyledText(tr("Language"), {.style = facet::TextStyle::Footnote, .secondary = true});
    draw_language_tiles(state, 2);
    if (i18n::current_language() != "en") {
        ImGui::Spacing();
        facet::Separator();
        ImGui::Spacing();
        facet::StyledText(tr("The translations are AI generated and can contain mistakes."),
                          {.style = facet::TextStyle::Footnote, .secondary = true, .wrap = true});
        if (facet::Button(trl("Correct a translation"), {.icon = facet::Icon("edit"), .width = facet::kFill})) {
            g_menu_open = false;
            open_translation_corrections(state);
        }
    }
    facet::EndPopover();
}

void draw_translation_dialogs(AppState& state) {
    intro_dialog(state);
    corrections_dialog(state);
}

bool translation_dialog_open() { return g.open || g_intro_open; }

bool translations_intro_pending(const AppState& state) {
    return !state.translations_intro_seen || g_intro_open;
}

void open_translation_corrections(AppState& state) {
    g = Corrections{};
    load(state, i18n::current_language());
    g.open = true;
}

ShellRect language_menu_button() { return g_menu_button; }

void open_language_menu() { g_menu_open = true; }

bool language_menu_open() { return g_menu_open; }

void reset_language_menu() {
    g = Corrections{};
    g_menu_open = false;
    g_intro_open = false;
}

void capture_open_corrections(AppState& state, const char* query) {
    open_translation_corrections(state);
    g.query = query;
    run_filter();
    if (!g.shown.empty()) {
        g.row = 0;
    }
}

}  // namespace stc::ui
