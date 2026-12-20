#include "dialogs/settings_dialog.hpp"

#include "app.hpp"
#include "common/format.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>

namespace gmtools::imgui {

void SettingsDialogState::open_dialog(App& app) {
    open = true;
    draft_dark_theme = app.settings.dark_theme;
    draft_remember_directories = app.settings.remember_directories;
    draft_remember_export_settings = app.settings.remember_export_settings;
    error_text.clear();
}

void SettingsDialogState::close_dialog() {
    open = false;
    ImGui::CloseCurrentPopup();
}

void SettingsDialogState::draw(App& app) {
    if (!open)
        return;
    constexpr const char* id = "设置###gmtools_settings_modal";
    if (!ImGui::IsPopupOpen(id))
        ImGui::OpenPopup(id);
    if (!begin_modal(id, ImVec2(500.0f, 330.0f), ImVec2(380.0f, 260.0f)))
        return;

    bool close = false;
    ImGui::TextColored(accent_color(), "基础设置");
    ImGui::Separator();

    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 6.0f;
    ImGui::BeginChild("##settings_body", ImVec2(0.0f, -footer_height), false);
    ImGui::TextUnformatted("界面语言");
    ImGui::SameLine(140.0f);
    ImGui::TextDisabled("中文（English 切换将在 G05 阶段接入）");
    ImGui::TextUnformatted("界面主题");
    ImGui::SameLine(140.0f);
    if (ImGui::BeginCombo("##theme", draft_dark_theme ? "深色" : "浅色")) {
        if (ImGui::Selectable("浅色", !draft_dark_theme))
            draft_dark_theme = false;
        if (ImGui::Selectable("深色", draft_dark_theme))
            draft_dark_theme = true;
        ImGui::EndCombo();
    }
    muted_text("完整中英文切换、跟随系统主题与旧 Qt 设置迁移安排在 G05 阶段。");
    ImGui::Spacing();
    ImGui::Checkbox("记住最近打开的目录", &draft_remember_directories);
    tooltip_if_hovered("关闭后不保存输入/输出目录，仅影响后续选择对话框的起始目录。");
    ImGui::Checkbox("记住上次导出格式与输出单位", &draft_remember_export_settings);
    tooltip_if_hovered("只保存导出配置，不保存当前文件身份、通道参数修改或覆盖授权。");
    ImGui::Spacing();
    const std::string settings_path = path_to_utf8(settings_file_path());
    ImGui::PushTextWrapPos(0.0f);
    muted_text("设置文件：" + settings_path);
    ImGui::PopTextWrapPos();
    if (!app.notices.empty()) {
        ImGui::Spacing();
        muted_text("启动提示");
        std::string notices;
        for (const auto& notice : app.notices) {
            if (!notices.empty())
                notices += '\n';
            notices += notice;
        }
        text_panel("##startup_notices", notices, ImVec2(0.0f, 70.0f), true);
    }
    if (!error_text.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(error_color(), "%s", error_text.c_str());
    }
    ImGui::EndChild();
    ImGui::Separator();
    if (ImGui::Button("取消", ImVec2(100.0f, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        close = true;
    ImGui::SameLine();
    if (primary_button("应用", ImVec2(120.0f, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        app.settings.dark_theme = draft_dark_theme;
        app.settings.remember_directories = draft_remember_directories;
        app.settings.remember_export_settings = draft_remember_export_settings;
        if (!app.settings.remember_directories) {
            app.settings.last_input_dir.clear();
            app.settings.last_output_dir.clear();
        }
        if (!app.settings.remember_export_settings) {
            app.settings.export_format = FormatId::Csv;
            app.settings.export_unit.reset();
        }
        app.apply_theme_setting();
        app.save_settings_now();
        app.set_status("设置已应用");
        close = true;
    }
    if (close)
        close_dialog();
    ImGui::EndPopup();
}

} // namespace gmtools::imgui
