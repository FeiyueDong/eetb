#include "common/ui_helpers.hpp"

#include "common/localization.hpp"
#include "common/theme.hpp"

#include <algorithm>

namespace gmtools::imgui {

void section_heading(const char* text) {
    ImGui::Spacing();
    ImGui::TextColored(accent_color(), "%s", text);
}

void muted_text(const char* text) { ImGui::TextColored(muted_color(), "%s", text); }

void muted_text(const std::string& text) { ImGui::TextColored(muted_color(), "%s", text.c_str()); }

void truncated_text(const char* id, const std::string& text, const std::string& tooltip, float width) {
    const float available = width > 0.0f ? width : std::max(40.0f, ImGui::GetContentRegionAvail().x);
    ImGui::PushID(id);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    // Selectable text would capture the horizontal wheel; a non-interactive
    // clipped child keeps long names compact and exposes the full value as a
    // tooltip, matching the compact sidebar contract.
    ImGui::BeginChild("##clip", ImVec2(available, ImGui::GetTextLineHeight()), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                          ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground);
    ImGui::PushClipRect(ImGui::GetCursorScreenPos(),
                        ImVec2(ImGui::GetCursorScreenPos().x + available,
                               ImGui::GetCursorScreenPos().y + ImGui::GetTextLineHeight()),
                        true);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopClipRect();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tooltip.empty() ? text.c_str() : tooltip.c_str());
    ImGui::PopID();
}

bool primary_button(const char* label, const ImVec2& size) {
    const auto accent = accent_color();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(accent.x, accent.y, accent.z, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                          ImVec4(accent.x * 1.12f, accent.y * 1.12f, accent.z * 1.12f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                          ImVec4(accent.x * 0.90f, accent.y * 0.90f, accent.z * 0.90f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    return pressed;
}

void text_panel(const char* id, const std::string& text, const ImVec2& size, bool wrap,
                const std::string& empty_text) {
    ImGui::PushID(id);
    ImGui::BeginChild("##panel", size, ImGuiChildFlags_Borders,
                      wrap ? 0 : ImGuiWindowFlags_HorizontalScrollbar);
    if (text.empty()) {
        muted_text(tr(empty_text));
    } else if (wrap) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
    } else {
        ImGui::TextUnformatted(text.c_str());
    }
    ImGui::EndChild();
    ImGui::PopID();
}

void wrapped_text(const std::string& text) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
}

void center_next_window(const ImVec2& size) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(std::max(0.0f, (display.x - size.x) * 0.5f),
                                   std::max(0.0f, (display.y - size.y) * 0.5f)),
                            ImGuiCond_Appearing);
}

bool begin_modal(const char* id, const ImVec2& initial_size, const ImVec2& min_size, bool* open,
                 ImGuiWindowFlags flags) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 size(std::min(initial_size.x, std::max(320.0f, display.x * 0.94f)),
                      std::min(initial_size.y, std::max(240.0f, display.y * 0.92f)));
    center_next_window(size);
    ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(min_size,
                                        ImVec2(std::max(min_size.x, display.x * 0.96f),
                                               std::max(min_size.y, display.y - 40.0f)));
    return ImGui::BeginPopupModal(id, open, flags | ImGuiWindowFlags_NoSavedSettings);
}

void tooltip_if_hovered(const std::string& text) {
    if (ImGui::IsItemHovered() && !text.empty())
        ImGui::SetTooltip("%s", text.c_str());
}

} // namespace gmtools::imgui
