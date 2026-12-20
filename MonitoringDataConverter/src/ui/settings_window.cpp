#include "ui.hpp"

#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

namespace mdc::ui {
namespace {
bool optional_sensitivity_input(const char *id, std::optional<double> &value) {
    bool changed = false;
    ImGui::PushID(id);
    bool enabled = value.has_value();
    if (ImGui::Checkbox("启用", &enabled)) {
        if (enabled) {
            if (!value) value = 1.0;
        } else {
            value.reset();
        }
        changed = true;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(200.0f);
    double number = value.value_or(0.0);
    ImGui::BeginDisabled(!enabled);
    if (ImGui::InputDouble("##fallback_value", &number, 0.0, 0.0, "%.10g")) {
        if (std::isfinite(number) && number > 0.0) {
            value = number;
            changed = true;
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("count/(m/s²)");
    if (enabled && (!value || !std::isfinite(*value) || *value <= 0.0))
        ImGui::TextColored(ImVec4(0.85f, 0.25f, 0.2f, 1.0f), "请输入正数");
    ImGui::PopID();
    return changed;
}

bool validate_draft(const AppSettings &settings, std::string &error) {
    if (!std::isfinite(settings.font_scale) || settings.font_scale < 0.75f ||
        settings.font_scale > 2.0f) {
        error = "字体缩放必须在 0.75 到 2.0 之间";
        return false;
    }
    if (settings.export_defaults.precision < 1 || settings.export_defaults.precision > 17) {
        error = "数值精度必须在 1 到 17 位有效数字之间";
        return false;
    }
    if (!valid_direction_order(settings.export_defaults.order)) {
        error = "默认通道顺序无效";
        return false;
    }
    const auto check_sensitivity = [&](const std::optional<double> &value) {
        return !value || (std::isfinite(*value) && *value > 0.0);
    };
    if (!check_sensitivity(settings.dat.fallback_sensitivity) ||
        !check_sensitivity(settings.tdms.fallback_sensitivity) ||
        !check_sensitivity(settings.modified_mseed.fallback_sensitivity)) {
        error = "备用灵敏度必须是正数，或取消启用";
        return false;
    }
    return true;
}
} // namespace

void draw_settings_window(App &app) {
    if (!app.settings_dialog_open) return;
    static const char *kPopup = "设置##mdc";
    if (!ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
    ImGui::SetNextWindowSize(ImVec2(680.0f, 0.0f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        app.settings_dialog_open = false;
        return;
    }
    auto &draft = app.settings_draft;

    if (ImGui::CollapsingHeader("程序设置", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Checkbox("深色主题", &draft.dark_theme);
        ImGui::SliderFloat("字体缩放", &draft.font_scale, 0.75f, 2.0f, "%.2f");
        ImGui::TextDisabled("保存后立即应用；窗口尺寸和上次目录在退出时自动保存。");
        ImGui::TextWrapped("上次输入目录：%s", app.settings.last_input_dir.empty() ? "（未设置）"
                                                                                  : app.settings.last_input_dir.c_str());
        ImGui::TextWrapped("上次输出目录：%s", app.settings.last_output_dir.empty() ? "（未设置）"
                                                                                    : app.settings.last_output_dir.c_str());
    }
    if (ImGui::CollapsingHeader("读取默认设置", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextDisabled("仅在文件缺少有效灵敏度时使用；文件内有效灵敏度优先，手动修改只作用于当前文件。");
        ImGui::TextUnformatted("DAT 备用灵敏度");
        optional_sensitivity_input("dat_sensitivity", draft.dat.fallback_sensitivity);
        ImGui::TextUnformatted("TDMS 备用灵敏度");
        optional_sensitivity_input("tdms_sensitivity", draft.tdms.fallback_sensitivity);
        ImGui::TextUnformatted("Modified mSEED 备用灵敏度");
        optional_sensitivity_input("mseed_sensitivity", draft.modified_mseed.fallback_sensitivity);
    }
    if (ImGui::CollapsingHeader("导出默认设置", ImGuiTreeNodeFlags_DefaultOpen)) {
        int format_index = draft.export_defaults.format == ExportFormat::Csv ? 0 : 1;
        if (ImGui::Combo("默认输出格式", &format_index, "CSV\0TXT\0"))
            draft.export_defaults.format = format_index == 0 ? ExportFormat::Csv : ExportFormat::Txt;
        ImGui::Checkbox("TXT 默认输出表头", &draft.export_defaults.include_header);
        int delimiter = draft.export_defaults.txt_delimiter == ' ' ? 1 : 0;
        if (ImGui::Combo("TXT 默认分隔符", &delimiter, "制表符 (Tab)\0单空格\0"))
            draft.export_defaults.txt_delimiter = delimiter == 1 ? ' ' : '\t';
        ImGui::Checkbox("默认启用时间列", &draft.export_defaults.time_column);
        unit_combo("默认加速度单位", draft.export_defaults.unit);
        order_combo("默认通道顺序", draft.export_defaults.order);
        ImGui::SliderInt("默认数值精度（有效数字）", &draft.export_defaults.precision, 1, 17);
        ImGui::Checkbox("批量转换默认覆盖已有输出文件", &draft.batch_overwrite);
    }
    if (!app.settings_warnings.empty() && ImGui::CollapsingHeader("配置加载提示")) {
        for (const auto &warning : app.settings_warnings) {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", warning.c_str());
        }
    }

    std::string validation_error;
    const bool valid = validate_draft(draft, validation_error);
    if (!valid) ImGui::TextColored(ImVec4(0.85f, 0.25f, 0.2f, 1.0f), "%s", validation_error.c_str());

    ImGui::Spacing();
    ImGui::BeginDisabled(!valid);
    const bool save_clicked = ImGui::Button("保存默认值", ImVec2(130.0f, 0.0f));
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool close_clicked = ImGui::Button("取消", ImVec2(100.0f, 0.0f));
    ImGui::SameLine();
    ImGui::TextDisabled("当前文件参数不会自动成为全局默认值。");

    if (save_clicked) {
        AppSettings candidate = draft;
        // 这些字段不由本对话框编辑，始终采用当前运行中的最新值。
        candidate.window_width = app.settings.window_width;
        candidate.window_height = app.settings.window_height;
        candidate.last_input_dir = app.settings.last_input_dir;
        candidate.last_output_dir = app.settings.last_output_dir;
        const bool theme_changed = candidate.dark_theme != app.settings.dark_theme;
        const bool font_changed = std::abs(candidate.font_scale - app.settings.font_scale) > 1e-4f;
        std::string error;
        if (!save_settings(settings_file_path(), candidate, error)) {
            app.open_error("保存设置失败", error);
        } else {
            app.settings = candidate;
            if (theme_changed) app.style_dirty = true;
            if (font_changed) app.fonts_dirty = true;
            app.status_message = "已保存默认设置";
            app.settings_dialog_open = false;
            ImGui::CloseCurrentPopup();
        }
    }
    if (close_clicked) {
        app.settings_dialog_open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace mdc::ui
