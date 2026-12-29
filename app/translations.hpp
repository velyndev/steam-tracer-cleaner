#pragma once

// Where the translations come from. Three layers, the later ones win:
//   1. the .po files built into the exe (app.rc), so every language works offline;
//   2. a newer copy of the language's file from the project's repository, fetched at launch and
//      after a language change, so a correction reaches everyone without a new release;
//   3. the user's own corrections on this PC.
// The repository file is only used by the version that fetched it: after an update the built-in
// file is the newer one until the next fetch. Layers 2 and 3 are files in <data_dir>/translations.
//
// UI thread only; fetch() does its request in a job.

#include <string>
#include <string_view>
#include <vector>

#include "core/i18n/po.hpp"

namespace stc::app {
struct AppState;
}

namespace stc::app::translations {

// The language to show for AppState::language: itself, or the Windows display language when it is
// empty ("en" when that is not translated).
std::string resolve(std::string_view setting);
std::string windows_language();

// Reads the layers of `code` and shows it (i18n::install). Fast enough for the UI thread.
void show(const AppState& state, const std::string& code);

// Fetches the newest file of `code` in a job when AppState::update_translations is on (never in
// the read-only dev modes). take_downloaded() is true once after a file with changes arrived.
void fetch(AppState& state, const std::string& code);
bool take_downloaded();

// --- Corrections -----------------------------------------------------------------------------

// Every text of `code` as shown now, without the user's corrections. `str` is empty for a text
// that has no translation.
std::vector<i18n::PoEntry> shipped(const AppState& state, const std::string& code);
// The user's corrections of `code`.
std::vector<i18n::PoEntry> corrections(const AppState& state, const std::string& code);
// Replaces them on disk; call show() afterwards. False when that failed.
bool save_corrections(const AppState& state, const std::string& code, const std::vector<i18n::PoEntry>& entries);

// A new GitHub issue with the corrections filled in. `complete` is false when they are too long
// for a link and have to be pasted into it.
std::string issue_url(const std::string& code, const std::vector<i18n::PoEntry>& entries, bool* complete);
// The language's file in GitHub's editor.
std::string edit_url(const std::string& code);

}  // namespace stc::app::translations
