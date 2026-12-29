#pragma once

// Facet owns the UI fonts: facet::Init loads Segoe UI Variable (or the static Segoe UI files) into
// the font atlas, one ImFont per weight. This module merges the fallback faces Windows ships into
// those fonts, so the glyphs Segoe UI lacks still draw: Chinese, Japanese and Korean texts and
// Steam names, and symbols.

#include <string_view>

namespace stc::ui::fonts {

// Call after every successful facet::Init (facet::Shutdown removes the fonts and the merged faces
// with them) and before the next ImGui::NewFrame. Calling it again for the same fonts does
// nothing. A font file that Windows does not have is skipped.
void attach_fallbacks();

// The language the UI is shown in: a Chinese, Japanese or Korean UI draws with its own face
// (Yu Gothic for Japanese), also in bold. Reloads the fonts when that changes something, so call
// it between frames only.
void set_language(std::string_view code);

}  // namespace stc::ui::fonts
