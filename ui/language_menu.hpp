#pragma once

// Everything the user does with the translations: choosing a language, the one-time introduction,
// and correcting a text.

#include "ui/app_shell.hpp"

namespace stc::app {
struct AppState;
}

namespace stc::ui {

// The flag button of the title bar with its popover: theme, language and the way to a correction.
void draw_language_menu(stc::app::AppState& state);
ShellRect language_menu_button();  // where the button was drawn last
void open_language_menu();
bool language_menu_open();

// The introduction (until it was closed once) and the correction dialog. Call every frame, at the
// same place in the id stack.
void draw_translation_dialogs(stc::app::AppState& state);
// A dialog of this module is on screen.
bool translation_dialog_open();
// Whether the introduction still waits to be read, so other dialogs that open by themselves wait.
bool translations_intro_pending(const stc::app::AppState& state);
void open_translation_corrections(stc::app::AppState& state);

// Language tiles (flag, own name, check mark) filling the available width; the first one follows
// Windows. Choosing one applies and saves it.
void draw_language_tiles(stc::app::AppState& state, int columns);

// Closes everything above. `corrections_query` (capture only) opens the correction dialog with
// that search and its first match selected.
void reset_language_menu();
void capture_open_corrections(stc::app::AppState& state, const char* query);

}  // namespace stc::ui
