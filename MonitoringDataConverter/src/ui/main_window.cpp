#include "ui.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <implot.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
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

std::string format_rate(const std::optional<double> &rate) {
    if (!rate) return "未提供";
    return format_number(*rate, 9) + " Hz";
}

void invalidate_plot_caches(App &app) {
    for (auto &cache : app.plot.cache) cache = PlotCache{};
    app.plot.reset_y = true;
}

void draw_file_info(App &app) {
    if (!app.data) {
        ImGui::TextUnformatted("尚未打开文件。支持 DAT、TDMS、Modified mSEED；将文件拖放到窗口也可以打开。");
        ImGui::TextDisabled("提示：文件格式按内容识别，不只看扩展名。");
        if (!app.settings_warnings.empty()) {
            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.75f, 0.45f, 0.1f, 1.0f), "配置提示：");
            for (const auto &warning : app.settings_warnings) {
                ImGui::Bullet();
                ImGui::TextWrapped("%s", warning.c_str());
            }
        }
        return;
    }

    const auto &data = *app.data;
    std::vector<const ChannelData *> selected;
    for (const auto &channel : data.channels)
        if (channel.selected) selected.push_back(&channel);

    std::string rate_text = "未选择通道";
    std::string start_text = "未选择通道";
    std::string count_text = "未选择通道";
    std::string duration_text = "未选择通道";
    std::string unit_text = "未选择通道";
    if (!selected.empty()) {
        double first_rate = -1.0;
        bool rate_same = true;
        bool rate_missing = false;
        std::optional<TimePoint> first_start;
        bool start_same = true;
        std::size_t first_count = selected.front()->raw_samples.size();
        bool count_same = true;
        bool converted = selected.front()->converted;
        bool converted_same = true;
        for (const auto *channel : selected) {
            if (!channel->sample_rate || *channel->sample_rate <= 0.0) {
                rate_missing = true;
                rate_same = false;
            } else if (first_rate < 0.0) {
                first_rate = *channel->sample_rate;
                first_start = channel->start_time;
            } else if (std::abs(*channel->sample_rate - first_rate) >
                       1e-9 * std::max({1.0, std::abs(*channel->sample_rate), std::abs(first_rate)})) {
                rate_same = false;
            }
            if (channel->start_time != first_start) {
                if (channel->start_time.has_value() != first_start.has_value()) start_same = false;
                else if (channel->start_time && first_start && *channel->start_time != *first_start)
                    start_same = false;
            }
            if (channel->raw_samples.size() != first_count) count_same = false;
            if (channel->converted != converted) converted_same = false;
        }
        if (rate_missing && first_rate < 0.0) rate_text = "未提供";
        else if (!rate_same) rate_text = "不一致（详见通道信息）";
        else rate_text = format_rate(first_rate);
        if (start_same) start_text = first_start ? format_time(*first_start) : "未知";
        else start_text = "未提供或不一致（详见通道信息）";
        count_text = count_same ? std::to_string(first_count) : "不一致（详见通道信息）";
        if (rate_same && !rate_missing && count_same && first_rate > 0.0) {
            duration_text = format_seconds(static_cast<double>(first_count > 0 ? first_count - 1 : 0) /
                                           first_rate) +
                            " s（首末样本跨度）";
        } else {
            duration_text = "未提供或不一致";
        }
        if (!converted_same) unit_text = "部分通道未换算";
        else if (converted) unit_text = std::string(output_unit_symbol(app.export_settings.unit));
        else unit_text = "计数（未换算）";
    }

    if (ImGui::BeginTable("##summary", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("项目", ImGuiTableColumnFlags_WidthFixed, 90.0f);
        ImGui::TableSetupColumn("值", ImGuiTableColumnFlags_WidthStretch);
        const auto row = [](const char *name, const std::string &value) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(name);
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", value.c_str());
        };
        row("文件", path_to_utf8(data.source.filename()));
        row("格式", std::string(format_name(data.format)) + " / " + data.format_detail);
        row("通道数", std::to_string(data.channels.size()) + "（已选中 " +
                         std::to_string(selected.size()) + "）");
        row("采样率", rate_text);
        row("起始时间", start_text);
        row("样本数", count_text);
        row("时长", duration_text);
        row("单位", unit_text);
        ImGui::EndTable();
    }

    if (ImGui::CollapsingHeader("通道信息", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::BeginTable("##channels", 8,
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY,
                              ImVec2(0, 132.0f))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("原始通道");
            ImGui::TableSetupColumn("方向");
            ImGui::TableSetupColumn("采样率");
            ImGui::TableSetupColumn("起始时间");
            ImGui::TableSetupColumn("样本数");
            ImGui::TableSetupColumn("灵敏度 (count/(m/s²))");
            ImGui::TableSetupColumn("来源");
            ImGui::TableSetupColumn("状态");
            ImGui::TableHeadersRow();
            for (const auto &channel : data.channels) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(channel.source_name.c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(channel.direction == Direction::Unknown
                                           ? "未指定"
                                           : std::string(direction_name(channel.direction)).c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(format_rate(channel.sample_rate).c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(channel.start_time ? format_time(*channel.start_time).c_str()
                                                          : "未知");
                ImGui::TableNextColumn();
                ImGui::Text("%zu", channel.raw_samples.size());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(channel.sensitivity
                                            ? format_number(*channel.sensitivity, 12).c_str()
                                            : "缺失");
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(channel.sensitivity_origin.empty()
                                            ? "-"
                                            : channel.sensitivity_origin.c_str());
                ImGui::TableNextColumn();
                std::string status = "就绪";
                ImVec4 color(0.2f, 0.55f, 0.3f, 1.0f);
                if (!channel.selected) {
                    status = "未选中";
                    color = ImVec4(0.45f, 0.45f, 0.45f, 1.0f);
                } else if (channel.direction == Direction::Unknown) {
                    status = "待映射方向";
                    color = ImVec4(0.8f, 0.45f, 0.1f, 1.0f);
                } else if (!channel.converted) {
                    status = "未换算";
                    color = ImVec4(0.8f, 0.45f, 0.1f, 1.0f);
                } else if (!channel.continuous) {
                    status = "时间间断";
                    color = ImVec4(0.8f, 0.45f, 0.1f, 1.0f);
                }
                ImGui::TextColored(color, "%s", status.c_str());
            }
            ImGui::EndTable();
        }
    }

    if (ImGui::CollapsingHeader("当前文件参数", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SetNextItemWidth(150.0f);
        if (unit_combo("显示/导出单位##current_unit", app.export_settings.unit)) {
            app.recompute_current();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(240.0f);
        if (order_combo("通道顺序##current_order", app.export_settings.order)) {
            invalidate_plot_caches(app);
        }
        ImGui::TextDisabled("灵敏度单位：count/(m/s²)。修改后来源标为“手动”，始终从原始计数重新换算。");

        if (ImGui::BeginTable("##mapping", 6,
                              ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_ScrollY,
                              ImVec2(0, 142.0f))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("选中", ImGuiTableColumnFlags_WidthFixed, 42.0f);
            ImGui::TableSetupColumn("通道");
            ImGui::TableSetupColumn("方向", ImGuiTableColumnFlags_WidthFixed, 120.0f);
            ImGui::TableSetupColumn("灵敏度", ImGuiTableColumnFlags_WidthFixed, 150.0f);
            ImGui::TableSetupColumn("来源", ImGuiTableColumnFlags_WidthFixed, 56.0f);
            ImGui::TableSetupColumn("操作", ImGuiTableColumnFlags_WidthFixed, 78.0f);
            ImGui::TableHeadersRow();
            for (std::size_t i = 0; i < data.channels.size(); ++i) {
                auto &channel = app.data->channels[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                bool selected_value = channel.selected;
                if (ImGui::Checkbox("##selected", &selected_value)) {
                    channel.selected = selected_value;
                    app.recompute_current();
                    app.reset_plot_view();
                }
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(channel.source_name.c_str());
                if (!channel.channel_code.empty()) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("(%s)", channel.channel_code.c_str());
                }
                ImGui::TableNextColumn();
                const char *direction_items[] = {"未指定", "EW", "NS", "UD"};
                int direction_index = 0;
                switch (channel.direction) {
                    case Direction::Unknown: direction_index = 0; break;
                    case Direction::EW: direction_index = 1; break;
                    case Direction::NS: direction_index = 2; break;
                    case Direction::UD: direction_index = 3; break;
                }
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::Combo("##direction", &direction_index, direction_items, 4)) {
                    switch (direction_index) {
                        case 0: channel.direction = Direction::Unknown; break;
                        case 1: channel.direction = Direction::EW; break;
                        case 2: channel.direction = Direction::NS; break;
                        case 3: channel.direction = Direction::UD; break;
                    }
                    app.recompute_current();
                }
                ImGui::TableNextColumn();
                if (channel.sample_kind == SampleKind::Counts &&
                    channel.quantity == Quantity::Acceleration) {
                    double sensitivity = channel.sensitivity.value_or(0.0);
                    ImGui::SetNextItemWidth(-1.0f);
                    if (ImGui::InputDouble("##sensitivity", &sensitivity, 0.0, 0.0, "%.10g")) {
                        if (std::isfinite(sensitivity) && sensitivity > 0.0) {
                            channel.sensitivity = sensitivity;
                            channel.sensitivity_origin = "手动";
                        } else {
                            channel.sensitivity.reset();
                            channel.sensitivity_origin.clear();
                        }
                        app.recompute_current();
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("输入正数，单位 count/(m/s²)；缺失时显示 0。");
                    }
                } else {
                    ImGui::TextDisabled("不适用");
                }
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(channel.sensitivity_origin.empty()
                                            ? "缺失"
                                            : channel.sensitivity_origin.c_str());
                ImGui::TableNextColumn();
                const bool can_restore = channel.file_sensitivity.has_value();
                ImGui::BeginDisabled(!can_restore);
                if (ImGui::SmallButton("恢复文件")) {
                    channel.sensitivity = channel.file_sensitivity;
                    channel.sensitivity_origin = channel.file_sensitivity ? "文件" : "";
                    app.recompute_current();
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        std::set<Direction> seen;
        bool conflict = false;
        bool unknown_direction = false;
        bool missing_sensitivity = false;
        for (const auto &channel : data.channels) {
            if (!channel.selected) continue;
            if (channel.direction == Direction::Unknown) {
                unknown_direction = true;
                continue;
            }
            if (!seen.insert(channel.direction).second) conflict = true;
            if (channel.sample_kind == SampleKind::Counts &&
                channel.quantity == Quantity::Acceleration && !channel.sensitivity)
                missing_sensitivity = true;
        }
        if (conflict)
            ImGui::TextColored(ImVec4(0.8f, 0.25f, 0.2f, 1.0f),
                               "方向冲突：同一方向有多个已选通道，请修正映射或取消选择。");
        if (unknown_direction)
            ImGui::TextColored(ImVec4(0.8f, 0.25f, 0.2f, 1.0f),
                               "存在未指定方向的已选通道，请在导出前映射。");
        if (missing_sensitivity)
            ImGui::TextColored(ImVec4(0.8f, 0.45f, 0.1f, 1.0f),
                               "存在缺少灵敏度的通道，无法换算为加速度；可手动填写或设置格式默认值。");
        if (!data.channels.empty() && data.channels.size() > 3)
            ImGui::TextDisabled("文件解析到 %zu 个通道（超过 3 个）；请明确选择目标通道后再导出。",
                                data.channels.size());
    }

    if (!data.warnings.empty()) {
        const std::string header = "提示 (" + std::to_string(data.warnings.size()) + ")";
        if (ImGui::CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
            for (const auto &warning : data.warnings) {
                ImGui::Bullet();
                ImGui::TextWrapped("%s", warning.c_str());
            }
        }
    }
    if (!app.settings_warnings.empty() &&
        ImGui::CollapsingHeader("配置提示")) {
        for (const auto &warning : app.settings_warnings) {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", warning.c_str());
        }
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
                       std::string(output_unit_symbol(app.export_settings.unit)).c_str(),
                       app.export_settings.precision);
    ImGui::TextDisabled("时间列（若启用）始终位于最后一列，使用相对时间 t = i / fs，秒。");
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
    ImGui::SetNextWindowSize(ImVec2(640.0f, 0.0f), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        app.export_dialog_open = false;
        return;
    }
    if (!app.data) {
        ImGui::TextUnformatted("当前没有已打开的文件。");
        if (ImGui::Button("关闭")) {
            app.export_dialog_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }
    auto &settings = app.export_settings;
    const bool busy = app.busy();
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
    if (unit_combo("加速度单位", settings.unit)) {
        app.recompute_current();
    }
    if (order_combo("通道顺序", settings.order)) {
        invalidate_plot_caches(app);
    }
    ImGui::SliderInt("数值精度（有效数字）", &settings.precision, 1, 17);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("默认 17 位，足以往返保留 double；降低精度会损失导出数据精度。");

    ImGui::Spacing();
    ImGui::TextUnformatted("保存路径");
    ImGui::SetNextItemWidth(-110.0f);
    ImGui::InputText("##export_target", &app.export_target);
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

    const auto plan = plan_export(*app.data, settings);
    ImGui::Spacing();
    draw_export_preview(app, plan);

    ImGui::Spacing();
    const bool can_export = plan.ok && !app.export_target.empty() && !busy;
    ImGui::BeginDisabled(!can_export);
    const bool export_clicked = ImGui::Button("导出");
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool close_clicked = ImGui::Button("关闭");
    ImGui::EndDisabled(); // busy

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
    ImGui::SetNextWindowSize(ImVec2(440.0f, 0.0f), ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal("覆盖已有文件##mdc", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("目标文件已存在：\n%s\n是否覆盖？", app.pending_overwrite_target.c_str());
        if (ImGui::Button("覆盖")) {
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
        if (ImGui::Button("取消")) {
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
        app.batch_dialog_open = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("设置")) {
        app.settings_draft = app.settings;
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

    const float available = ImGui::GetContentRegionAvail().y;
    const float info_height = std::clamp(available * 0.30f, 130.0f, 260.0f);
    ImGui::BeginChild("##info_panel", ImVec2(0.0f, info_height), true);
    draw_file_info(app);
    ImGui::EndChild();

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
    draw_dialogs(app);
}

} // namespace mdc::ui
