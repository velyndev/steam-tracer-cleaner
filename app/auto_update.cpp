#include "app/auto_update.hpp"

#include <spdlog/spdlog.h>

#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>

#include "app/app_state.hpp"
#include "core/i18n/i18n.hpp"
#include "core/update_check.hpp"
#include "core/update_install.hpp"
#include "core/version.hpp"
#include "platform/fs.hpp"

namespace stc::app::auto_update {

namespace install = stc::core::update_install;
namespace http = stc::core::http;
using stc::core::kAppVersion;
using stc::core::update_check::semver_less;

namespace {

Status g_status;
std::string g_sha256;  // of the download g_status is about, as GitHub gave it to this process
bool g_replaced = false;
Notice g_notice = Notice::None;
std::filesystem::path g_data_dir;
Fetcher g_fetcher;

// Holds the tag of a release that could not be put in place, so the next start says so instead of
// downloading it again. Not a setting: it is written after the settings were saved for the last time.
std::filesystem::path failed_path(const std::filesystem::path& data_dir) { return data_dir / L"update_failed.txt"; }

std::string read_failed(const std::filesystem::path& data_dir) {
    return stc::platform::fsx::read_text(failed_path(data_dir), 256).value_or(std::string());
}

void remember_failed(const std::string& tag) { (void)stc::platform::fsx::write_text(failed_path(g_data_dir), tag); }

void forget_failed() {
    std::error_code ec;
    std::filesystem::remove(failed_path(g_data_dir), ec);
}

// In a job. Ends in Ready or Failed; nullopt when the app closed meanwhile.
std::optional<Status> fetch(const stc::core::update_check::Result& release, const std::filesystem::path& data_dir,
                            const Fetcher& fetcher, const JobContext& job) {
    const std::string& tag = release.latest_tag;
    const auto failed = [&](Problem p) { return Status{.phase = Phase::Failed, .problem = p, .version = tag}; };
    const Status ready{.phase = Phase::Ready, .problem = Problem::None, .version = tag};

    const std::filesystem::path exe = install::running_exe();
    if (read_failed(data_dir) == tag) {
        return failed(Problem::Install);
    }
    // The exe is the new one already when another window of the app replaced it.
    if (install::is_installed(exe, release.exe_sha256)) {
        return ready;
    }
    if (!install::can_replace(exe)) {
        spdlog::warn("update: the folder of the exe is not writable");
        return failed(Problem::Folder);
    }
    if (install::is_staged(exe, release.exe_sha256)) {
        return ready;
    }
    if (release.exe_url.empty() || release.exe_size == 0 || release.exe_size > install::kMaxExe) {
        spdlog::warn("update: release {} has no exe that can be checked", tag);
        return failed(Problem::Download);
    }

    http::Request request;
    request.url = release.exe_url;
    request.max_bytes = release.exe_size;
    request.connect_timeout_ms = 10000;
    request.timeout_ms = 30000;
    request.stop = job.stop_token();
    const http::Response response = fetcher ? fetcher(request) : http::get(request);
    if (job.stop_requested()) {
        return std::nullopt;
    }
    if (response.status != 200) {
        spdlog::warn("update: downloading {} failed (HTTP {} {})", tag, response.status, response.error);
        return failed(Problem::Download);
    }
    if (response.body.size() != release.exe_size) {
        spdlog::warn("update: {} arrived with {} of {} bytes", tag, response.body.size(), release.exe_size);
        return failed(Problem::Download);
    }
    if (!install::stage(exe, tag, release.exe_sha256, response.body)) {
        return failed(Problem::Checksum);
    }
    spdlog::info("update: {} is downloaded and checked ({} bytes)", tag, response.body.size());
    return ready;
}

}  // namespace

const Status& status() { return g_status; }

const char* problem_text(Problem problem) {
    switch (problem) {
        case Problem::None: break;
        case Problem::Folder:
            return N_("The folder this app is in cannot be written to. Move the app to a folder of your own, or "
                      "update by hand.");
        case Problem::Download: return N_("The new version could not be downloaded from GitHub.");
        case Problem::Checksum:
            return N_("The downloaded file is not the one GitHub lists for this release, so it was not used.");
        case Problem::Install:
            return N_("Windows did not let the app replace its exe. A virus scanner can be the reason.");
    }
    return "";
}

void tick(AppState& state) {
    if (state.read_only || state.offline || g_status.phase == Phase::Downloading || !state.update_result ||
        !state.update_result->newer_than_current) {
        return;
    }
    const stc::core::update_check::Result& release = *state.update_result;
    if (!state.auto_update || release.latest_tag == state.version_check_skip_until) {
        // Forgotten, so turning the option on again starts over.
        if (g_status.phase != Phase::Idle) {
            install::discard_staged(install::running_exe());
            forget_failed();
            g_status = {};
        }
        return;
    }
    if (release.latest_tag == g_status.version) {
        return;
    }

    g_status = {.phase = Phase::Downloading, .problem = Problem::None, .version = release.latest_tag};
    g_sha256 = release.exe_sha256;
    state.tasks.submit<std::optional<Status>>(
        JobKind::UpdateDownload, N_("Downloading the update"),
        [release, data_dir = g_data_dir, fetcher = g_fetcher](JobContext& job) { return fetch(release, data_dir, fetcher, job); },
        [&state](std::optional<Status> result) {
            g_status = result ? std::move(*result) : Status{};
            if (g_status.phase == Phase::Ready && state.auto_update) {
                g_notice = Notice::Ready;
            }
        },
        [tag = release.latest_tag](const std::string&) {  // logged by the runner
            g_status = {.phase = Phase::Failed, .problem = Problem::Download, .version = tag};
        });
}

void try_again() {
    if (g_status.phase != Phase::Failed) {
        return;
    }
    forget_failed();
    g_status = {};
}

Notice take_notice() { return std::exchange(g_notice, Notice::None); }

void finish_start(AppState& state) {
    if (state.read_only) {
        return;
    }
    g_data_dir = state.data_dir;
    const std::filesystem::path exe = install::running_exe();
    if (semver_less(install::previous_version(exe), kAppVersion)) {
        spdlog::info("update: now running {}", kAppVersion);
        g_notice = Notice::Updated;
        forget_failed();
    }
    install::remove_previous(exe);
    // A download that is of no use any more: the user updated by hand or turned the option off.
    if (!state.auto_update || !semver_less(kAppVersion, install::staged_version(exe))) {
        install::discard_staged(exe);
    }
}

void install_on_close() {
    if (g_replaced || g_data_dir.empty()) {
        return;
    }
    const std::filesystem::path exe = install::running_exe();
    // At the start it could still be in use by the process that was closing.
    install::remove_previous(exe);
    if (g_status.phase != Phase::Ready) {
        return;
    }
    if (install::install(exe, g_sha256)) {
        g_replaced = true;
        spdlog::info("update: {} is in place of {}", g_status.version, kAppVersion);
    } else {
        remember_failed(g_status.version);
        install::discard_staged(exe);
    }
}

void start_again(const std::wstring& args) {
    const std::filesystem::path exe = install::running_exe();
    if (install::launch(exe, args)) {
        return;
    }
    if (!g_replaced || !install::undo(exe)) {
        return;
    }
    g_replaced = false;
    remember_failed(g_status.version);
    (void)install::launch(exe, args);
}

void set_status(Status status) { g_status = std::move(status); }
void set_fetcher(Fetcher fetcher) { g_fetcher = std::move(fetcher); }

}  // namespace stc::app::auto_update
