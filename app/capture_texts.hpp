#pragma once

#include <string>
#include <vector>

namespace stc::app {

// What is wrong with the texts of the frame Dear ImGui rendered last, one line each, for the
// --cuts report of the capture mode: a longer language needs more room than the English a layout
// was made with.
//   cut   the text ends in an ellipsis
//   clip  the text runs out of the side of the area it is drawn in
//   over  the text runs into another text on the same line
std::vector<std::string> find_text_problems();

}  // namespace stc::app
