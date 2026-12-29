#include <doctest/doctest.h>

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "core/sha256.hpp"
#include "core/update_check.hpp"
#include "core/update_install.hpp"
#include "platform/fs.hpp"

namespace install = stc::core::update_install;
namespace fs = std::filesystem;
using stc::core::sha256_hex;

namespace {

// A file with a version resource, taken from Windows, with its version replaced: what the updater
// reads of an exe.
std::string exe_of_version(std::uint16_t major, std::uint16_t minor, std::uint16_t patch) {
    wchar_t system[MAX_PATH] = {};
    GetSystemDirectoryW(system, MAX_PATH);
    std::string bytes = stc::platform::fsx::read_text(fs::path(system) / L"where.exe", install::kMaxExe).value_or("");
    // VS_FIXEDFILEINFO: its signature, then its structure version, then the file version.
    constexpr unsigned char kStart[] = {0xBD, 0x04, 0xEF, 0xFE, 0x00, 0x00, 0x01, 0x00};
    const std::uint32_t version[] = {static_cast<std::uint32_t>(major) << 16 | minor, static_cast<std::uint32_t>(patch) << 16};
    for (std::size_t i = 0; i + 16 <= bytes.size(); ++i) {
        if (std::memcmp(&bytes[i], kStart, sizeof(kStart)) == 0) {
            std::memcpy(&bytes[i + 8], version, sizeof(version));
        }
    }
    return bytes;
}

// An installed "app" of version 1.0.0 in a folder of its own.
struct App {
    fs::path folder = fs::temp_directory_path() / (L"stc-update-" + std::to_wstring(GetCurrentProcessId()));
    fs::path exe = folder / L"app.exe";
    fs::path staged = folder / L"app.exe.update";
    fs::path previous = folder / L"app.exe.previous";
    std::string old_bytes = exe_of_version(1, 0, 0);
    std::string new_bytes = exe_of_version(3, 1, 0);
    std::string old_sha = sha256_hex(old_bytes);
    std::string new_sha = sha256_hex(new_bytes);

    App() {
        std::error_code ec;
        fs::remove_all(folder, ec);
        CHECK(stc::platform::fsx::write_text(exe, old_bytes));
    }
    ~App() {
        std::error_code ec;
        fs::remove_all(folder, ec);
    }
    bool untouched() const { return install::is_installed(exe, old_sha) && !fs::exists(staged) && !fs::exists(previous); }
};

bool hidden(const fs::path& path) { return (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_HIDDEN) != 0; }

// Keeps other programs from renaming or changing a file.
struct Lock {
    HANDLE file;
    explicit Lock(const fs::path& path)
        : file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)) {}
    ~Lock() { CloseHandle(file); }
};

std::string release(const std::string& name, const std::string& digest, const std::string& url) {
    return R"({"tag_name": "v3.1.0", "assets": [{"name": "steam-tracer-cleaner.exe.sha256", "size": 66, "digest": null,)"
           R"( "browser_download_url": "https://github.com/o/r/releases/download/v3.1.0/steam-tracer-cleaner.exe.sha256"},)"
           R"( {"name": ")" + name + R"(", "size": 5334016, "digest": )" + digest + R"(, "browser_download_url": ")" + url +
           R"("}]})";
}

}  // namespace

