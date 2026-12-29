#pragma once

// The tour of the app: a welcome dialog, then one bubble after the other that points at a part of
// the window and says what it is for, with the page it belongs to behind it. Opens by itself once
// on a new installation, and again from Settings and the command palette.

#include <imgui.h>

namespace stc::app {
struct AppState;
}

namespace stc::ui::tour {

// What a bubble can point at.
enum class Mark : int {
    Cleanup,     // the sidebar item, while Steam is not found
    Profiles,    // the profile cards of the Cleanup page
    Clean,       // its summary card
    Backups,
    Exclusions,
    Audit,
    Configs,
    TitleItems,  // the command palette and the language button
    Settings,
    Count,
};

// The last item is what `what` stands for, or a part of it: the marks of one frame add up.
void mark(Mark what);

void start(stc::app::AppState& state);
// Open right now: the shortcuts rest and only the tour takes input.
bool active();
// Open, or still to come on this installation, so dialogs that open by themselves wait.
bool pending(const stc::app::AppState& state);
// Every frame, after everything it covers. `bar_bottom` is the lower edge of the title bar.
void draw(stc::app::AppState& state, float bar_bottom);

// The bubble on screen, -1 for the welcome dialog, -2 while the tour is closed.
int step();
// Where the bubble was drawn last and what it points at (pixels), for the selftest.
struct Placement {
    ImVec2 bubble_min, bubble_max;
    ImVec2 target_min, target_max;
};
const Placement& placement();
int step_count(const stc::app::AppState& state);
// Capture and selftest: shows bubble `step` (from 0), or the welcome dialog at -1.
void show_step(stc::app::AppState& state, int step);
void reset();

}  // namespace stc::ui::tour
