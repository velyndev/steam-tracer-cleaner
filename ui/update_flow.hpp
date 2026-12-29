#pragma once

// What the user sees of a newer release: the notice in the title bar, the toast, the "Update
// available" dialog, and the question whether updates should install by themselves
// (app/auto_update.hpp).

#include "ui/app_shell.hpp"

namespace stc::app {
struct AppState;
}

namespace stc::ui {

// The check found a newer release that the user does not skip.
bool update_available(const stc::app::AppState& state);
// The title bar's button for it; true when it was drawn.
bool draw_update_notice(const stc::app::AppState& state);

// The toasts and dialogs, once per frame after the page. Closes the window for "Restart now".
void draw_update_flow(stc::app::AppState& state, HostWindow& host);
bool update_flow_dialog_open();

void open_update_dialog();
// Asks whether updates should install by themselves, with what that changes, and turns it on. The
// question also opens by itself once, for users from before the option existed.
void ask_auto_update();

// Closes the window, installs the update that is ready and starts the new version.
void restart_for_update(stc::app::AppState& state);

// Capture and selftest.
void reset_update_flow();
ShellRect turn_on_button();  // of the question, where it was drawn last

}  // namespace stc::ui
