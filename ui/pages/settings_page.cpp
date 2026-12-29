#include "ui/pages/settings_page.hpp"

#include <imgui.h>

#include <facet/facet.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "app/app_state.hpp"
#include "app/auto_update.hpp"
#include "core/i18n/i18n.hpp"
#include "core/scheduled_clean.hpp"
#include "core/update_check.hpp"
#include "core/version.hpp"
#include "platform/paths.hpp"
#include "ui/appearance.hpp"
#include "ui/common.hpp"
#include "ui/language.hpp"
#include "ui/language_menu.hpp"
#include "ui/pages/settings_widgets.hpp"
#include "ui/tour.hpp"
#include "ui/update_flow.hpp"

namespace stc::ui::pages {
namespace {

using stc::app::AppState;
using stc::app::JobContext;
using stc::app::JobKind;

// The settings column stops at settings_widgets::kFormMaxWidth: rows wider than that put the
// controls far from their labels, and a reading column is easier to scan.
constexpr float kScaleControlWidth = 300.0F;
constexpr float kThemeControlWidth = 300.0F;  // at least; the words of some languages need more
constexpr float kLanguageControlWidth = 240.0F;
constexpr float kKeepCountWidth = 136.0F;
constexpr int kKeepCountMax = 999;
constexpr const char* kSearchName = "stc.settings";

// --- Row table ---------------------------------------------------------------------------------
//
// Every row the search can find. The card of a section is drawn while at least one of its rows
// matches; the card and Facet's settings search both ask search_text(), so the two never disagree.
// Labels and descriptions are translated where they are drawn; the keywords stay English.

struct RowSpec {
    const char* label;
    const char* description;
    const char* keywords;
    bool lists_languages = false;  // the search also finds it by the name of every language
};

enum Section {
    kAppearance,
    kLanguage,
    kCleanup,
    kAutomation,
    kUpdates,
    kSteam,
    kStorage,
    kAbout,
    kSectionCount
};

constexpr const char* kSectionTitles[kSectionCount] = {
    N_("Appearance"), N_("Language"), N_("Cleanup"), N_("Automation"),
    N_("Updates"),    N_("Steam"),    N_("Storage"), N_("About")};
// Names a capture can ask for with --state section-<name>.
constexpr const char* kSectionIds[kSectionCount] = {"appearance", "language", "cleanup", "automation",
                                                    "updates",    "steam",    "storage", "about"};

// Appearance
constexpr RowSpec kThemeRow{.label = N_("Theme"),
                            .description = N_("System follows the Windows app mode."),
                            .keywords = "dark light mode color scheme"};
constexpr RowSpec kAccentRow{.label = N_("Accent color"),
                             .description = N_("Marks the selection, the main action and keyboard focus."),
                             .keywords = "colour highlight blue"};
constexpr RowSpec kScaleRow{.label = N_("Interface scale"),
                            .description = N_("Size of text and controls."),
                            .keywords = "zoom size dpi bigger smaller"};
constexpr RowSpec kContrastRow{.label = N_("Increase contrast"),
                               .description = N_("Makes dividers and control outlines easier to see."),
                               .keywords = "accessibility borders high contrast"};
constexpr RowSpec kAppearanceRows[] = {kThemeRow, kAccentRow, kScaleRow, kContrastRow};

// Language. The correction row comes last here: it is left out while the app shows English.
constexpr RowSpec kLanguageRow{.label = N_("App language"),
                               .description = nullptr,
                               .keywords = "language translation locale espanol francais portugues turkce",
                               .lists_languages = true};
constexpr RowSpec kUpdateTranslationsRow{
    .label = N_("Update translations"),
    .description = N_("Fetches corrected texts from GitHub at launch and when you change the language. No account "
                      "data is sent."),
    .keywords = "language translation download github online network"};
constexpr RowSpec kCorrectRow{.label = N_("Correct a translation"),
                              .description = N_("The translations are AI generated and can contain mistakes. Fix a "
                                                "text for yourself and send it to the project."),
                              .keywords = "language translation mistake wrong typo contribute github"};
constexpr RowSpec kLanguageRows[] = {kLanguageRow, kUpdateTranslationsRow, kCorrectRow};

// Cleanup
constexpr RowSpec kBackupRow{
    .label = N_("Back up before cleaning"),
    .description = N_("The Cleanup page starts with its backup switch on, so a cleanup can be undone."),
    .keywords = "restore point safety"};
constexpr RowSpec kConfirmRow{.label = N_("Confirm before a Full Wipe"),
                              .description = N_("Asks first, because a Full Wipe deletes the saved data of every "
                                                "account that is not kept."),
                              .keywords = "dialog warning profile userdata"};
constexpr RowSpec kKeepRow{
    .label = N_("Backups to keep"),
    .description = N_("When a cleanup makes a new backup, the oldest backups beyond this number are deleted."),
    .keywords = "prune limit count storage"};
constexpr RowSpec kCleanupRows[] = {kBackupRow, kConfirmRow, kKeepRow};

// Automation
constexpr RowSpec kLogonRow{.label = N_("Run Quick Clean when I sign in"),
                            .description = N_("Each time you sign in to Windows, Quick Clean runs without opening a "
                                              "window and makes a backup first. Uses a Windows Task Scheduler task."),
                            .keywords = "schedule task logon startup automatic"};
constexpr RowSpec kAutomationRows[] = {kLogonRow};

// Updates
constexpr RowSpec kStartupCheckRow{.label = N_("Check for updates at startup"),
                                   .description = N_("Tells you when a newer version is out. Sends one request to "
                                                     "GitHub when the app starts, nothing else."),
                                   .keywords = "network release version api.github.com"};
constexpr RowSpec kAutoUpdateRow{
    .label = N_("Install updates automatically"),
    .description = N_("Downloads a new version from GitHub and replaces the app's exe when you close the app. Off: "
                      "you are only told about it."),
    .keywords = "auto update automatic download install replace exe"};
constexpr RowSpec kVersionRow{.label = N_("Installed version"),
                              .description = N_("Compared with the latest release on GitHub."),
                              .keywords = "update check now release"};
constexpr RowSpec kSkipRow{.label = N_("Skipped version"),
                           .description = N_("The update notice stays hidden for this release."),
                           .keywords = "update ignore notice"};
constexpr RowSpec kUpdateRows[] = {kStartupCheckRow, kAutoUpdateRow, kVersionRow, kSkipRow};

// Steam. The status row comes first: without the status bar this card is the one place that
// says whether Steam was found, and its Re-detect button is what to press when it was not.
constexpr RowSpec kStatusRow{.label = N_("Status"),
                             .description = N_("Re-detect after you move Steam or add a library folder."),
                             .keywords = "re-detect detection refresh found missing steam"};
constexpr RowSpec kInstallRow{.label = N_("Install folder"), .description = nullptr, .keywords = "steam path directory"};
constexpr RowSpec kUserdataRow{
    .label = N_("Account data folder"), .description = nullptr, .keywords = "steam userdata path directory accounts"};
constexpr RowSpec kLibrariesRow{.label = N_("Library folders"), .description = nullptr, .keywords = "steam games drives"};
constexpr RowSpec kAccountsRow{.label = N_("Accounts"), .description = nullptr, .keywords = "steam users logins"};
constexpr RowSpec kSteamRows[] = {kStatusRow, kInstallRow, kUserdataRow, kLibrariesRow, kAccountsRow};

// Storage
constexpr RowSpec kPortableRow{.label = N_("Portable mode"),
                               .description = N_("Keeps settings and backups next to the app. To turn it on, put a "
                                                 "file named portable.flag next to the exe and restart."),
                               .keywords = "usb stick flag"};
constexpr RowSpec kConfigDirRow{.label = N_("Settings folder"),
                                .description = N_("Your settings, exclusions and window layout."),
                                .keywords = "config path directory settings.json ignore.json"};
constexpr RowSpec kDataDirRow{.label = N_("Data folder"),
                              .description = N_("Backups and saved configs."),
                              .keywords = "path directory backups library"};
constexpr RowSpec kLogDirRow{.label = N_("Log folder"), .description = nullptr, .keywords = "logs path directory"};
constexpr RowSpec kStorageRows[] = {kPortableRow, kConfigDirRow, kDataDirRow, kLogDirRow};

// About
constexpr RowSpec kAppVersionRow{.label = N_("Version"), .description = nullptr, .keywords = "about release build"};
constexpr RowSpec kRepoRow{.label = N_("Source code"), .description = nullptr, .keywords = "github repository about"};
constexpr RowSpec kReleasesRow{
    .label = N_("Releases"), .description = nullptr, .keywords = "download changelog github about"};
constexpr RowSpec kTourRow{.label = N_("Tour of the app"),
                           .description = N_("Shows the main parts of the app again."),
                           .keywords = "help guide introduction first start"};
constexpr RowSpec kAboutRows[] = {kAppVersionRow, kTourRow, kRepoRow, kReleasesRow};

constexpr std::span<const RowSpec> kSectionRows[kSectionCount] = {
    kAppearanceRows, kLanguageRows, kCleanupRows, kAutomationRows, kUpdateRows, kSteamRows, kStorageRows, kAboutRows};

// Everything the search finds a row by, in lower case: its texts as the user sees them, the same
// in English, and the keywords.
std::string search_text(const RowSpec& row) {
    std::string text = std::string(tr(row.label)) + "\n" + row.label + "\n" + row.keywords;
    if (row.description != nullptr) {
        text += std::string("\n") + tr(row.description) + "\n" + row.description;
    }
    if (row.lists_languages) {
        for (const i18n::Language& l : i18n::languages()) {
            text += std::string("\n") + l.native_name + "\n" + l.english_name;
        }
    }
    return to_lower(text);
}

// `query` in lower case.
bool any_row_matches(const std::string& query, std::span<const RowSpec> rows) {
    return query.empty() || std::any_of(rows.begin(), rows.end(), [&](const RowSpec& row) {
               return facet::PassesFilter(query, settings_widgets::kFilter, search_text(row));
           });
}

// The label column every card of the page shares, measured over all rows, so it stays where it is
// while the search hides some of them. Call it inside a card.
float label_column() {
    std::vector<const char*> labels;
    for (const std::span<const RowSpec> rows : kSectionRows) {
        for (const RowSpec& row : rows) {
            labels.push_back(tr(row.label));
        }
    }
    return settings_widgets::label_column(labels);
}

// --- Page state ----------------------------------------------------------------------------------

enum class TaskPhase { Unknown, Querying, Known, QueryFailed };

struct LogonTask {
    TaskPhase phase = TaskPhase::Unknown;
    bool registered = false;
    std::string next_run;
    bool changing = false;  // a register or unregister job runs
};

enum class UpdateOutcome { None, Current, Available, Failed };

struct UpdateCheck {
    UpdateOutcome outcome = UpdateOutcome::None;
    std::string latest_tag;
};

struct SettingsUi {
    std::string query;
    LogonTask task;
    UpdateCheck update;
    bool libraries_open = false;
};

SettingsUi g_ui;

// The dev capture's state override. Everything that reads it is capture-only: it renders a state
// from fabricated values instead of running the job that would produce it.
struct DevView {
    int scroll_to = -1;               // a section index
    std::optional<LogonTask> task;    // the automation row
    std::optional<UpdateCheck> update;
    bool update_checking = false;
    std::optional<std::string> skip;  // a skipped version
    std::optional<std::string> query;
};

DevView dev_view(const AppState& state) {
    DevView v;
    const std::string& s = state.dev_state;
    if (s.empty()) {
        return v;
    }
    for (int i = 0; i < kSectionCount; ++i) {
        if (s == std::string("section-") + kSectionIds[i]) {
            v.scroll_to = i;
        }
    }
    if (s == "search") {
        v.query = "backup";
    } else if (s == "search-empty") {
        v.query = "wallpaper";
    } else if (s == "task-loading") {
        v.task = LogonTask{.phase = TaskPhase::Querying};
        v.scroll_to = kAutomation;
    } else if (s == "task-on") {
        v.task = LogonTask{.phase = TaskPhase::Known, .registered = true, .next_run = "At sign-in"};  // i18n: not shown
        v.scroll_to = kAutomation;
    } else if (s == "task-error") {
        v.task = LogonTask{.phase = TaskPhase::QueryFailed};
        v.scroll_to = kAutomation;
    } else if (s == "update-checking") {
        v.update_checking = true;
        v.scroll_to = kUpdates;
    } else if (s == "update-current") {
        v.update = UpdateCheck{UpdateOutcome::Current, {}};
        v.scroll_to = kUpdates;
    } else if (s == "update-available") {
        v.update = UpdateCheck{UpdateOutcome::Available, "v9.9.9"};
        v.scroll_to = kUpdates;
    } else if (s == "update-failed") {
        v.update = UpdateCheck{UpdateOutcome::Failed, {}};
        v.scroll_to = kUpdates;
    } else if (s.starts_with("auto-update-")) {  // capture.cpp sets the updater's status
        v.scroll_to = kUpdates;
    } else if (s == "update-skipping") {
        v.skip = "v9.9.9";
        v.scroll_to = kUpdates;
    }
    return v;
}

// --- Section frame -------------------------------------------------------------------------------

// Cards drawn so far in this frame's page body; every card after the first starts with the page's
// block gap.
int g_cards_drawn = 0;

// One titled card of settings rows (the shared page card). begin() asks the settings search and
// draws a hairline between rows; the caller ends each row with end(). The card fills the page
// column; every card has the same label column and controls take their natural width
// (settings_widgets::begin_row_content), so a control stays next to its label.
class SectionCard {
public:
    SectionCard(Section section, bool scroll_here) : section_(section) {
        if (g_cards_drawn++ > 0) {
            page_block_gap();
        }
        if (scroll_here) {
            ImGui::SetScrollHereY(0.0F);
        }
        begin_page_card(kSectionIds[section], tr(kSectionTitles[section]));
        label_width_ = label_column();
    }
    ~SectionCard() { end_page_card(); }
    SectionCard(const SectionCard&) = delete;
    SectionCard& operator=(const SectionCard&) = delete;

