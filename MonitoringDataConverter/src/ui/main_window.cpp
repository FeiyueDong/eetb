#include "ui.hpp"

#include "ui_helpers.hpp"
#include "../core/time_format.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <implot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace mdc::ui {
namespace {
constexpr std::array<std::array<Direction, 3>, 6> kOrders = {{
    {Direction::EW, Direction::NS, Direction::UD},
    {Direction::EW, Direction::UD, Direction::NS},
    {Direction::NS, Direction::EW, Direction::UD},
    {Direction::NS, Direction::UD, Direction::EW},
    {Direction::UD, Direction::EW, Direction::NS},
    {Direction::UD, Direction::NS, Direction::EW},
}};

void invalidate_plot_caches(App &app) {
    for (auto &cache : app.plot.cache) cache = PlotCache{};
    app.plot.reset_y = true;
}

void draw_truncated_text(const std::string &text, const std::string &tooltip) {
    const float width = std::max(40.0f, ImGui::GetContentRegionAvail().x);
    ImGui::BeginChild("##truncated_text", ImVec2(width, ImGui::GetTextLineHeight()), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                          ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground);
    ImGui::TextUnformatted(text.c_str());
    if (ImGui::IsItemHovered() || ImGui::IsWindowHovered()) ImGui::SetTooltip("%s", tooltip.c_str());
    ImGui::EndChild();
}

void initialize_settings_draft(App &app) {
    app.settings_draft = app.settings;
    const auto text_of = [](const FormatDefaults &defaults) {
        return defaults.fallback_sensitivity ? helpers::format_exact_number(*defaults.fallback_sensitivity)
                                             : std::string{};
    };
    app.settings_dat_sensitivity_text = text_of(app.settings.dat);
    app.settings_tdms_sensitivity_text = text_of(app.settings.tdms);
    app.settings_mseed_sensitivity_text = text_of(app.settings.modified_mseed);
}

void draw_summary(App &app) {
    if (!app.data) {
        ImGui::TextUnformatted("尚未打开文件。支持 DAT、TDMS、Modified mSEED；将文件拖放到窗口也可以打开。");
        ImGui::TextDisabled("提示：文件格式按内容识别，不只看扩展名。");
        return;
    }
    const auto &data = *app.data;
    const auto summary = helpers::summarize_file(data, app.export_settings.unit);
    const auto issues = current_data_issues(data);

    const std::string filename = path_to_utf8(data.source.filename());
    const std::string full_path = path_to_utf8(data.source);
    draw_truncated_text(filename, full_path);

    struct Item {
        const char *label;
        std::string value;
    };
    const std::vector<Item> items = {
        {"格式", std::string(format_name(data.format))},
        {"采样率", summary.rate},
        {"通道", std::to_string(summary.selected_channels) + " / " +
                     std::to_string(summary.total_channels)},
        {"记录时长", summary.record_duration},
        {"样本数", summary.sample_count},
        {"单位", summary.unit},
        {"起始时间", summary.start_time},
    };
    const float available_width = ImGui::GetContentRegionAvail().x;
    const int columns = available_width >= 1080.0f ? 4 : (available_width >= 760.0f ? 3 : 2);
    if (ImGui::BeginTable("##summary_compact", columns,
                          ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerV |
                              ImGuiTableFlags_RowBg)) {
        for (int i = 0; i < columns; ++i) ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthStretch);
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (static_cast<int>(i % static_cast<std::size_t>(columns)) == 0) ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string cell = std::string(items[i].label) + ": " + items[i].value;
            ImGui::TextWrapped("%s", cell.c_str());
        }
        ImGui::EndTable();
    }

    ImGui::BeginDisabled(app.busy());
    if (ImGui::Button("详细信息")) app.file_details_open = true;
    ImGui::SameLine();
    if (ImGui::Button("当前文件参数")) open_current_params_dialog(app);
    ImGui::EndDisabled();

    std::string status = issues.empty() ? "数据就绪" : ("待处理 " + std::to_string(issues.size()) + " 项");
    const float status_width = ImGui::CalcTextSize(status.c_str()).x;
    const float target_x = ImGui::GetWindowContentRegionMax().x - status_width;
    const float button_end_x = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
    if (target_x > button_end_x + 12.0f) ImGui::SameLine(target_x);
    else ImGui::SameLine();
    ImGui::TextColored(issues.empty() ? ImVec4(0.2f, 0.55f, 0.3f, 1.0f)
                                      : ImVec4(0.8f, 0.45f, 0.1f, 1.0f),
                       "%s", status.c_str());
    if (!issues.empty() && ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        for (const auto &issue : issues) {
            ImGui::Bullet();
            ImGui::TextUnformatted(issue.c_str());
        }
        ImGui::EndTooltip();
    }
}

