#pragma once

#include <imgui.h>

#include <string>
#include <string_view>

namespace gmtools::imgui {

void section_heading(const char* text);
void muted_text(const char* text);
void muted_text(const std::string& text);
void truncated_text(const char* id, const std::string& text, const std::string& tooltip,
                    float width = -1.0f);
bool primary_button(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f));
void text_panel(const char* id, const std::string& text, const ImVec2& size, bool wrap = false,
                const std::string& empty_text = "（无）");
void wrapped_text(const std::string& text);
bool begin_modal(const char* id, const ImVec2& initial_size, const ImVec2& min_size,
                 bool* open = nullptr, ImGuiWindowFlags flags = 0);
void center_next_window(const ImVec2& size);
void tooltip_if_hovered(const std::string& text);

} // namespace gmtools::imgui