    // True when the row matches the search: the row is begun (with `description`, already in the
    // shown language, or the spec's own when null).
    bool begin(const RowSpec& row, const char* description = nullptr) {
        // Facet also looks at the label, which search_text() contains.
        const std::string text = g_ui.query.empty() ? std::string() : search_text(row);
        if (!facet::SettingsSearchMatch(row.label, {.keywords = text.c_str(), .section = kSectionTitles[section_]})) {
            return false;
        }
        if (rows_ > 0) {
            facet::Separator();
        }
        ++rows_;
        facet::BeginSettingsRow(trl(row.label),
                                {.description = description != nullptr ? description : tr(row.description),
                                 .labelWidth = label_width_});
        settings_widgets::begin_row_content();
        return true;
    }
    // Ends the row begun by begin().
    void end() {
        settings_widgets::end_row_content();
        facet::EndSettingsRow();
    }

private:
    Section section_;
    float label_width_ = 0.0F;
    int rows_ = 0;
};

// --- Appearance ----------------------------------------------------------------------------------

ImVec4 rgb_to_color(std::uint32_t rgb) {
    return ImVec4(static_cast<float>((rgb >> 16U) & 0xFFU) / 255.0F, static_cast<float>((rgb >> 8U) & 0xFFU) / 255.0F,
                  static_cast<float>(rgb & 0xFFU) / 255.0F, 1.0F);
}

std::uint32_t color_to_rgb(const ImVec4& c) {
    const auto channel = [](float v) {
        return static_cast<std::uint32_t>(std::lround(std::clamp(v, 0.0F, 1.0F) * 255.0F));
    };
    return (channel(c.x) << 16U) | (channel(c.y) << 8U) | channel(c.z);
}

// The names Facet gives its presets.
[[maybe_unused]] constexpr const char* kFacetPresetNames[] = {
    N_("Purple"), N_("Pink"), N_("Red"), N_("Orange"), N_("Yellow"), N_("Green"), N_("Graphite")};

// The app's own blue first (the default of settings.json), then Facet's presets after its theme
// default, which stands for a different blue per theme and would not round-trip through one
// stored color. Made for each frame, because the names (the tooltips) follow the language.
std::vector<facet::AccentPreset> accent_presets() {
    std::vector<facet::AccentPreset> list;
    list.push_back({tr("Default blue"), rgb_to_color(stc::app::kDefaultAccentRgb)});
    const auto facet_presets = facet::AccentPresets();
    for (std::size_t i = 1; i < facet_presets.size(); ++i) {
        list.push_back({tr(facet_presets[i].name), facet_presets[i].color});
    }
    return list;
}

// Three equal segments that hold their icon and word: a button with the same content is as wide.
// The chosen word is semibold, hence the tenth on top. Too narrow for that, Facet shows the icons.
float theme_control_width() {
    const facet::Strings& s = facet::GetStrings();
    float segment = 0.0F;
    for (const char* name : {s.themeLight, s.themeDark, s.themeSystem}) {
        segment = std::max(segment, facet::MeasureButton(name, {.icon = facet::Icon("monitor")}).x);
    }
    return settings_widgets::fit_width(std::max(kThemeControlWidth, 3.3F * segment / facet::Scale()));
}

void appearance_section(AppState& state, bool scroll_here) {
    SectionCard card(kAppearance, scroll_here);
    if (card.begin(kThemeRow)) {
        facet::ThemeMode mode = to_facet(state.theme_mode);
        if (facet::ThemeModeControl("##value", &mode,
                                    {.apply = false, .width = theme_control_width()})) {
            state.theme_mode = from_facet(mode);
            state.save_app_settings();
        }
        card.end();
    }
    if (card.begin(kAccentRow)) {
        ImVec4 accent = rgb_to_color(state.accent_rgb);
        // The swatches and the custom well side by side, instead of the well at the far end of
        // the row; narrower than that the picker wraps the swatches itself.
        const float side = facet::ControlHeight(facet::ControlSize::Inherit);
        const float gap = facet::Px(facet::T().spacing.xs);
        const std::vector<facet::AccentPreset> presets = accent_presets();
        const float natural = static_cast<float>(presets.size()) * (side + gap) + gap * 2.0F + side;
        ImGui::SetNextItemWidth(std::min(natural, settings_widgets::slot_width()));
        if (facet::AccentPicker("##value", nullptr, &accent, {.presets = presets, .apply = false})) {
            state.accent_rgb = color_to_rgb(accent);
            state.save_app_settings();
        }
        card.end();
    }
    if (card.begin(kScaleRow)) {
        float scale = state.ui_scale;
        if (facet::UiScaleControl("##value", &scale, stc::app::kMinUiScale, stc::app::kMaxUiScale,
                                  {.apply = false, .width = settings_widgets::fit_width(kScaleControlWidth)})) {
            state.ui_scale = scale;
            state.save_app_settings();
        }
        card.end();
    }
    if (card.begin(kContrastRow)) {
        if (facet::Toggle("##value", &state.increase_contrast)) {
            state.save_app_settings();
        }
        card.end();
    }
}

// --- Language ------------------------------------------------------------------------------------

// The same choice as the flag button in the title bar, for people who look for it here.
void language_section(AppState& state, bool scroll_here) {
    SectionCard card(kLanguage, scroll_here);
    if (card.begin(kLanguageRow)) {
        // The names of the languages stay in their own language, so everyone finds theirs.
        std::vector<facet::ChoiceItem> items{{.label = trl("Same as Windows")}};
        int index = 0;
        for (const i18n::Language& l : i18n::languages()) {
            if (state.language == l.code) {
                index = static_cast<int>(items.size());
            }
            items.push_back({.label = l.native_name});
        }
        if (facet::Dropdown("##value", &index, items, {.width = settings_widgets::fit_width(kLanguageControlWidth)})) {
            language::choose(state, index == 0 ? "" : i18n::languages()[static_cast<std::size_t>(index - 1)].code);
        }
        card.end();
    }
    if (i18n::current_language() != "en" && card.begin(kCorrectRow)) {
        if (facet::Button(trl("Find a text"), {.icon = facet::Icon("edit")})) {
            open_translation_corrections(state);
        }
        card.end();
    }
    if (card.begin(kUpdateTranslationsRow)) {
        if (facet::Toggle("##value", &state.update_translations)) {
            state.save_app_settings();
        }
        card.end();
    }
}

// --- Cleanup -------------------------------------------------------------------------------------

void cleanup_section(AppState& state, bool scroll_here) {
    SectionCard card(kCleanup, scroll_here);
    if (card.begin(kBackupRow)) {
        if (facet::Toggle("##value", &state.backup_by_default)) {
            state.save_app_settings();
        }
        card.end();
    }
    if (card.begin(kConfirmRow)) {
        if (facet::Toggle("##value", &state.confirm_full_wipe)) {
            state.save_app_settings();
        }
        card.end();
    }
    if (card.begin(kKeepRow)) {
        int keep = state.backup_keep_count;
        settings_widgets::InlineLine line;
        line.next();
        if (facet::NumberInput("##value", &keep, {.min = 0, .max = kKeepCountMax, .width = kKeepCountWidth}) &&
            keep != state.backup_keep_count) {
            state.backup_keep_count = std::clamp(keep, 0, kKeepCountMax);
            state.save_app_settings();
        }
        const char* note = state.backup_keep_count == 0 ? tr("Keeps every backup") : tr("0 keeps every backup");
        line.next_text(note, facet::TextStyle::Footnote);
        facet::StyledText(note, {.style = facet::TextStyle::Footnote, .secondary = true});
        card.end();
    }
}

// --- Automation ----------------------------------------------------------------------------------

void query_logon_task(AppState& state) {
    g_ui.task.phase = TaskPhase::Querying;
    state.tasks.submit<stc::core::scheduled::TaskInfo>(
        JobKind::Other, N_("Reading the Task Scheduler"),
        [](JobContext&) { return stc::core::scheduled::query(); },
        [](stc::core::scheduled::TaskInfo info) {
            g_ui.task.phase = TaskPhase::Known;
            g_ui.task.registered = info.registered;
            g_ui.task.next_run = to_utf8(info.next_run);
        },
        [](const std::string&) { g_ui.task.phase = TaskPhase::QueryFailed; });
}

void change_logon_task(AppState& state, bool enable) {
    if (state.read_only) {
        // The dev modes never touch the Task Scheduler.
        facet::ShowToast("The sign-in task was not changed",  // i18n: not shown
                         {.tone = facet::Tone::Warning, .description = "This run is read-only."});  // i18n: not shown
        return;
    }
    g_ui.task.changing = true;
    if (enable) {
        const std::filesystem::path exe = stc::platform::exe_path();
        state.tasks.submit<bool>(
            JobKind::Other, N_("Adding the sign-in task"),
            [exe](JobContext&) { return stc::core::scheduled::register_logon_task(exe); },
            [](bool ok) {
                g_ui.task.changing = false;
                g_ui.task.registered = ok;
                if (ok) {
                    facet::ShowToast(tr("Quick Clean now runs when you sign in"), {.tone = facet::Tone::Success});
                } else {
                    facet::ShowToast(tr("Could not add the sign-in task"),
                                     {.tone = facet::Tone::Destructive,
                                      .description = tr("Task Scheduler refused the change. The switch is off.")});
                }
            },
            [](const std::string& error) {
                g_ui.task.changing = false;
                g_ui.task.registered = false;
                facet::ShowToast(tr("Could not add the sign-in task"),
                                 {.tone = facet::Tone::Destructive, .description = tr_msg(error).c_str()});
            });
    } else {
        state.tasks.submit<bool>(
            JobKind::Other, N_("Removing the sign-in task"),
            [](JobContext&) { return stc::core::scheduled::unregister(); },
            [](bool ok) {
                g_ui.task.changing = false;
                g_ui.task.registered = !ok;
                if (ok) {
                    g_ui.task.next_run.clear();
                    facet::ShowToast(tr("The sign-in task was removed"), {.tone = facet::Tone::Success});
                } else {
                    facet::ShowToast(
                        tr("Could not remove the sign-in task"),
                        {.tone = facet::Tone::Destructive,
                         .description = tr("Task Scheduler refused the change. The task is still there.")});
                }
            },
            [](const std::string& error) {
                g_ui.task.changing = false;
                facet::ShowToast(tr("Could not remove the sign-in task"),
                                 {.tone = facet::Tone::Destructive, .description = tr_msg(error).c_str()});
            });
    }
}

void automation_section(AppState& state, bool scroll_here, const DevView& dev) {
    SectionCard card(kAutomation, scroll_here);
    const LogonTask& task = dev.task ? *dev.task : g_ui.task;
    if (card.begin(kLogonRow)) {
        const bool busy = task.phase == TaskPhase::Unknown || task.phase == TaskPhase::Querying || task.changing;
        bool on = task.registered;
        const bool failed = task.phase == TaskPhase::QueryFailed;
        facet::ToggleOptions options;
        options.loading = busy;
        options.readOnly = failed;
        if (facet::Toggle("##value", &on, options) && !dev.task && !busy && on != g_ui.task.registered) {
            g_ui.task.registered = on;
            change_logon_task(state, on);
        }
        // The messages under the switch use the slot's width (the Toggle's own helpText and
        // error wrap at the width of the switch).
        const float slot_units = settings_widgets::slot_width() / facet::Scale();
        if (failed) {
            facet::StyledText(tr("Could not read the Task Scheduler state."),
                              {.style = facet::TextStyle::Footnote, .tone = facet::Tone::Destructive, .wrap = true,
                               .width = slot_units});
            if (facet::Link(trl("Read it again"), {.size = facet::ControlSize::Small}) && !dev.task) {
                query_logon_task(state);
            }
        } else if (task.phase == TaskPhase::Known && task.registered && !task.next_run.empty()) {
            const std::string next = trf("Next run: {time}", task.next_run);
            facet::StyledText(next.c_str(), {.style = facet::TextStyle::Footnote, .secondary = true, .wrap = true,
                                             .width = slot_units});
        }
        card.end();
    }
}

// --- Updates -------------------------------------------------------------------------------------

void check_for_updates(AppState& state) {
    if (state.offline) {
        // The dev modes send nothing.
        facet::ShowToast("Update checks are off for this run", {.tone = facet::Tone::Warning});  // i18n: not shown
        return;
    }
    using Result = std::optional<stc::core::update_check::Result>;
    state.tasks.submit<Result>(
        JobKind::UpdateCheck, N_("Checking for updates"),
        [](JobContext&) -> Result {
            return stc::core::update_check::fetch_latest_release(stc::core::kRepoSlug, stc::core::kAppVersion);
        },
        [&state](Result r) {
            if (!r) {
                g_ui.update = {UpdateOutcome::Failed, {}};
            } else if (r->newer_than_current) {
                g_ui.update = {UpdateOutcome::Available, r->latest_tag};
                state.update_result = std::move(r);
            } else {
                g_ui.update = {UpdateOutcome::Current, r->latest_tag};
            }
        },
        [](const std::string&) { g_ui.update = {UpdateOutcome::Failed, {}}; });
}

// How far the automatic update is, under its switch.
void auto_update_status(AppState& state) {
    namespace updater = stc::app::auto_update;
    const updater::Status& u = updater::status();
    settings_widgets::InlineLine line;
    const auto pill = [&line](const std::string& text, facet::Tone tone, const char* icon) {
        line.next_pill();
        facet::StatusPill((text + "###update-state").c_str(),
                          {.tone = tone, .icon = facet::Icon(icon), .size = facet::ControlSize::Small});
    };
    if (!state.check_updates_on_launch) {
        pill(tr("Paused while the check at startup is off"), facet::Tone::Warning, "warning");
        return;
    }
    switch (u.phase) {
        case updater::Phase::Idle: break;
        case updater::Phase::Downloading:
            pill(trf("Downloading {version}", u.version), facet::Tone::Accent, "download");
            break;
        case updater::Phase::Ready:
            pill(trf("{version} is ready", u.version), facet::Tone::Success, "success");
            line.next_button(trl("Restart now"));
            if (facet::Button(trl("Restart now"))) {
                restart_for_update(state);
            }
            break;
        case updater::Phase::Failed:
            pill(trf("{version} was not installed", u.version), facet::Tone::Destructive, "error");
            line.next_button(trl("Try again"));
            if (facet::Button(trl("Try again"))) {
                updater::try_again();
            }
            facet::StyledText(tr(updater::problem_text(u.problem)),
                              {.style = facet::TextStyle::Footnote, .secondary = true, .wrap = true,
                               .width = settings_widgets::slot_width() / facet::Scale()});
            break;
    }
}

void updates_section(AppState& state, bool scroll_here, const DevView& dev) {
    SectionCard card(kUpdates, scroll_here);
    if (card.begin(kStartupCheckRow)) {
        if (facet::Toggle("##value", &state.check_updates_on_launch)) {
            state.save_app_settings();
        }
        card.end();
    }

    if (card.begin(kAutoUpdateRow)) {
        bool on = state.auto_update;
        if (facet::Toggle("##value", &on)) {
            if (on) {
                ask_auto_update();
            } else {
                state.auto_update = false;
                state.save_app_settings();
            }
        }
        if (state.auto_update) {
            auto_update_status(state);
        }
        card.end();
    }

    // What the last check said: this page's own check, else the one at startup.
    UpdateCheck shown = dev.update ? *dev.update : g_ui.update;
    if (!dev.update && shown.outcome == UpdateOutcome::None && state.update_result &&
        state.update_result->newer_than_current) {
        shown = {UpdateOutcome::Available, state.update_result->latest_tag};
    }
    const bool checking = dev.update_checking || (!dev.update && state.tasks.is_running(JobKind::UpdateCheck));
    std::string description;
    switch (checking ? UpdateOutcome::None : shown.outcome) {
        case UpdateOutcome::Current:
            description = tr("This is the latest release.");
            break;
        case UpdateOutcome::Available:
            description = trf("Version {version} is available on GitHub.", shown.latest_tag);
            break;
        case UpdateOutcome::Failed:
            description = tr("Could not reach GitHub. Check the connection and try again.");
            break;
        case UpdateOutcome::None:
            description = checking ? tr("Asking GitHub for the latest release.") : tr(kVersionRow.description);
            break;
    }
    if (card.begin(kVersionRow, description.c_str())) {
        const std::string version = std::string("v") + stc::core::kAppVersion;
        const facet::ButtonOptions check{.icon = facet::Icon("refresh"), .loading = checking};
        settings_widgets::InlineLine line;
        line.next_text();
        facet::StyledText(version.c_str());
        line.next_button(trl("Check now"), check);
        if (facet::Button(trl("Check now"), check) && !dev.update_checking) {
            check_for_updates(state);
        }
        if (!checking && shown.outcome == UpdateOutcome::Available) {
            line.next_web_link(trl("Open releases page"));
            facet::Link(trl("Open releases page"), {.url = kReleasesUrl});
        }
        card.end();
    }

    const std::string& skipped = dev.skip ? *dev.skip : state.version_check_skip_until;
    if (!skipped.empty() && card.begin(kSkipRow)) {
        settings_widgets::InlineLine line;
        line.next_text();
        facet::StyledText(skipped.c_str());
        line.next_button(trl("Stop skipping"));
        if (facet::Button(trl("Stop skipping")) && !dev.skip) {
            state.version_check_skip_until.clear();
            state.update_modal_dismissed_this_session = false;
            state.save_app_settings();
        }
        card.end();
    }
}

// --- Steam ---------------------------------------------------------------------------------------

std::int64_t count_of(std::size_t n) { return static_cast<std::int64_t>(n); }

// "3 accounts and 2 library folders found."
std::string found_text(const AppState& state) {
    return trf("{accounts} and {folders} found.",
               trn("{n} account", "{n} accounts", count_of(state.accounts.size())),
               trn("{n} library folder", "{n} library folders", count_of(state.libraries.size())));
}

void redetect_steam(AppState& state) {
    state.refresh_steam();
    if (state.install) {
        facet::ShowToast(tr("Steam found"),
                         {.tone = facet::Tone::Success, .description = found_text(state).c_str()});
    } else {
        facet::ShowToast(tr("Steam was not found"),
                         {.tone = facet::Tone::Warning,
                          .description = tr("Install Steam or start it once, then re-detect.")});
    }
}

// Found or not found, and the button that looks again, on one line.
void steam_status_row(AppState& state, SectionCard& card) {
    const bool found = state.install.has_value();
    const std::string description = found ? found_text(state) + " " + tr(kStatusRow.description)
                                          : std::string(tr("Install Steam or start it once, then re-detect."));
    if (!card.begin(kStatusRow, description.c_str())) {
        return;
    }
    settings_widgets::InlineLine line;
    line.next_pill();
    facet::StatusPill(found ? trl("Found###steam-status") : trl("Not found###steam-status"),
                      {.tone = found ? facet::Tone::Success : facet::Tone::Warning,
                       .icon = facet::Icon(found ? "check" : "warning"),
                       .size = facet::ControlSize::Small});
    const facet::ButtonOptions redetect{.icon = facet::Icon("refresh")};
    line.next_button(trl("Re-detect Steam"), redetect);
    if (facet::Button(trl("Re-detect Steam"), redetect)) {
        redetect_steam(state);
    }
    card.end();
}

void steam_section(AppState& state, bool scroll_here) {
    SectionCard card(kSteam, scroll_here);
    if (!state.install) {
        // Without an install there are no values to show; the alert says so in the card's
        // strongest voice and the status row under it can try again.
        facet::InlineAlert(trl("Steam was not found###steam-missing"), nullptr,
                           tr("Steam Tracer Cleaner looks for Steam in the registry and in Steam's default install "
                              "folder. Until it is found, Cleanup, Audit and Configs have nothing to work on."),
                           {.tone = facet::Tone::Warning});
        ImGui::Dummy(ImVec2(0.0F, facet::Px(facet::T().spacing.xs)));
        steam_status_row(state, card);
        return;
    }
    steam_status_row(state, card);
    const auto& install = *state.install;
    if (card.begin(kInstallRow)) {
        settings_widgets::path_value("install", install.install_path);
        card.end();
    }
    if (card.begin(kUserdataRow)) {
        settings_widgets::path_value("userdata", install.userdata_dir);
        card.end();
    }
    if (card.begin(kLibrariesRow)) {
        const std::string summary =
            trn("{n} folder", "{n} folders", count_of(state.libraries.size())) + "###libraries";
        if (state.libraries.empty()) {
            settings_widgets::align_text_to_control();
            facet::StyledText(tr("No library folders were found."),
                              {.secondary = true, .wrap = true, .width = settings_widgets::slot_width() / facet::Scale()});
        } else if (facet::BeginDisclosure(summary.c_str(), &g_ui.libraries_open, {.style = facet::DisclosureStyle::Link})) {
            for (std::size_t i = 0; i < state.libraries.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                settings_widgets::path_value("library", state.libraries[i], false);
                ImGui::PopID();
            }
            facet::EndDisclosure();
        }
        card.end();
    }
    if (card.begin(kAccountsRow)) {
        const std::string count = trn("{n} account signed in on this PC", "{n} accounts signed in on this PC",
                                      count_of(state.accounts.size()));
        settings_widgets::InlineLine line;
        line.next_text();
        facet::StyledText(count.c_str());
        line.next_text(trl("Choose accounts to keep"));
        if (facet::Link(trl("Choose accounts to keep"))) {
            state.current_page = stc::app::Page::Exclusions;
        }
        card.end();
    }
}

// --- Storage -------------------------------------------------------------------------------------

void storage_section(AppState& state, bool scroll_here) {
    SectionCard card(kStorage, scroll_here);
    if (card.begin(kPortableRow)) {
        settings_widgets::InlineLine line;
        line.next_pill();
        facet::StatusPill(state.portable_mode ? trl("On###portable") : trl("Off###portable"),
                          {.tone = state.portable_mode ? facet::Tone::Success : facet::Tone::Neutral,
                           .size = facet::ControlSize::Small});
        card.end();
    }
    if (card.begin(kConfigDirRow)) {
        settings_widgets::path_value("config", state.config_dir);
        card.end();
    }
    if (card.begin(kDataDirRow)) {
        settings_widgets::path_value("data", state.data_dir);
        card.end();
    }
    if (card.begin(kLogDirRow)) {
        settings_widgets::path_value("logs", state.log_dir);
        card.end();
    }
}

// --- About ---------------------------------------------------------------------------------------

void about_section(AppState& state, bool scroll_here) {
    SectionCard card(kAbout, scroll_here);
    if (card.begin(kAppVersionRow)) {
        const std::string version = std::string("Steam Tracer Cleaner ") + stc::core::kAppVersion;  // i18n: not shown
        settings_widgets::align_text_to_control();
        facet::StyledText(version.c_str());
        card.end();
    }
    if (card.begin(kTourRow)) {
        if (facet::Button(trl("Start the tour"))) {
            tour::start(state);
        }
        card.end();
    }
    if (card.begin(kRepoRow)) {
        settings_widgets::align_text_to_control();
        facet::Link(trl("Repository on GitHub"), {.url = kRepoUrl});
        card.end();
    }
    if (card.begin(kReleasesRow)) {
        settings_widgets::align_text_to_control();
        facet::Link(trl("Releases and downloads"), {.url = kReleasesUrl});
        card.end();
    }
}

}  // namespace

void draw_settings_page(AppState& state) {
    const DevView dev = dev_view(state);
    if (dev.query) {
        g_ui.query = *dev.query;
    }
    if (dev.scroll_to == kSteam) {
        g_ui.libraries_open = true;  // capture-only: show the library list
    }
    if (g_ui.task.phase == TaskPhase::Unknown) {
        query_logon_task(state);
    }

    stc::ui::page_header(tr("Settings"), tr("Changes are saved as you make them."));

    // The search stays in view above the body; it spans the page column like the cards below.
    facet::SearchField("##settings-search", &g_ui.query,
                       {.placeholder = tr("Search settings"), .width = page_column_width() / facet::Scale()});
    page_block_gap();

    const std::string q = to_lower(g_ui.query);
    if (begin_page_body("settings-body")) {
        g_cards_drawn = 0;
        facet::BeginSettingsSearch(kSearchName, {.filter = q.c_str(), .filterSettings = &settings_widgets::kFilter});
        // Which cards have a matching row. Rows that are not there now come last in their table:
        // the correction row while the app shows English, the skipped version while none is
        // skipped, and everything but the status row without Steam.
        const bool skipping = dev.skip || !state.version_check_skip_until.empty();
        bool shown[kSectionCount] = {};
        for (int i = 0; i < kSectionCount; ++i) {
            std::span<const RowSpec> rows = kSectionRows[i];
            if ((i == kLanguage && i18n::current_language() == "en") || (i == kUpdates && !skipping)) {
                rows = rows.first(rows.size() - 1);
            } else if (i == kSteam && !state.install) {
                rows = rows.first(1);
            }
            shown[i] = any_row_matches(q, rows);
        }
        const auto here = [&](Section s) { return dev.scroll_to == s; };
        // Without Steam the Steam card leads, so the way to fix it is the first thing on the page.
        const bool steam_first = !state.install.has_value();
        if (steam_first && shown[kSteam]) steam_section(state, here(kSteam));
        if (shown[kAppearance]) appearance_section(state, here(kAppearance));
        if (shown[kLanguage]) language_section(state, here(kLanguage));
        if (shown[kCleanup]) cleanup_section(state, here(kCleanup));
        if (shown[kAutomation]) automation_section(state, here(kAutomation), dev);
        if (shown[kUpdates]) updates_section(state, here(kUpdates), dev);
        if (!steam_first && shown[kSteam]) steam_section(state, here(kSteam));
        if (shown[kStorage]) storage_section(state, here(kStorage));
        if (shown[kAbout]) about_section(state, here(kAbout));
        facet::EndSettingsSearch();

        if (std::none_of(std::begin(shown), std::end(shown), [](bool b) { return b; })) {
            const std::string message = trf("No setting name or description contains \"{query}\".", g_ui.query);
            if (facet::EmptyState(trl("No matching settings###no-match"),
                                  {.message = message.c_str(),
                                   .icon = facet::Icon("search"),
                                   .actionLabel = trl("Clear search")})) {
                g_ui.query.clear();
            }
        }
        end_page_body();
    }
}

}  // namespace stc::ui::pages