void draw_export_preview(App &app, const ExportPlan &plan) {
    std::string columns;
    for (std::size_t i = 0; i < plan.columns.size(); ++i) {
        if (i) columns += ", ";
        columns += direction_name(plan.columns[i].direction);
    }
    if (plan.time_column) {
        if (!columns.empty()) columns += ", ";
        columns += "Time";
    }
    if (columns.empty()) columns = "（无）";
    ImGui::TextWrapped("导出列：%s", columns.c_str());
    ImGui::TextWrapped("输出单位：%s；数值精度：%d 位有效数字（默认 max_digits10）",
                       std::string(output_unit_name(app.export_settings.unit)).c_str(),
                       app.export_settings.precision);
    if (app.export_settings.time_column) {
        const bool has_columns = !plan.columns.empty();
        const ChannelData *first = has_columns ? plan.columns.front().channel : nullptr;
        if (first && first->sample_rate && *first->sample_rate > 0.0 &&
            !first->raw_samples.empty()) {
            if (const auto time_format =
                    choose_time_format(*first->sample_rate, first->raw_samples.size())) {
                ImGui::TextDisabled("时间列（最后一列）使用相对时间 t = i / fs，秒；"
                                    "按采样间隔自动采用 %d 位定点小数。",
                                    time_format->decimals);
            } else {
                ImGui::TextDisabled("时间列（最后一列）使用相对时间 t = i / fs，秒；"
                                    "当前采样间隔无法可靠格式化。");
            }
        } else {
            ImGui::TextDisabled("时间列（如果没有有效通道或采样率，将不能生成）。");
        }
    } else {
        ImGui::TextDisabled("时间列默认关闭（启用时位于最后一列，小数位数自动适配采样间隔）。");
    }
    if (plan.invalid_sample_count > 0) {
        std::string affected;
        for (std::size_t i = 0; i < plan.invalid_channel_names.size(); ++i) {
            if (i) affected += "、";
            affected += plan.invalid_channel_names[i];
        }
        const std::string summary =
            "所选通道当前输出包含 " + std::to_string(plan.invalid_sample_count) +
            " 个异常样本，涉及 " + std::to_string(plan.invalid_channel_names.size()) +
            " 个通道（" + affected + "）。";
        switch (app.export_settings.invalid_policy) {
            case InvalidSamplePolicy::Reject:
                ImGui::TextColored(ImVec4(0.8f, 0.45f, 0.1f, 1.0f),
                                   "%s当前处理方式为“拒绝导出”，需选择“使用 NaN”或“使用 0”后方可导出。",
                                   summary.c_str());
                break;
            case InvalidSamplePolicy::WriteNaN:
                ImGui::TextWrapped("%s将把上述 %zu 个无效数值在文本中写为 NaN；原始数据、物理量和时间轴不变。",
                                   summary.c_str(), plan.invalid_sample_count);
                break;
            case InvalidSamplePolicy::WriteZero:
                ImGui::TextWrapped("%s将把上述 %zu 个无效数值在文本中写为 0；这些 0 不代表真实测量值，原始数据不变。",
                                   summary.c_str(), plan.invalid_sample_count);
                break;
        }
    }
    if (!plan.ok) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.85f, 0.25f, 0.2f, 1.0f), "当前不满足导出条件：");
        for (const auto &error : plan.errors) {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", error.c_str());
        }
    } else {
        ImGui::TextColored(ImVec4(0.2f, 0.55f, 0.3f, 1.0f), "数据满足导出条件。");
    }
}
} // namespace

bool unit_combo(const char *label, OutputUnit &unit) {
    const char *items[] = {"m/s²", "cm/s²", "g"};
    int current = 0;
    switch (unit) {
        case OutputUnit::Mps2: current = 0; break;
        case OutputUnit::Cmps2: current = 1; break;
        case OutputUnit::G: current = 2; break;
    }
    bool changed = false;
    if (ImGui::Combo(label, &current, items, 3)) {
        const OutputUnit next = current == 0 ? OutputUnit::Mps2
                                            : current == 1 ? OutputUnit::Cmps2
                                                           : OutputUnit::G;
        changed = next != unit;
        unit = next;
    }
    return changed;
}

