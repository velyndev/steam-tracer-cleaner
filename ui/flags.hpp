#pragma once

#include <string_view>

#include <imgui.h>

namespace stc::ui {

// The flag shown for a language code of i18n::languages(), drawn into a 4:3 box of `height`
// pixels centered on `center`, with a hairline edge so white flags keep their shape. English shows
// the flag of the United States, whose spelling the English texts use. Draws nothing for an
// unknown code.
void draw_flag(ImDrawList* draw_list, std::string_view language, ImVec2 center, float height);

}  // namespace stc::ui
