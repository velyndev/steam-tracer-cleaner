#include "core/profile.hpp"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <fstream>
#include <system_error>
#include <vector>

#include "core/i18n/i18n.hpp"

namespace stc::core {
namespace {

const std::vector<Profile>& builtins() {
    static const std::vector<Profile> profiles = [] {
        std::vector<Profile> p;
        p.push_back(Profile{
            N_("Quick Clean"),
            N_("Caches, logs and crash reports. Steam rebuilds all of it."),
            {"steam.dumps", "steam.logs", "steam.appcache", "steam.appcache_stats",
             "steam.depotcache", "steam.shadercache", "steam.workshop_temp",
             "steam.steamapps_downloading", "steam.avatarcache", "steam.tenfoot_httpcache",
             "steam.overlayhtmlcache", "crash.local_appdata"},
            {},
            false});
        p.push_back(Profile{
            N_("Account Reset"),
            N_("Quick Clean, plus saved sign-ins and Steam's cookies in your browsers. Excluded accounts "
               "stay signed in."),
            {"steam.dumps", "steam.logs", "steam.appcache", "steam.appcache_stats",
             "steam.depotcache", "steam.shadercache", "steam.workshop_temp",
             "steam.steamapps_downloading", "steam.avatarcache", "steam.tenfoot_httpcache",
             "steam.overlayhtmlcache", "crash.local_appdata", "steam.htmlcache",
             "browser.steam_cookies", "steam.config_vdf", "steam.local_vdf", "steam.loginusers",
             "steam.ssfn", "steam.reg.autologin", "steam.reg.users", "steam.reg.activeprocess",
             "steam.reg.apps", "steam.reg.url_handler", "steam.remoteclients",
             "steam.userdata_inventory_cache", "steam.userdata_librarycache",
             "steam.userdata_sharedconfig", "steam.userdata_ugcmsgcache"},
            {},
            false});
        p.push_back(Profile{
            N_("Full Wipe"),
            N_("Account Reset, plus game saves, screenshots and controller layouts. Excluded accounts "
               "are kept."),
            {"steam.dumps", "steam.logs", "steam.appcache", "steam.appcache_stats",
             "steam.depotcache", "steam.shadercache", "steam.workshop_temp",
             "steam.steamapps_downloading", "steam.avatarcache", "steam.tenfoot_httpcache",
             "steam.overlayhtmlcache", "crash.local_appdata", "steam.htmlcache",
             "browser.steam_cookies", "steam.config_vdf", "steam.local_vdf", "steam.loginusers",
             "steam.ssfn", "steam.reg.autologin", "steam.reg.users", "steam.reg.activeprocess",
             "steam.reg.apps", "steam.reg.url_handler", "steam.remoteclients", "steam.userdata",
             "steam.userdata_inventory_cache", "steam.userdata_librarycache",
             "steam.userdata_sharedconfig", "steam.userdata_shortcuts",
             "steam.userdata_screenshots", "steam.controller_configs",
             "steam.userdata_gamerecordings", "steam.userdata_ugcmsgcache"},
            {},
            true});
        p.push_back(Profile{
            N_("Game Reset"),
            N_("Saves and settings of the games you choose. Other games and excluded accounts are left "
               "alone."),
            {"steam.userdata"},
            {},  // populated by UI
            false});
        return p;
    }();
    return profiles;
}

}  // namespace

std::span<const Profile> built_in_profiles() {
    const auto& p = builtins();
    return {p.data(), p.size()};
}

std::optional<Profile> load_profile(const std::filesystem::path& json_path) {
    std::ifstream f(json_path);
    if (!f) {
        return std::nullopt;
    }
    nlohmann::json j;
    try {
        f >> j;
    } catch (const std::exception& e) {
        spdlog::warn("profile parse failed: {}", e.what());
        return std::nullopt;
    }

    Profile p;
    p.name = j.value("name", std::string{});
    p.description = j.value("description", std::string{});
    if (j.contains("target_ids")) {
        for (const auto& id : j.at("target_ids")) {
            p.target_ids.push_back(id.get<std::string>());
        }
    }
    if (j.contains("only_appids")) {
        for (const auto& id : j.at("only_appids")) {
            p.only_appids.push_back(id.get<std::uint32_t>());
        }
    }
    p.requires_confirmation = j.value("requires_confirmation", false);
    return p;
}

bool save_profile(const Profile& p, const std::filesystem::path& json_path) {
    nlohmann::json j;
    j["name"] = p.name;
    j["description"] = p.description;
    j["target_ids"] = p.target_ids;
    j["only_appids"] = p.only_appids;
    j["requires_confirmation"] = p.requires_confirmation;

    std::error_code ec;
    std::filesystem::create_directories(json_path.parent_path(), ec);
    std::ofstream f(json_path, std::ios::trunc);
    if (!f) {
        return false;
    }
    f << j.dump(4);
    return f.good();
}

}  // namespace stc::core
