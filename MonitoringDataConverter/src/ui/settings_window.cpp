#include "ui.hpp"

#include "ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace mdc::ui {
namespace {
bool parse_fallback(const std::string &text, std::optional<double> &value, const char *label,
                    std::string &error) {
    double number = 0.0;
    if (!helpers::parse_positive_number(text, number)) {
        error = std::string(label) + " 已启用备用灵敏度，但未填写有限正数（count/(m/s²)）";
        return false;
    }
    value = number;
    return true;
}

bool prepare_candidate_settings(const App &app, AppSettings &candidate, std::string &error) {
    error.clear();
    candidate = app.settings_draft;
    auto parse_one = [&](const FormatDefaults &draft, const std::string &text, FormatDefaults &out,
                         const char *label) {
        out = draft;
        if (!out.fallback_enabled) {
            out.fallback_sensitivity.reset();
            return true;
        }
        return parse_fallback(text, out.fallback_sensitivity, label, error);
    };
    bool ok = true;
    ok = parse_one(app.settings_draft.dat, app.settings_dat_sensitivity_text, candidate.dat, "DAT") && ok;
    ok = parse_one(app.settings_draft.tdms, app.settings_tdms_sensitivity_text, candidate.tdms, "TDMS") && ok;
    ok = parse_one(app.settings_draft.modified_mseed, app.settings_mseed_sensitivity_text,
                   candidate.modified_mseed, "Modified mSEED") &&
         ok;
    if (!ok) return false;
    if (!std::isfinite(candidate.font_scale) || candidate.font_scale < 0.75f ||
        candidate.font_scale > 2.0f) {
        error = "字体缩放必须在 0.75 到 2.0 之间";
        return false;
    }
    if (candidate.export_defaults.precision < 1 || candidate.export_defaults.precision > 17) {
        error = "数值精度必须在 1 到 17 位有效数字之间";
        return false;
    }
    if (!valid_direction_order(candidate.export_defaults.order)) {
        error = "默认通道顺序无效";
        return false;
    }
    return true;
}

void sensitivity_default_ui(const char *id, FormatDefaults &defaults, std::string &text,
                            const char *label) {
    ImGui::PushID(id);
    if (ImGui::Checkbox("启用", &defaults.fallback_enabled)) {
        // 启用与实际值分开管理，不自动填入 1.0 或其他默认标定值。
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(200.0f);
    ImGui::BeginDisabled(!defaults.fallback_enabled);
    ImGui::InputTextWithHint("##fallback_value", "请输入有限正数", &text);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("count/(m/s²)");
    if (defaults.fallback_enabled) {
        if (helpers::trim_text(text).empty()) {
            ImGui::TextColored(ImVec4(0.8f, 0.45f, 0.1f, 1.0f),
                               "%s 已启用但尚未填写有效值；保存前请填写有限正数。", label);
        } else {
            double value = 0.0;
            if (!helpers::parse_positive_number(text, value)) {
                ImGui::TextColored(ImVec4(0.85f, 0.25f, 0.2f, 1.0f),
                                   "%s 备用灵敏度必须为有限正数。", label);
            }
        }
    }
    ImGui::PopID();
}
} // namespace

void draw_settings_window(App &app) {
    if (!app.settings_dialog_open) return;
    static const char *kPopup = "设置##mdc";
    if (!ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 desired(std::min(display.x * 0.9f, std::clamp(display.x * 0.48f, 680.0f, 820.0f)),
                         std::min(display.y * 0.9f, std::clamp(display.y * 0.82f, 600.0f, 820.0f)));
    ImGui::SetNextWindowSize(desired, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(600.0f, 460.0f),
                                        ImVec2(display.x * 0.94f, display.y * 0.92f));
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        app.settings_dialog_open = false;
        return;
    }
    auto &draft = app.settings_draft;

    AppSettings candidate;
    std::string validation_error;
    const bool valid = prepare_candidate_settings(app, candidate, validation_error);
    const float footer_height = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    ImGui::BeginChild("##settings_body", ImVec2(0.0f, -footer_height), false);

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
        ImGui::TextDisabled("仅用于文件未提供有效灵敏度的原始计数加速度通道；文件内有效灵敏度优先。"
                            "“启用”与有效值分别管理，不会自动填入 1.0。");
        ImGui::TextUnformatted("DAT 备用灵敏度");
        sensitivity_default_ui("dat_sensitivity", draft.dat, app.settings_dat_sensitivity_text, "DAT");
        ImGui::TextUnformatted("TDMS 备用灵敏度");
        sensitivity_default_ui("tdms_sensitivity", draft.tdms, app.settings_tdms_sensitivity_text, "TDMS");
        ImGui::TextUnformatted("Modified mSEED 备用灵敏度");
        sensitivity_default_ui("mseed_sensitivity", draft.modified_mseed,
                               app.settings_mseed_sensitivity_text, "Modified mSEED");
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
        ImGui::TextDisabled("时间列使用相对时间（秒），小数位数按采样间隔自动适配，不受数值精度设置影响。");
        ImGui::TextDisabled("异常值处理是每次导出/批量任务的选择，默认“拒绝导出”，不会保存为全局默认或沿用上一次许可。");
    }
    if (!app.settings_warnings.empty() && ImGui::CollapsingHeader("配置加载提示")) {
        for (const auto &warning : app.settings_warnings) {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", warning.c_str());
        }
    }
    if (!valid) {
        ImGui::TextColored(ImVec4(0.85f, 0.25f, 0.2f, 1.0f), "%s", validation_error.c_str());
    }
    ImGui::EndChild();

    ImGui::Separator();
    ImGui::BeginDisabled(!valid);
    const bool save_clicked = ImGui::Button("保存默认值", ImVec2(130.0f, 0.0f));
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool close_clicked = ImGui::Button("取消", ImVec2(100.0f, 0.0f));
    ImGui::SameLine();
    ImGui::TextDisabled("当前文件参数不会自动成为全局默认值。");

    if (save_clicked && valid) {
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
            app.settings_draft = candidate;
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