TEST_CASE("sha256_hex gives the published test values") {
    CHECK(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_CASE("a release's exe counts only with a checksum and from the repository's own releases") {
    using stc::core::update_check::parse_release;
    const std::string name = "steam-tracer-cleaner.exe";
    const std::string url = "https://github.com/o/r/releases/download/v3.1.0/" + name;
    const std::string sum(64, 'a');
    const std::string digest = "\"sha256:" + sum + "\"";

    const auto good = parse_release(release(name, digest, url), "o/r", "2.0.0");
    REQUIRE(good);
    CHECK(good->latest_tag == "v3.1.0");
    CHECK(good->newer_than_current);
    CHECK(good->exe_url == url);
    CHECK(good->exe_sha256 == sum);
    CHECK(good->exe_size == 5334016);

    for (const std::string& json :
         {release("other.exe", digest, url), release(name, "null", url), release(name, "\"md5:1234\"", url),
          release(name, "\"sha256:1234\"", url),
          release(name, digest, "https://github.com/someone/else/releases/download/v3.1.0/" + name),
          release(name, digest, "http://github.com/o/r/releases/download/v3.1.0/" + name),
          std::string(R"({"tag_name": "v3.1.0"})"), std::string(R"({"tag_name": "v3.1.0", "assets": [7]})")}) {
        const auto refused = parse_release(json, "o/r", "2.0.0");
        REQUIRE(refused);
        CHECK(refused->newer_than_current);  // the user still hears about it
        CHECK(refused->exe_url.empty());
        CHECK(refused->exe_sha256.empty());
        CHECK(refused->exe_size == 0);
    }
    CHECK_FALSE(parse_release("[]", "o/r", "2.0.0"));
    CHECK_FALSE(parse_release("not json", "o/r", "2.0.0"));
    CHECK_FALSE(parse_release(release(name, digest, url), "o/r", "3.1.0")->newer_than_current);
}

TEST_CASE("an update replaces the exe and keeps the old one until it is removed") {
    const App app;
    CHECK(install::file_version(app.exe) == "1.0.0");
    CHECK(install::can_replace(app.exe));
    CHECK(app.untouched());

    REQUIRE(install::stage(app.exe, "v3.1.0", app.new_sha, app.new_bytes));
    CHECK(install::is_staged(app.exe, app.new_sha));
    CHECK(install::staged_version(app.exe) == "3.1.0");
    CHECK(hidden(app.staged));
    CHECK(install::is_installed(app.exe, app.old_sha));

    CHECK(install::install(app.exe, app.new_sha));
    CHECK(install::is_installed(app.exe, app.new_sha));
    CHECK_FALSE(hidden(app.exe));
    CHECK(hidden(app.previous));
    CHECK(install::previous_version(app.exe) == "1.0.0");
    CHECK_FALSE(fs::exists(app.staged));
    CHECK(install::install(app.exe, app.new_sha));  // a second time changes nothing
    CHECK(install::previous_version(app.exe) == "1.0.0");

    install::remove_previous(app.exe);
    CHECK_FALSE(fs::exists(app.previous));
    CHECK_FALSE(install::undo(app.exe));
}

TEST_CASE("undo brings the old exe back") {
    const App app;
    REQUIRE(install::stage(app.exe, "v3.1.0", app.new_sha, app.new_bytes));
    REQUIRE(install::install(app.exe, app.new_sha));
    CHECK(install::undo(app.exe));
    CHECK(app.untouched());
    CHECK_FALSE(hidden(app.exe));
}

TEST_CASE("a download that is not the release's file is not kept") {
    const App app;
    CHECK_FALSE(install::stage(app.exe, "v3.1.0", app.old_sha, app.new_bytes));
    CHECK_FALSE(install::stage(app.exe, "v3.1.0", "", app.new_bytes));
    CHECK_FALSE(install::stage(app.exe, "v3.2.0", app.new_sha, app.new_bytes));  // another version than the release
    CHECK_FALSE(install::stage(app.exe, "nonsense", app.new_sha, app.new_bytes));
    CHECK_FALSE(install::stage(app.exe, "v3.1.0", sha256_hex("text"), "text"));  // no version at all
    CHECK(app.untouched());
}

TEST_CASE("a download that changed on disk is not installed") {
    const App app;
    REQUIRE(install::stage(app.exe, "v3.1.0", app.new_sha, app.new_bytes));
    SetFileAttributesW(app.staged.c_str(), FILE_ATTRIBUTE_NORMAL);
    std::ofstream(app.staged, std::ios::binary | std::ios::app) << "x";
    CHECK_FALSE(install::is_staged(app.exe, app.new_sha));
    CHECK_FALSE(install::install(app.exe, app.new_sha));
    CHECK_FALSE(install::install(app.exe, ""));
    install::discard_staged(app.exe);
    CHECK(app.untouched());
}

TEST_CASE("files held by another program leave the old exe in place") {
    const App app;
    REQUIRE(install::stage(app.exe, "v3.1.0", app.new_sha, app.new_bytes));
    {
        const Lock lock(app.exe);
        CHECK_FALSE(install::can_replace(app.exe));
        CHECK_FALSE(install::install(app.exe, app.new_sha));
    }
    CHECK(install::is_installed(app.exe, app.old_sha));
    {
        const Lock lock(app.staged);
        CHECK_FALSE(install::install(app.exe, app.new_sha));
    }
    CHECK(install::is_installed(app.exe, app.old_sha));
    CHECK_FALSE(fs::exists(app.previous));
}

TEST_CASE("a folder that refuses new files is noticed before the download") {
    const App app;
    fs::create_directory(app.folder / L"app.exe.test");  // takes the name of the file it tries to create
    CHECK_FALSE(install::can_replace(app.exe));
    fs::remove(app.folder / L"app.exe.test");
    CHECK(install::can_replace(app.exe));
    CHECK(app.untouched());
}
