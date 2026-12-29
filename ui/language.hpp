#pragma once

// The language of the UI: loads the translations and gives Facet's built-in texts and the fonts
// the same language.

#include <string>

namespace stc::app {
struct AppState;
}

namespace stc::ui::language {

// Shows AppState::language now. Between frames only: at startup and on a new device, after
// facet::Init.
void apply(const stc::app::AppState& state);

// Call before ImGui::NewFrame: applies a language chosen in the last frame, a downloaded
// translation file and changed corrections.
void before_frame(stc::app::AppState& state);

// Chooses a language ("" follows Windows) and saves the choice. It shows from the next frame.
void choose(stc::app::AppState& state, const std::string& code);
// The corrections of the shown language changed.
void reload();

}  // namespace stc::ui::language
