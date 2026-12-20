#pragma once

#include <imgui.h>

namespace gmtools::imgui {

void apply_theme(bool dark);

ImVec4 accent_color();
ImVec4 muted_color();
ImVec4 error_color();
ImVec4 warning_color();
ImVec4 success_color();

} // namespace gmtools::imgui
