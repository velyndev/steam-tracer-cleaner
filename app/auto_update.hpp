#pragma once

#include <functional>
#include <string>

#include "core/http.hpp"

// The optional updater (AppState::auto_update). It continues where the release check ends: a newer
// release is downloaded in the background, checked against the SHA-256 GitHub lists for it, and put
// in place of the exe when the app closes. Without it, or when one of these steps fails, the
// "Update available" dialog with its link to the releases page does the job as before.
//
// All of it belongs to the UI thread; only the download runs in a job. The read-only dev modes and
// the scheduled clean never call any of this.
namespace stc::app {
struct AppState;
}

namespace stc::app::auto_update {

enum class Phase {
    Idle,
    Downloading,
    Ready,   // goes in when the app closes
    Failed,  // the user has to update by hand
};

enum class Problem {
    None,
    Folder,    // the exe's folder cannot be written to
    Download,  // GitHub did not deliver the file
    Checksum,  // the file is not the one GitHub lists
    Install,   // Windows did not let the exe be replaced
};

struct Status {
    Phase phase = Phase::Idle;
    Problem problem = Problem::None;
    std::string version;  // the release tag
};
const Status& status();
// What went wrong and what helps, in English for tr().
const char* problem_text(Problem problem);

// Once per frame of the main loop: starts the download of a release the check found, and drops one
// that waits when the option was turned off or the release skipped.
void tick(AppState& state);

// After Phase::Failed.
void try_again();

// Something to tell the user once: an update was installed, or one is ready.
enum class Notice { None, Updated, Ready };
Notice take_notice();

// --- Called by win_main ------------------------------------------------------------------------

// Once the app runs: notes that it was updated, and deletes the exe it replaced.
void finish_start(AppState& state);

// Installs a download that is Ready. The last step of closing, and when Windows shuts down.
// Calling it again does nothing.
void install_on_close();

// The last step of closing for "Restart now". When the exe was just replaced and the new one does
// not start, the old one comes back.
void start_again(const std::wstring& args = {});

// --- Dev modes -----------------------------------------------------------------------------------

void set_status(Status status);
// Replaces the request to GitHub; an empty function brings it back.
using Fetcher = std::function<stc::core::http::Response(const stc::core::http::Request&)>;
void set_fetcher(Fetcher fetcher);

}  // namespace stc::app::auto_update