bool order_combo(const char *label, std::array<Direction, 3> &order) {
    int current = -1;
    for (std::size_t i = 0; i < kOrders.size(); ++i)
        if (kOrders[i] == order) current = static_cast<int>(i);
    bool changed = false;
    if (ImGui::BeginCombo(label, current >= 0 ? direction_order_name(order).c_str() : "无效顺序")) {
        for (std::size_t i = 0; i < kOrders.size(); ++i) {
            const bool selected = static_cast<int>(i) == current;
            const auto text = direction_order_name(kOrders[i]);
            if (ImGui::Selectable(text.c_str(), selected)) {
                order = kOrders[i];
                changed = true;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}

bool invalid_policy_combo(const char *label, InvalidSamplePolicy &policy) {
    const char *items[] = {"拒绝导出（默认）", "使用 NaN", "使用 0"};
    int current = 0;
    switch (policy) {
        case InvalidSamplePolicy::Reject: current = 0; break;
        case InvalidSamplePolicy::WriteNaN: current = 1; break;
        case InvalidSamplePolicy::WriteZero: current = 2; break;
    }
    bool changed = false;
    if (ImGui::Combo(label, &current, items, 3)) {
        const InvalidSamplePolicy next = current == 0 ? InvalidSamplePolicy::Reject
                                                      : current == 1 ? InvalidSamplePolicy::WriteNaN
                                                                     : InvalidSamplePolicy::WriteZero;
        changed = next != policy;
        policy = next;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("仅作用于通道数值单元格：不会修改原始数据、样本数量、索引或时间轴，也不是数据修复。\n"
                          "拒绝导出（默认）：存在非有限值时拒绝生成正式文件。\n"
                          "使用 NaN：所有 NaN/+Inf/-Inf 写为文本 NaN。\n"
                          "使用 0：所有 NaN/+Inf/-Inf 写为文本 0，可能被误认为真实零响应。");
    }
    return changed;
}

bool format_combo(const char *label, FileFormat &format) {
    const char *items[] = {"自动识别", "DAT", "TDMS", "Modified mSEED"};
    int current = 0;
    switch (format) {
        case FileFormat::Auto: current = 0; break;
        case FileFormat::Dat: current = 1; break;
        case FileFormat::Tdms: current = 2; break;
        case FileFormat::ModifiedMseed: current = 3; break;
    }
    bool changed = false;
    if (ImGui::Combo(label, &current, items, 4)) {
        const FileFormat next = current == 0 ? FileFormat::Auto
                                            : current == 1 ? FileFormat::Dat
                                                          : current == 2 ? FileFormat::Tdms
                                                                         : FileFormat::ModifiedMseed;
        changed = next != format;
        format = next;
    }
    return changed;
}

void apply_theme(App &app) {
    if (app.settings.dark_theme) {
        ImGui::StyleColorsDark();
        ImPlot::StyleColorsDark();
    } else {
        ImGui::StyleColorsLight();
        ImPlot::StyleColorsLight();
    }
    ImGuiStyle &style = ImGui::GetStyle();
    style.WindowRounding = 4.0f;
    style.FrameRounding = 3.0f;
    style.GrabRounding = 3.0f;
    style.ScrollbarRounding = 4.0f;
    style.WindowPadding = ImVec2(8.0f, 8.0f);
    style.FramePadding = ImVec2(8.0f, 4.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);
    if (!app.settings.dark_theme) {
        style.Colors[ImGuiCol_WindowBg] = ImVec4(0.97f, 0.98f, 0.99f, 1.0f);
        style.Colors[ImGuiCol_FrameBg] = ImVec4(0.92f, 0.94f, 0.96f, 1.0f);
        style.Colors[ImGuiCol_Header] = ImVec4(0.83f, 0.89f, 0.97f, 1.0f);
        style.Colors[ImGuiCol_Button] = ImVec4(0.86f, 0.90f, 0.95f, 1.0f);
        style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.78f, 0.86f, 0.96f, 1.0f);
        style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.68f, 0.80f, 0.94f, 1.0f);
    }
    ImPlotStyle &ps = ImPlot::GetStyle();
    ps.PlotBorderSize = 1.2f;
    ps.LineWeight = 1.0f;
    ps.Marker = ImPlotMarker_None;
    ps.PlotDefaultSize = ImVec2(400.0f, 180.0f);
    if (app.settings.dark_theme) {
        ps.Colors[ImPlotCol_PlotBg] = ImVec4(0.12f, 0.13f, 0.15f, 1.0f);
        ps.Colors[ImPlotCol_FrameBg] = ImVec4(0.12f, 0.13f, 0.15f, 1.0f);
        ps.Colors[ImPlotCol_PlotBorder] = ImVec4(0.45f, 0.47f, 0.52f, 1.0f);
        ps.Colors[ImPlotCol_AxisGrid] = ImVec4(0.30f, 0.32f, 0.36f, 0.55f);
    } else {
        ps.Colors[ImPlotCol_PlotBg] = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        ps.Colors[ImPlotCol_FrameBg] = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        ps.Colors[ImPlotCol_PlotBorder] = ImVec4(0.55f, 0.58f, 0.63f, 1.0f);
        ps.Colors[ImPlotCol_AxisGrid] = ImVec4(0.86f, 0.88f, 0.91f, 1.0f);
    }
    ps.Colors[ImPlotCol_AxisText] = app.settings.dark_theme ? ImVec4(0.82f, 0.84f, 0.88f, 1.0f)
                                                            : ImVec4(0.18f, 0.20f, 0.24f, 1.0f);
    ps.Colors[ImPlotCol_InlayText] = ps.Colors[ImPlotCol_AxisText];
    ps.Colors[ImPlotCol_TitleText] = ps.Colors[ImPlotCol_AxisText];
}

void ensure_batch_config(App &app) {
    if (app.batch_config_initialized) return;
    app.batch_config = BatchConfig{};
    app.batch_config.input_format = FileFormat::Auto;
    app.batch_config.export_settings = app.settings.export_defaults;
    app.batch_config.output_directory = app.settings.last_output_dir;
    app.batch_config.overwrite = app.settings.batch_overwrite;
    app.batch_config_initialized = true;
}

void open_export_dialog(App &app) {
    if (!app.data) return;
    app.export_settings.overwrite = false;
    // 异常值替换许可是任务级配置：每次新导出任务默认拒绝，不沿用上一次的选择。
    app.export_settings.invalid_policy = InvalidSamplePolicy::Reject;
    std::filesystem::path directory = app.data->source.parent_path();
    if (!app.settings.last_output_dir.empty()) {
        const auto last = path_from_utf8(app.settings.last_output_dir);
        std::error_code ec;
        if (std::filesystem::is_directory(last, ec)) directory = last;
    }
    const std::string filename = path_to_utf8(app.data->source.stem()) +
                                 export_extension(app.export_settings.format);
    app.export_target = path_to_utf8(directory / path_from_utf8(filename));
    app.pending_overwrite_target.clear();
    app.overwrite_confirm_requested = false;
    app.export_dialog_open = true;
}

void draw_export_dialog(App &app) {
    if (!app.export_dialog_open) return;
    static const char *kPopup = "导出数据##mdc";
    if (!ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 desired(std::min(display.x * 0.92f, std::clamp(display.x * 0.55f, 640.0f, 820.0f)),
                         std::min(display.y * 0.90f, std::clamp(display.y * 0.78f, 520.0f, 760.0f)));
    ImGui::SetNextWindowSize(desired, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(580.0f, 420.0f),
                                        ImVec2(display.x * 0.94f, display.y * 0.92f));
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        app.export_dialog_open = false;
        return;
    }
    if (!app.data) {
        ImGui::TextUnformatted("当前没有已打开的文件。");
        if (ImGui::Button("关闭", ImVec2(120.0f, 0.0f))) {
            app.export_dialog_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }
    auto &settings = app.export_settings;
    const bool busy = app.busy();
    const float footer_height = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    ExportPlan plan;
    ImGui::BeginChild("##export_body", ImVec2(0.0f, -footer_height), false);
    ImGui::BeginDisabled(busy);

    int format_index = settings.format == ExportFormat::Csv ? 0 : 1;
    if (ImGui::Combo("输出格式##export_format", &format_index, "CSV\0TXT\0")) {
        const auto old_format = settings.format;
        settings.format = format_index == 0 ? ExportFormat::Csv : ExportFormat::Txt;
        if (old_format != settings.format) {
            const auto old_ext = export_extension(old_format);
            const auto new_ext = export_extension(settings.format);
            if (app.export_target.size() >= old_ext.size() &&
                app.export_target.ends_with(old_ext)) {
                app.export_target.replace(app.export_target.size() - old_ext.size(), old_ext.size(),
                                          new_ext);
            }
        }
    }

    if (settings.format == ExportFormat::Csv) {
        bool fixed_header = true;
        ImGui::BeginDisabled();
        ImGui::Checkbox("表头（CSV 固定一行）", &fixed_header);
        ImGui::EndDisabled();
    } else {
        ImGui::Checkbox("表头（TXT 可选）", &settings.include_header);
    }

    if (settings.format == ExportFormat::Txt) {
        int delimiter = settings.txt_delimiter == ' ' ? 1 : 0;
        if (ImGui::Combo("TXT 分隔符", &delimiter, "制表符 (Tab)\0单空格\0")) {
            settings.txt_delimiter = delimiter == 1 ? ' ' : '\t';
        }
    } else {
        int fixed_delimiter = 0;
        ImGui::BeginDisabled();
        ImGui::Combo("分隔符", &fixed_delimiter, "英文逗号（固定）\0");
        ImGui::EndDisabled();
    }

    ImGui::Checkbox("时间列（相对时间，位于最后一列）", &settings.time_column);
    if (unit_combo("加速度单位", settings.unit)) app.recompute_current();
    if (order_combo("通道顺序", settings.order)) invalidate_plot_caches(app);
    ImGui::SliderInt("数值精度（有效数字）", &settings.precision, 1, 17);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("默认 17 位，足以往返保留 double；仅作用于通道数值，不影响时间列小数位数。");
    }
    invalid_policy_combo("异常值处理", settings.invalid_policy);
    ImGui::TextDisabled("仅影响导出文本中的通道数值单元格；不会删除样本、修改时间轴或修复原始数据。");

    ImGui::Spacing();
    ImGui::TextUnformatted("保存路径");
    ImGui::SetNextItemWidth(std::max(120.0f, ImGui::GetContentRegionAvail().x - 112.0f));
    ImGui::InputText("##export_target", &app.export_target);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", app.export_target.c_str());
    ImGui::SameLine();
    if (ImGui::Button("选择路径...")) {
        std::string default_dir = app.settings.last_output_dir;
        const auto current = path_from_utf8(app.export_target);
        if (!current.parent_path().empty()) default_dir = path_to_utf8(current.parent_path());
        if (const auto chosen = dialog_save_file(app, default_dir, path_to_utf8(current.filename()),
                                                 export_extension(settings.format))) {
            app.export_target = path_to_utf8(*chosen);
        }
    }

    plan = plan_export(*app.data, settings);
    ImGui::Spacing();
    draw_export_preview(app, plan);
    ImGui::EndDisabled();
    ImGui::EndChild();

    ImGui::Separator();
    const bool can_export = plan.ok && !app.export_target.empty() && !busy;
    ImGui::BeginDisabled(!can_export);
    const bool export_clicked = ImGui::Button("导出", ImVec2(100.0f, 0.0f));
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool close_clicked = ImGui::Button("关闭", ImVec2(100.0f, 0.0f));

    bool close_parent = false;
    if (export_clicked) {
        const auto target = path_from_utf8(app.export_target);
        std::error_code ec;
        if (std::filesystem::exists(target, ec) && !settings.overwrite) {
            app.pending_overwrite_target = app.export_target;
            app.overwrite_confirm_requested = true;
        } else {
            app.start_export(target);
            if (app.task_kind == TaskKind::Exporting) {
                app.export_dialog_open = false;
                close_parent = true;
            }
        }
    }
    if (close_clicked) {
        app.export_dialog_open = false;
        close_parent = true;
    }

    if (app.overwrite_confirm_requested) {
        ImGui::OpenPopup("覆盖已有文件##mdc");
        app.overwrite_confirm_requested = false;
    }
    ImGui::SetNextWindowSize(ImVec2(std::min(display.x * 0.8f, 500.0f),
                                    std::min(display.y * 0.45f, 210.0f)),
                             ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(380.0f, 150.0f),
                                        ImVec2(display.x * 0.92f, display.y * 0.7f));
    if (ImGui::BeginPopupModal("覆盖已有文件##mdc", nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::TextWrapped("目标文件已存在：\n%s\n是否覆盖？", app.pending_overwrite_target.c_str());
        ImGui::Spacing();
        ImGui::Separator();
        if (ImGui::Button("覆盖", ImVec2(100.0f, 0.0f))) {
            const auto target = app.pending_overwrite_target;
            app.pending_overwrite_target.clear();
            app.export_settings.overwrite = true;
            app.start_export(path_from_utf8(target));
            ImGui::CloseCurrentPopup();
            if (app.task_kind == TaskKind::Exporting) {
                app.export_dialog_open = false;
                close_parent = true;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("取消", ImVec2(100.0f, 0.0f))) {
            app.pending_overwrite_target.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (close_parent) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void draw_main_window(App &app) {
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
    const ImGuiWindowFlags main_flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoSavedSettings;
    ImGui::Begin("MonitoringDataConverter##main", nullptr, main_flags);

    const bool busy = app.busy();
    ImGui::BeginDisabled(busy);
    if (ImGui::Button("打开文件")) {
        if (const auto path = dialog_open_file(app)) app.start_read(*path);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!app.data);
    if (ImGui::Button("导出数据")) open_export_dialog(app);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("批量转换")) {
        ensure_batch_config(app);
        // 每个批量任务默认重新选择“拒绝导出”，避免自动沿用上一次的替换许可。
        app.batch_config.export_settings.invalid_policy = InvalidSamplePolicy::Reject;
        app.batch_dialog_open = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("设置")) {
        initialize_settings_draft(app);
        app.settings_dialog_open = true;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!app.data);
    if (ImGui::Button("重置视图")) app.reset_plot_view();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextUnformatted("读取格式");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(150.0f);
    format_combo("##read_format", app.read_format);
    ImGui::SameLine();
    if (busy) ImGui::TextDisabled("任务进行中...");
    ImGui::EndDisabled(); // busy toolbar

    ImGui::Separator();
    draw_summary(app);
    ImGui::Separator();

    const float status_height = ImGui::GetFrameHeightWithSpacing() + 8.0f;
    float plots_height = ImGui::GetContentRegionAvail().y - status_height;
    if (plots_height < 140.0f) plots_height = 140.0f;
    ImGui::BeginChild("##plot_panel", ImVec2(0.0f, plots_height), false,
                      ImGuiWindowFlags_NoScrollbar);
    {
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        const float section_height =
            std::max(70.0f, (ImGui::GetContentRegionAvail().y - 2.0f * spacing) / 3.0f);
        for (std::size_t i = 0; i < app.export_settings.order.size(); ++i) {
            const Direction direction = app.export_settings.order[i];
            draw_waveform_plot(app, direction, section_height, i == 2);
        }
        if (app.plot.need_reset) app.plot.need_reset = false;
        if (app.plot.reset_y) app.plot.reset_y = false;
    }
    ImGui::EndChild();

    ImGui::Separator();
    if (app.batch_running() && app.batch_state) {
        const auto state = app.batch_state;
        std::string current;
        {
            std::lock_guard lock(state->mutex);
            current = state->current_file;
        }
        const auto processed = state->processed.load();
        const auto total = state->items.size();
        ImGui::Text("批量转换：%zu / %zu，成功 %zu，失败 %zu，跳过 %zu", processed, total,
                    state->succeeded.load(), state->failed.load(), state->skipped.load());
        ImGui::SameLine();
        if (ImGui::Button("停止")) app.request_stop();
        if (app.batch_state->stop_requested.load()) {
            ImGui::SameLine();
            ImGui::TextDisabled("等待当前文件安全结束...");
        } else if (!current.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("当前：%s", current.c_str());
        }
        ImGui::ProgressBar(total ? static_cast<float>(processed) / static_cast<float>(total) : 0.0f,
                           ImVec2(-1.0f, 4.0f), "");
    } else {
        ImGui::TextWrapped("%s", app.status_message.c_str());
    }

    ImGui::End();
    ImGui::PopStyleVar(3);
}

void draw_ui(App &app) {
    draw_main_window(app);
    draw_export_dialog(app);
    draw_batch_window(app);
    draw_settings_window(app);
    draw_file_details_window(app);
    draw_current_params_window(app);
    draw_dialogs(app);
}

} // namespace mdc::ui
