#include "ui/update_flow.hpp"

#include <imgui.h>

#include <facet/facet.h>

#include <algorithm>
#include <string>

#include "app/app_state.hpp"
#include "app/auto_update.hpp"
#include "core/i18n/i18n.hpp"
#include "core/version.hpp"
#include "ui/app_shell.hpp"
#include "ui/common.hpp"
#include "ui/language_menu.hpp"
#include "ui/tour.hpp"

namespace stc::ui {
namespace {

namespace updater = stc::app::auto_update;
using stc::app::AppState;

constexpr float kUpdateDialogWidth = 440.0F;
constexpr float kQuestionWidth = 520.0F;

struct Flow {
    bool dialog_open = false;
    bool question_open = false;
    bool toast_shown = false;
    facet::ToastId toast;
    bool close_requested = false;
};
Flow g;
ShellRect g_turn_on;

float window_units() { return ImGui::GetMainViewport()->WorkSize.x / facet::Scale() - 48.0F; }

// Another dialog that opens by itself is open or comes next. A toast shown behind it would be gone
// before it is seen.
bool others_first(const AppState& state) { return translations_intro_pending(state) || tour::pending(state); }

// How far the automatic update of the release in the dialog is; Idle when there is none.
updater::Phase phase_of(const AppState& state, const std::string& tag) {
    const updater::Status& s = updater::status();
    return state.auto_update && s.version == tag ? s.phase : updater::Phase::Idle;
}

void draw_notices(AppState& state) {
    if (others_first(state) || g.question_open) {
        return;
    }
    switch (updater::take_notice()) {
        case updater::Notice::None: break;
        case updater::Notice::Updated:
            facet::ShowToast(trf("Updated to version {version}.", stc::core::kAppVersion).c_str(),
                             {.tone = facet::Tone::Success});
            break;
        case updater::Notice::Ready:
            show_action_toast(trf("{version} is downloaded. It is installed when you close the app.",
                                  updater::status().version).c_str(),
                              {.tone = facet::Tone::Success, .actionLabel = trl("Restart now")},
                              [&state] { restart_for_update(state); });
            break;
    }
}

// Why a dialog and not only the switch in Settings: this app downloaded no programs before, so
// nobody turns it on without having read in red what it changes. It opens by itself once for users
// from before the option existed, after the dialogs that come first; new ones find it in Settings.
void draw_question(AppState& state) {
    if (!state.auto_update_asked && !others_first(state)) {
        g.question_open = true;
    }
    const bool was_open = g.question_open;
    bool turn_on = false;
    const facet::Theme& t = facet::T();
    const float buttons = button_width(trl("Keep updating by hand")) + button_width(trl("Turn on")) + t.spacing.sm;
    if (facet::BeginModal(trl("Install updates automatically?"), &g.question_open,
                          {.width = std::min(std::max(kQuestionWidth, buttons + 2.0F * t.spacing.xl), window_units())})) {
        facet::StyledText(tr("New versions are then downloaded in the background and replace this one when you close "
                             "the app. Your backups and settings stay as they are."),
                          {.wrap = true});
        ImGui::Spacing();
        (void)facet::InlineAlert(
            trl("Until now, this app never downloaded programs"), nullptr,
            tr("With this on, it downloads its new exe from GitHub and runs it as administrator without asking you each "
               "time. The file is checked against the checksum on GitHub, but it is not signed: whoever can publish a "
               "release of this project can then run a program on your PC."),
            {.tone = facet::Tone::Destructive});
        ImGui::Spacing();
        facet::StyledText(tr("With this off, you are only told about a new version. You can change this at any time in "
                             "Settings, under Updates."),
                          {.secondary = true, .wrap = true});
        ImGui::Dummy(ImVec2(0.0F, facet::Px(t.spacing.md)));
        if (facet::Button(trl("Turn on"), {.variant = facet::ButtonVariant::Primary})) {
            turn_on = true;
            g.question_open = false;
        }
        g_turn_on = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        ImGui::SameLine(0.0F, facet::Px(t.spacing.sm));
        if (facet::Button(trl("Keep updating by hand"))) {
            g.question_open = false;
        }
        facet::EndModal();
    }
    if (!was_open || g.question_open) {
        return;
    }
    state.auto_update_asked = true;
    if (turn_on) {
        state.auto_update = true;
        state.check_updates_on_launch = true;  // it starts from what this check finds
    }
    state.save_app_settings();
}

// With automatic updates the dialog only opens by itself when one of them failed; from the title
// bar's notice it says how far the update is.
void draw_dialog(AppState& state) {
    const std::string tag = state.update_result->latest_tag;
    const updater::Phase phase = phase_of(state, tag);
    const bool ready = phase == updater::Phase::Ready;
    const bool downloading = phase == updater::Phase::Downloading;
    const bool failed = phase == updater::Phase::Failed;

    if (!g.toast_shown && !state.update_modal_dismissed_this_session && !others_first(state) && !g.question_open &&
        state.auto_update_asked && (!state.auto_update || failed)) {
        const std::string text = failed ? trf("{version} was not installed", tag)
                                        : trf("Steam Tracer Cleaner {version} is available", tag);
        const std::string description = trf("You have {version}.", stc::core::kAppVersionTag);
        g.toast = facet::ShowToast(text.c_str(), {.tone = failed ? facet::Tone::Warning : facet::Tone::Accent,
                                                  .icon = facet::Icon(failed ? "warning" : "download"),
                                                  .description = description.c_str(),
                                                  .actionLabel = trl("View update")});
        g.toast_shown = true;
    }
    if (g.toast.IsValid() && facet::ToastActionPressed(g.toast)) {
        g.dialog_open = true;
    }

    const bool was_open = g.dialog_open;
    const facet::Theme& t = facet::T();
    const char* const go = ready ? trl("Restart now") : trl("Open releases page");
    // As wide as its three buttons need in the shown language.
    const float buttons = button_width(go) + button_width(trl("Skip this version")) + button_width(trl("Later")) +
                          2.0F * t.spacing.sm;
    if (facet::BeginModal(trl("Update available###update-dialog"), &g.dialog_open,
                          {.width = std::max(kUpdateDialogWidth, buttons + 2.0F * t.spacing.xl)})) {
        const std::string text =
            ready         ? trf("{version} is downloaded. It is installed when you close the app.", tag)
            : downloading ? trf("{version} is being downloaded. It is installed when you close the app.", tag)
                          : trf("Steam Tracer Cleaner {version} is available. You have {current}.", tag,
                                stc::core::kAppVersionTag);
        facet::StyledText(text.c_str(), {.wrap = true});
        if (ready || downloading) {
            const std::string page = std::string(kReleasesUrl) + "/tag/" + tag;
            facet::Link(trl("Read what changes"), {.url = page.c_str()});
        } else {
            facet::StyledText(tr("The releases page lists the changes and the download."),
                              {.secondary = true, .wrap = true});
        }
        if (failed) {
            ImGui::Spacing();
            (void)facet::InlineAlert(trl("The automatic update did not work"), nullptr,
                                     tr(updater::problem_text(updater::status().problem)), {.tone = facet::Tone::Warning});
        }
        ImGui::Dummy(ImVec2(0.0F, facet::Px(t.spacing.md)));
        bool done = false;
        if (facet::Button(go, {.variant = facet::ButtonVariant::Primary})) {
            if (ready) {
                restart_for_update(state);
            } else {
                open_url(kReleasesUrl);
            }
            done = true;
        }
        ImGui::SameLine(0.0F, facet::Px(t.spacing.sm));
        if (facet::Button(trl("Skip this version"))) {
            state.version_check_skip_until = tag;
            state.save_app_settings();
            done = true;
        }
        ImGui::SameLine(0.0F, facet::Px(t.spacing.sm));
        if (facet::Button(trl("Later"), {.variant = facet::ButtonVariant::Plain})) {
            done = true;
        }
        if (done) {
            g.dialog_open = false;
        }
        facet::EndModal();
    }
    // Any way of closing the dialog (a button, Escape, the close button) ends the prompt for this
    // session; Skip also hides the notice for this version.
    if (was_open && !g.dialog_open) {
        state.update_modal_dismissed_this_session = true;
        if (g.toast.IsValid()) {
            facet::DismissToast(g.toast);
        }
    }
}

}  // namespace

bool update_available(const AppState& state) {
    return state.update_result && state.update_result->newer_than_current &&
           state.update_result->latest_tag != state.version_check_skip_until;
}

bool draw_update_notice(const AppState& state) {
    if (!update_available(state)) {
        return false;
    }
    const std::string& tag = state.update_result->latest_tag;
    const bool ready = phase_of(state, tag) == updater::Phase::Ready;
    const std::string label =
        (ready ? trf("{version} is ready", tag) : trf("{version} available", tag)) + "###update-indicator";
    if (facet::Button(label.c_str(), {.variant = facet::ButtonVariant::Plain,
                                      .icon = facet::Icon(ready ? "success" : "download")})) {
        g.dialog_open = true;
    }
    return true;
}

void draw_update_flow(AppState& state, HostWindow& host) {
    draw_notices(state);
    draw_question(state);
    if (update_available(state)) {
        draw_dialog(state);
    }
    if (state.restart_requested && !g.close_requested) {
        host.request_close();
        g.close_requested = true;
    }
}

bool update_flow_dialog_open() { return g.dialog_open || g.question_open; }

void open_update_dialog() { g.dialog_open = true; }
void ask_auto_update() { g.question_open = true; }
void restart_for_update(AppState& state) { state.restart_requested = true; }
void reset_update_flow() { g = Flow{}; }
ShellRect turn_on_button() { return g_turn_on; }

}  // namespace stc::ui
