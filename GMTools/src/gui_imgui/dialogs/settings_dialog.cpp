#include "dialogs/settings_dialog.hpp"

#include "app.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>

namespace gmtools::imgui {

void SettingsDialogState::open_dialog(App& app) {
    open = true;
    draft_language = app.settings.language_mode;
    draft_theme = app.settings.theme_mode;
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
    const std::string modal_title = std::string{tr("设置")} + "###gmtools_settings_modal";
    const char* id = modal_title.c_str();
    if (!ImGui::IsPopupOpen(id))
        ImGui::OpenPopup(id);
    if (!begin_modal(id, ImVec2(500.0f, 330.0f), ImVec2(380.0f, 260.0f)))
        return;

    bool close = false;
    ImGui::TextColored(accent_color(), "%s", tr("基础设置"));
    ImGui::Separator();

    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 6.0f;
    ImGui::BeginChild("##settings_body", ImVec2(0.0f, -footer_height), false);
    ImGui::TextUnformatted(tr("界面语言"));
    ImGui::SameLine(140.0f);
    const auto language_label = [](LanguageSetting value) {
        switch (value) {
        case LanguageSetting::System: return tr("跟随系统");
        case LanguageSetting::Chinese: return tr("中文");
        case LanguageSetting::English: return tr("英文");
        }
        return tr("跟随系统");
    };
    ImGui::SetNextItemWidth(210.0f);
    if (ImGui::BeginCombo("##language", language_label(draft_language))) {
        for (const auto value : {LanguageSetting::System, LanguageSetting::Chinese,
                                 LanguageSetting::English}) {
            if (ImGui::Selectable(language_label(value), draft_language == value))
                draft_language = value;
        }
        ImGui::EndCombo();
    }
    tooltip_if_hovered(tr("切换界面语言不会清空当前记录、处理配方或分析缓存；业务字段与文件名保持原样。"));
    ImGui::TextUnformatted(tr("界面主题"));
    ImGui::SameLine(140.0f);
    const auto theme_label = [](ThemeSetting value) {
        switch (value) {
        case ThemeSetting::System: return tr("跟随系统");
        case ThemeSetting::Light: return tr("浅色");
        case ThemeSetting::Dark: return tr("深色");
        }
        return tr("跟随系统");
    };
    ImGui::SetNextItemWidth(210.0f);
    if (ImGui::BeginCombo("##theme", theme_label(draft_theme))) {
        for (const auto value : {ThemeSetting::System, ThemeSetting::Light, ThemeSetting::Dark}) {
            if (ImGui::Selectable(theme_label(value), draft_theme == value))
                draft_theme = value;
        }
        ImGui::EndCombo();
    }
    tooltip_if_hovered(tr("跟随系统优先读取系统语言/主题接口；无法可靠获取时回退为中文与浅色主题。"));
    ImGui::Spacing();
    ImGui::Checkbox((std::string{tr("记住最近打开的目录")} + "##remember_directories").c_str(),
                    &draft_remember_directories);
    tooltip_if_hovered(tr("关闭后不保存输入/输出目录，仅影响后续选择对话框的起始目录。"));
    ImGui::Checkbox((std::string{tr("记住上次导出格式与输出单位")} + "##remember_export_settings").c_str(),
                    &draft_remember_export_settings);
    tooltip_if_hovered(tr("只保存导出配置，不保存当前文件身份、通道参数修改或覆盖授权。"));
    ImGui::Spacing();
    const std::string settings_path = path_to_utf8(settings_file_path());
    ImGui::PushTextWrapPos(0.0f);
    muted_text(tr("设置文件：") + settings_path);
    ImGui::PopTextWrapPos();
    if (!app.notices.empty()) {
        ImGui::Spacing();
        muted_text(tr("启动提示"));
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
    if (ImGui::Button(tr("取消"), ImVec2(100.0f, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        close = true;
    ImGui::SameLine();
    if (primary_button(tr("应用"), ImVec2(120.0f, 0.0f)) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        app.settings.language_mode = draft_language;
        app.settings.theme_mode = draft_theme;
        app.settings.language = std::string{language_setting_code(draft_language)};
        app.settings.dark_theme = resolve_dark_theme(draft_theme);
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
        set_ui_language(effective_language(draft_language));
        app.apply_theme_setting();
        app.save_settings_now();
        app.set_status(tr("设置已应用"));
        close = true;
    }
    if (close)
        close_dialog();
    ImGui::EndPopup();
}

} // namespace gmtools::imgui
