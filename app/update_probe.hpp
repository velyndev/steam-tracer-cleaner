#pragma once

#include <filesystem>

// --update-probe <dir>: the automatic update (app/auto_update.hpp) for real, on a copy of this exe in
// <dir>. The copy "downloads" a new version from a file, replaces itself while it runs, and starts
// the result. Nothing outside <dir> changes, and no window opens.
namespace stc::app {

enum class UpdateProbe {
    All,         // makes the copy, runs the two below and prints what they found
    OldVersion,  // the copy: every failure, then the update
    NewVersion,  // what the copy started after replacing itself
    Online,      // the project's latest release from GitHub: found, downloaded, checked, cut off
};

// Returns the exit code.
int run_update_probe(UpdateProbe part, const std::filesystem::path& dir);

}  // namespace stc::app
