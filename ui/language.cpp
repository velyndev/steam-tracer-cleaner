#include "ui/language.hpp"

#include <facet/widgets/common.h>

#include "app/app_state.hpp"
#include "app/translations.hpp"
#include "core/i18n/i18n.hpp"
#include "ui/fonts.hpp"

namespace stc::ui::language {
namespace {

bool g_reload = false;

// The texts Facet brings along that a page of this app can show.
void set_facet_strings() {
    facet::Strings s;
    s.mixed = tr("Mixed");
    s.loading = tr("Loading");
    s.empty = tr("Nothing to show");
    s.noResults = tr("No results");
    s.loadFailed = tr("Could not load");
    s.select = tr("Select");
    s.confirm = tr("OK");
    s.cancel = tr("Cancel");
    s.close = tr("Close");
    s.more = tr("More");
    s.clear = tr("Clear");
    s.search = tr("Search");
    s.copy = tr("Copy");
    s.copied = tr("Copied");
    s.show = tr("Show");
    s.hide = tr("Hide");
    s.remove = tr("Remove");
    s.selectAll = tr("Select all");
    s.reset = tr("Reset");
    s.back = tr("Back");
    s.next = tr("Next");
    s.previous = tr("Previous");
    s.browse = tr("Browse");
    s.minimize = tr("Minimize");
    s.maximize = tr("Maximize");
    s.restore = trc("window", "Restore");
    s.themeLight = trc("theme", "Light");
    s.themeDark = trc("theme", "Dark");
    s.themeSystem = trc("theme", "System");
    s.invalidValue = tr("Not a valid value");
    s.increase = tr("Increase");
    s.decrease = tr("Decrease");
    s.selectedCount = tr("{count} selected");
    s.collapse = tr("Collapse");
    s.expand = tr("Expand");
    s.recent = tr("Recent");
    s.sortAscending = tr("Sort ascending");
    s.sortDescending = tr("Sort descending");
    s.columns = tr("Columns");
    s.resultCount = tr("{count} results");
    s.resultCountOne = tr("{count} result");
    s.locked = tr("Locked");
    s.themeDefaultAccent = tr("Theme default");
    s.customColor = tr("Custom color");
    s.original = tr("Original");
    s.colorRed = tr("Red");
    s.colorGreen = tr("Green");
    s.colorBlue = tr("Blue");
    s.colorAlpha = tr("Alpha");
    s.colorHue = tr("Hue");
    s.colorSaturation = tr("Saturation");
    s.colorValue = tr("Brightness");
    facet::SetStrings(s);
}

void show(const stc::app::AppState& state, const std::string& code) {
    stc::app::translations::show(state, code);
    fonts::set_language(code);
    set_facet_strings();
}

}  // namespace

void apply(const stc::app::AppState& state) { show(state, stc::app::translations::resolve(state.language)); }

void before_frame(stc::app::AppState& state) {
    // Resolved again only when the setting changed: "" asks Windows.
    static std::string setting = "\n";
    static std::string wanted;
    if (setting != state.language) {
        setting = state.language;
        wanted = stc::app::translations::resolve(setting);
    }
    const bool changed = wanted != i18n::current_language();
    // Not short-circuited away: a file that arrived belongs to the reload below either way.
    const bool arrived = stc::app::translations::take_downloaded();
    if (!changed && !arrived && !g_reload) {
        return;
    }
    g_reload = false;
    show(state, wanted);
    if (changed) {
        stc::app::translations::fetch(state, wanted);
    }
}

void choose(stc::app::AppState& state, const std::string& code) {
    if (state.language == code) {
        return;
    }
    state.language = code;
    state.save_app_settings();
}

void reload() { g_reload = true; }

}  // namespace stc::ui::language
