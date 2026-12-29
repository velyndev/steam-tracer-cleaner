#include "core/update_install.hpp"

#include <windows.h>

#include <shellapi.h>

#include <spdlog/spdlog.h>

#include <optional>
#include <system_error>
#include <vector>

#include "core/sha256.hpp"
#include "core/update_check.hpp"
#include "platform/fs.hpp"

namespace stc::core::update_install {

namespace fs = std::filesystem;

namespace {

fs::path beside(const fs::path& exe, const wchar_t* ending) {
    fs::path out = exe;
    out += ending;
    return out;
}
fs::path staged_path(const fs::path& exe) { return beside(exe, L".update"); }
fs::path previous_path(const fs::path& exe) { return beside(exe, L".previous"); }

bool is_there(const fs::path& path) {
    std::error_code ec;
    return fs::exists(path, ec);
}

void remove_quietly(const fs::path& path) {
    std::error_code ec;
    fs::remove(path, ec);
}

bool has_checksum(const fs::path& path, std::string_view sha256) {
    if (sha256.empty() || !is_there(path)) {
        return false;
    }
    const std::optional<std::string> bytes = platform::fsx::read_text(path, kMaxExe);
    return bytes && sha256_hex(*bytes) == sha256;
}

// A virus scanner can hold a file for a moment, so a refused rename is tried again for a second.
bool move(const fs::path& from, const fs::path& to) {
    for (int attempt = 0;; ++attempt) {
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING)) {
            return true;
        }
        const DWORD error = GetLastError();
        const bool busy = error == ERROR_SHARING_VIOLATION || error == ERROR_ACCESS_DENIED;
        if (!busy || attempt == 10) {
            spdlog::error("update: renaming to {} failed (error {})", to.filename().string(), error);
            return false;
        }
        Sleep(100);
    }
}

bool same_version(std::string_view a, std::string_view b) {
    // semver_less is false for text it cannot read, so the last two keep unreadable ones apart.
    return !update_check::semver_less(a, b) && !update_check::semver_less(b, a) &&
           update_check::semver_less("0.0.0", a) && update_check::semver_less("0.0.0", b);
}

}  // namespace

fs::path running_exe() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (n == 0) {
            return {};
        }
        if (n < path.size()) {
            path.resize(n);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

std::string file_version(const fs::path& exe) {
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(exe.c_str(), &ignored);
    if (size == 0) {
        return {};
    }
    std::vector<unsigned char> data(size);
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!GetFileVersionInfoW(exe.c_str(), 0, size, data.data()) ||
        !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || info == nullptr) {
        return {};
    }
    return std::to_string(HIWORD(info->dwFileVersionMS)) + "." + std::to_string(LOWORD(info->dwFileVersionMS)) + "." +
           std::to_string(HIWORD(info->dwFileVersionLS));
}

bool can_replace(const fs::path& exe) {
    constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    const HANDLE self = CreateFileW(exe.c_str(), DELETE, kShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
    if (self == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(self);
    const HANDLE probe = CreateFileW(beside(exe, L".test").c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS,
                                     FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (probe == INVALID_HANDLE_VALUE) {
        return false;
    }
    CloseHandle(probe);
    return true;
}

bool stage(const fs::path& exe, std::string_view tag, std::string_view sha256, std::string_view bytes) {
    const fs::path file = staged_path(exe);
    if (sha256.empty() || sha256_hex(bytes) != sha256) {
        spdlog::error("update: the download does not match its checksum");
        return false;
    }
    if (!platform::fsx::write_text(file, bytes)) {
        spdlog::error("update: the download could not be kept");
        return false;
    }
    // A release whose exe still carried the old version would be installed again on every start.
    if (const std::string version = file_version(file); !same_version(version, tag)) {
        spdlog::error("update: release {} holds an exe of version '{}'", tag, version);
        remove_quietly(file);
        return false;
    }
    SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_HIDDEN);
    return true;
}

bool is_staged(const fs::path& exe, std::string_view sha256) { return has_checksum(staged_path(exe), sha256); }
std::string staged_version(const fs::path& exe) { return file_version(staged_path(exe)); }
void discard_staged(const fs::path& exe) { remove_quietly(staged_path(exe)); }
bool is_installed(const fs::path& exe, std::string_view sha256) { return has_checksum(exe, sha256); }

bool install(const fs::path& exe, std::string_view sha256) {
    if (is_installed(exe, sha256)) {
        return true;
    }
    const fs::path fresh = staged_path(exe);
    const fs::path previous = previous_path(exe);
    if (!is_staged(exe, sha256)) {
        spdlog::error("update: the kept download is gone or has changed; it is not used");
        return false;
    }
    if (!move(exe, previous)) {
        return false;
    }
    if (!move(fresh, exe)) {
        if (!move(previous, exe)) {
            spdlog::error("update: the exe is left as {}", previous.filename().string());
        }
        return false;
    }
    SetFileAttributesW(exe.c_str(), FILE_ATTRIBUTE_NORMAL);
    SetFileAttributesW(previous.c_str(), FILE_ATTRIBUTE_HIDDEN);
    return true;
}

bool undo(const fs::path& exe) {
    const fs::path previous = previous_path(exe);
    if (!is_there(previous) || !move(previous, exe)) {
        return false;
    }
    SetFileAttributesW(exe.c_str(), FILE_ATTRIBUTE_NORMAL);
    return true;
}

std::string previous_version(const fs::path& exe) { return file_version(previous_path(exe)); }
void remove_previous(const fs::path& exe) { remove_quietly(previous_path(exe)); }

bool launch(const fs::path& exe, const std::wstring& args) {
    std::wstring line = L"\"" + exe.wstring() + L"\"" + (args.empty() ? L"" : L" " + args);
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    PROCESS_INFORMATION process{};
    const std::wstring folder = exe.parent_path().wstring();
    if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(), &start, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return true;
    }
    const DWORD error = GetLastError();
    if (error != ERROR_ELEVATION_REQUIRED) {
        spdlog::error("update: starting {} failed (error {})", exe.filename().string(), error);
        return false;
    }
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpFile = exe.c_str();
    info.lpParameters = args.c_str();
    info.lpDirectory = folder.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info)) {
        return true;
    }
    // Someone who answers the question with No still has a working app: the new exe is in place.
    return GetLastError() == ERROR_CANCELLED;
}

}  // namespace stc::core::update_install
