#include "app/update_probe.hpp"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <stop_token>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#include "app/app_state.hpp"
#include "app/auto_update.hpp"
#include "core/http.hpp"
#include "core/log.hpp"
#include "core/sha256.hpp"
#include "core/update_check.hpp"
#include "core/update_install.hpp"
#include "core/version.hpp"
#include "platform/fs.hpp"

namespace stc::app {

namespace {

namespace fs = std::filesystem;
namespace http = stc::core::http;
namespace install = stc::core::update_install;
using auto_update::Phase;
using auto_update::Problem;
using stc::core::kAppVersion;
using stc::core::sha256_hex;
using stc::core::update_check::Result;

fs::path copy_folder(const fs::path& dir) { return dir / L"app"; }
fs::path beside(const fs::path& exe, const wchar_t* ending) { return fs::path(exe.wstring() + ending); }
std::string read(const fs::path& path) { return stc::platform::fsx::read_text(path, install::kMaxExe).value_or(""); }

// One line per check, printed by the first process at the end.
class Report {
public:
    Report(const fs::path& dir, const char* part) : part_(part), file_(dir / (std::string(part) + ".txt")) {}
    void check(const char* what, bool ok) {
        file_ << "update: " << (ok ? "ok      " : "FAILED  ") << part_ << ": " << what << std::endl;
        failed_ += ok ? 0 : 1;
    }
    int failed() const { return failed_; }

private:
    std::string part_;
    std::ofstream file_;
    int failed_ = 0;
};

// Writes a version into the exe's version resource (VS_FIXEDFILEINFO: its signature, then its
// structure version, then the file version).
void set_version(std::string& exe, std::uint16_t major, std::uint16_t minor, std::uint16_t patch) {
    constexpr unsigned char kStart[] = {0xBD, 0x04, 0xEF, 0xFE, 0x00, 0x00, 0x01, 0x00};
    const std::uint32_t version[] = {static_cast<std::uint32_t>(major) << 16 | minor, static_cast<std::uint32_t>(patch) << 16};
    for (std::size_t i = 0; i + 16 <= exe.size(); ++i) {
        if (std::memcmp(&exe[i], kStart, sizeof(kStart)) == 0) {
            std::memcpy(&exe[i + 8], version, sizeof(version));
        }
    }
}

// Still an exe with a version, but for a processor that does not exist, so it does not start.
std::string unstartable(std::string exe) {
    std::uint32_t header = 0;
    std::memcpy(&header, &exe[0x3C], sizeof(header));
    exe[header + 4] = 0x34;
    exe[header + 5] = 0x12;
    return exe;
}

// The settings and the note of a failed update go into the probe's folder.
void use_folder(AppState& state, const fs::path& dir) {
    state.config_dir = dir / L"data";
    state.data_dir = dir / L"data";
}

int old_version(const fs::path& dir) {
    Report r(dir, "old version");
    const fs::path exe = install::running_exe();
    if (exe.parent_path() != copy_folder(dir)) {
        std::fprintf(stderr, "error: this part of the probe only runs from the copy it replaces\n");
        return 1;
    }
    const fs::path staged = beside(exe, L".update");
    const fs::path previous = beside(exe, L".previous");
    const std::string new_bytes = read(dir / L"new-version.exe");
    const std::string old_sha = sha256_hex(read(exe));
    const std::string new_sha = sha256_hex(new_bytes);
    const std::string tag = stc::core::kAppVersionTag;

    AppState state;
    use_folder(state, dir);
    // GitHub's part: what a request for the exe gets.
    int requests = 0;
    http::Response answer{.status = 200, .body = new_bytes, .etag = {}, .error = {}};
    auto_update::set_fetcher([&](const http::Request&) {
        ++requests;
        return answer;
    });
    auto_update::finish_start(state);
    r.check("a normal start has nothing to say", auto_update::take_notice() == auto_update::Notice::None);

    const auto wait = [&] {
        const ULONGLONG began = GetTickCount64();
        do {
            state.tasks.poll();
            auto_update::tick(state);
            Sleep(5);
        } while (auto_update::status().phase == Phase::Downloading && GetTickCount64() - began < 30000);
    };
    // The release check found this; what an earlier one left is dropped first, as by the switch.
    const auto release = [&](const std::string& version, const std::string& sha) {
        state.auto_update = false;
        auto_update::tick(state);
        state.auto_update = true;
        state.update_result = Result{version, true, "https://github.com/", sha, new_bytes.size()};
        wait();
    };
    const auto is = [](Phase phase, Problem problem = Problem::None) {
        return auto_update::status().phase == phase && auto_update::status().problem == problem;
    };
    const auto untouched = [&] {
        return install::is_installed(exe, old_sha) && !fs::exists(staged) && !fs::exists(previous);
    };

    r.check("the exe starts out as version 1.0.0", install::file_version(exe) == "1.0.0");

    state.update_result = Result{tag, true, "https://github.com/", new_sha, new_bytes.size()};
    wait();
    r.check("switched off: nothing is requested", is(Phase::Idle) && requests == 0 && untouched());
    state.version_check_skip_until = tag;
    release(tag, new_sha);
    r.check("skipped version: nothing is requested", is(Phase::Idle) && requests == 0 && untouched());
    state.version_check_skip_until.clear();
    state.offline = true;
    release(tag, new_sha);
    r.check("offline run: nothing is requested", is(Phase::Idle) && requests == 0 && untouched());
    state.offline = false;

    answer = {.status = 404, .body = {}, .etag = {}, .error = {}};
    release(tag, new_sha);
    r.check("file missing on GitHub", is(Phase::Failed, Problem::Download) && untouched());
    answer = {.status = 0, .body = {}, .etag = {}, .error = "no connection"};
    release(tag, new_sha);
    r.check("no connection", is(Phase::Failed, Problem::Download) && untouched());
    answer = {.status = 200, .body = new_bytes.substr(0, new_bytes.size() / 2), .etag = {}, .error = {}};
    release(tag, new_sha);
    r.check("download breaks off", is(Phase::Failed, Problem::Download) && untouched());
    answer = {.status = 200, .body = new_bytes, .etag = {}, .error = {}};
    release(tag, std::string(64, 'a'));
    r.check("other checksum than the release", is(Phase::Failed, Problem::Checksum) && untouched());
    release(tag, "");
    r.check("release without a checksum", auto_update::status().phase == Phase::Failed && untouched());
    release("v99.0.0", new_sha);
    r.check("exe of another version than the release", is(Phase::Failed, Problem::Checksum) && untouched());

    fs::create_directory(beside(exe, L".test"));
    release(tag, new_sha);
    r.check("folder refuses new files", is(Phase::Failed, Problem::Folder) && untouched());
    fs::remove(beside(exe, L".test"));

    (void)auto_update::take_notice();
    release(tag, new_sha);
    r.check("download is kept, hidden, next to the exe",
            is(Phase::Ready) && install::is_staged(exe, new_sha) &&
                (GetFileAttributesW(staged.c_str()) & FILE_ATTRIBUTE_HIDDEN) != 0 && install::is_installed(exe, old_sha));
    r.check("the user hears about it once", auto_update::take_notice() == auto_update::Notice::Ready &&
                                                auto_update::take_notice() == auto_update::Notice::None);
    state.auto_update = false;
    wait();
    r.check("switching it off deletes the download", is(Phase::Idle) && untouched());

    release(tag, new_sha);
    SetFileAttributesW(staged.c_str(), FILE_ATTRIBUTE_NORMAL);
    std::ofstream(staged, std::ios::binary | std::ios::app) << "x";
    auto_update::install_on_close();
    r.check("download changed on disk: not installed", untouched());

    // The same release again, as the next start sees it.
    const auto next_start = [&] {
        auto_update::set_status({});
        wait();
    };
    const int before = requests;
    next_start();
    r.check("the next start says so and does not download again", is(Phase::Failed, Problem::Install) && requests == before);
    auto_update::try_again();
    wait();
    r.check("\"Try again\" downloads it again", is(Phase::Ready) && requests == before + 1);
    next_start();
    r.check("a kept download is used without another request", is(Phase::Ready) && requests == before + 1);

    const auto while_locked = [&](const fs::path& file) {
        const HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        auto_update::install_on_close();
        CloseHandle(h);
    };
    while_locked(exe);
    r.check("exe held by another program: the old one stays", install::is_installed(exe, old_sha) && !fs::exists(previous));
    release(tag, new_sha);
    while_locked(staged);
    r.check("new file held by another program: the old one comes back",
            install::is_installed(exe, old_sha) && !fs::exists(previous));
    install::discard_staged(exe);

    answer.body = unstartable(new_bytes);
    release(tag, sha256_hex(answer.body));
    auto_update::install_on_close();
    const bool replaced = install::is_installed(exe, sha256_hex(answer.body));
    auto_update::start_again(L"--update-probe");  // without a folder it prints its usage and ends
    r.check("a new exe that does not start: the old one comes back", replaced && untouched());

    answer.body = new_bytes;
    release(tag, new_sha);
    r.check("the update is ready", is(Phase::Ready));
    auto_update::install_on_close();
    r.check("the running exe is replaced, the old one is kept",
            install::is_installed(exe, new_sha) && install::is_installed(previous, old_sha) && !fs::exists(staged) &&
                (GetFileAttributesW(exe.c_str()) & FILE_ATTRIBUTE_HIDDEN) == 0);
    auto_update::install_on_close();
    r.check("installing twice changes nothing",
            install::is_installed(exe, new_sha) && install::is_installed(previous, old_sha));
    auto_update::start_again(L"--update-probe \"" + dir.wstring() + L"\" --part new");
    // The new version starts while this one is still there, as after "Restart now".
    Sleep(1500);
    return r.failed() == 0 ? 0 : 1;
}

int new_version(const fs::path& dir) {
    Report r(dir, "new version");
    const fs::path exe = install::running_exe();
    r.check("it started from the same path", exe.parent_path() == copy_folder(dir));
    r.check("it is the new exe", install::file_version(exe) == kAppVersion);
    r.check("it sees that it replaced 1.0.0", install::previous_version(exe) == "1.0.0");
    AppState state;
    use_folder(state, dir);
    auto_update::finish_start(state);
    r.check("it says that it was updated", auto_update::take_notice() == auto_update::Notice::Updated);
    r.check("the old process still runs, so its file stays", fs::exists(beside(exe, L".previous")));
    Sleep(3000);
    auto_update::install_on_close();
    r.check("nothing is left next to the exe when it closes",
            !fs::exists(beside(exe, L".previous")) && !fs::exists(beside(exe, L".update")));
    std::ofstream(dir / L"new-version-done.txt") << r.failed();
    return 0;
}

int print(const fs::path& file) {
    int failed = 0;
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
        std::printf("%s\n", line.c_str());
        failed += line.find("FAILED") != std::string::npos ? 1 : 0;
    }
    return failed;
}

int run_all(const fs::path& dir) {
    const fs::path folder = copy_folder(dir);
    const fs::path copy = folder / L"steam-tracer-cleaner.exe";
    std::error_code ec;
    for (const fs::path& old :
         {folder, dir / L"data", dir / L"old version.txt", dir / L"new version.txt", dir / L"new-version-done.txt"}) {
        fs::remove_all(old, ec);
    }
    std::string bytes = read(install::running_exe());
    const bool made = stc::platform::fsx::write_text(dir / L"new-version.exe", bytes);
    set_version(bytes, 1, 0, 0);
    if (!made || !stc::platform::fsx::write_text(copy, bytes)) {
        std::fprintf(stderr, "error: cannot write into the folder\n");
        return 1;
    }

    std::wstring line = L"\"" + copy.wstring() + L"\" --update-probe \"" + dir.wstring() + L"\" --part old";
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    PROCESS_INFORMATION process{};
    DWORD code = 1;
    if (CreateProcessW(copy.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &start, &process)) {
        WaitForSingleObject(process.hProcess, 120000);
        GetExitCodeProcess(process.hProcess, &code);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    const ULONGLONG began = GetTickCount64();
    std::string failed_after = "1";
    while (code == 0 && GetTickCount64() - began < 20000) {
        if (std::ifstream done(dir / L"new-version-done.txt"); done >> failed_after) {
            break;
        }
        Sleep(100);
    }
    print(dir / L"old version.txt");
    print(dir / L"new version.txt");
    const bool ok = code == 0 && failed_after == "0";
    std::printf("update: %s\n", ok ? "every check passed" : "FAILED");
    return ok ? 0 : 1;
}

int online(const fs::path& dir) {
    {
        Report r(dir, "online");
        const auto release = stc::core::update_check::fetch_latest_release(stc::core::kRepoSlug, "0.0.1");
        r.check("GitHub names the latest release", release && release->newer_than_current);
        const Result found = release.value_or(Result{});
        r.check("it has an exe with a size and a checksum",
                !found.exe_url.empty() && found.exe_size > 1024 * 1024 && found.exe_sha256.size() == 64);

        http::Request request{.url = found.exe_url, .headers = {}, .max_bytes = found.exe_size};
        request.connect_timeout_ms = 10000;
        request.timeout_ms = 30000;
        const http::Response whole = http::get(request);
        r.check("the exe is downloaded, over GitHub's redirect to another host",
                whole.status == 200 && whole.body.size() == found.exe_size);
        r.check("its SHA-256 is the one GitHub lists", sha256_hex(whole.body) == found.exe_sha256);
        const fs::path target = dir / L"online" / L"app.exe";
        r.check("its version is the one of the release",
                stc::platform::fsx::write_text(target, "old") &&
                    install::stage(target, found.latest_tag, found.exe_sha256, whole.body));
        install::discard_staged(target);

        request.max_bytes = found.exe_size - 1;
        r.check("a longer file than announced is refused", http::get(request).status == 0);

        std::stop_source stop;
        request.max_bytes = found.exe_size;
        request.stop = stop.get_token();
        std::jthread cut([&stop] {
            Sleep(60);
            stop.request_stop();
        });
        const ULONGLONG began = GetTickCount64();
        const http::Response cut_off = http::get(request);
        r.check("closing the app ends a request at once", cut_off.status == 0 && GetTickCount64() - began < 2000);
    }
    const int failed = print(dir / L"online.txt");
    std::printf("update: %s\n", failed == 0 ? "every check passed" : "FAILED");
    return failed == 0 ? 0 : 1;
}

}  // namespace

int run_update_probe(UpdateProbe part, const fs::path& dir) {
    // The copies must not ask for administrator rights.
    SetEnvironmentVariableW(L"__COMPAT_LAYER", L"RunAsInvoker");
    std::error_code ec;
    fs::create_directories(dir, ec);
    stc::core::log::init(dir, part == UpdateProbe::OldVersion ? "old" : part == UpdateProbe::NewVersion ? "new" : "probe");
    int code = 1;
    switch (part) {
        case UpdateProbe::All: code = run_all(dir); break;
        case UpdateProbe::OldVersion: code = old_version(dir); break;
        case UpdateProbe::NewVersion: code = new_version(dir); break;
        case UpdateProbe::Online: code = online(dir); break;
    }
    std::fflush(stdout);
    stc::core::log::flush_all();
    return code;
}

}  // namespace stc::app
