#include "ui.hpp"

#include "ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace mdc::ui {
namespace {
using helpers::format_exact_number;
using helpers::format_rate;
using helpers::parse_positive_number;
using helpers::summarize_file;
using helpers::trim_text;

std::string validity_text(const SampleValidity &validity) {
    if (validity.total_count == 0) return "无样本";
    std::string text = "NaN " + std::to_string(validity.nan_count) + " · +Inf " +
                       std::to_string(validity.positive_inf_count) + " · -Inf " +
                       std::to_string(validity.negative_inf_count) + " · 共 " +
                       std::to_string(validity.invalid_count());
    if (validity.invalid_count() > 0) {
        text += "（" + format_number(static_cast<double>(validity.invalid_count()) * 100.0 /
                                         static_cast<double>(validity.total_count),
                                     3) +
                "%）";
    }
    return text;
}

std::optional<double> format_fallback_sensitivity(const AppSettings &settings, FileFormat format) {
    const FormatDefaults *defaults = nullptr;
    switch (format) {
        case FileFormat::Dat: defaults = &settings.dat; break;
        case FileFormat::Tdms: defaults = &settings.tdms; break;
        case FileFormat::ModifiedMseed: defaults = &settings.modified_mseed; break;
        case FileFormat::Auto: return std::nullopt;
    }
    if (!defaults || !defaults->fallback_enabled || !defaults->fallback_sensitivity ||
        !std::isfinite(*defaults->fallback_sensitivity) || *defaults->fallback_sensitivity <= 0.0)
        return std::nullopt;
    return defaults->fallback_sensitivity;
}

std::string join_errors(const std::vector<std::string> &errors) {
    std::string text;
    for (std::size_t i = 0; i < errors.size(); ++i) {
        if (i) text += "；";
        text += errors[i];
    }
    return text;
}

void draw_read_hints(const MonitorData &data) {
    const auto issues = current_data_issues(data);
    ImGui::TextUnformatted("当前未解决问题（随参数应用实时更新）");
    if (issues.empty()) {
        ImGui::TextColored(ImVec4(0.2f, 0.55f, 0.3f, 1.0f), "当前没有未解决的参数问题。");
    } else {
        for (const auto &issue : issues) {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", issue.c_str());
        }
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextUnformatted("原始读取提示（读取文件时记录，不会随当前参数补全而删除）");
    if (data.warnings.empty()) {
        ImGui::TextDisabled("读取时未记录额外提示。");
    } else {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x);
        for (const auto &warning : data.warnings) {
            ImGui::Bullet();
            ImGui::TextUnformatted(warning.c_str());
        }
        ImGui::PopTextWrapPos();
    }
}

void initialize_params_draft(App &app) {
    app.current_params = CurrentParamsDraft{};
    if (!app.data) return;
    app.current_params.active = true;
    app.current_params.source = app.data->source;
    app.current_params.unit = app.export_settings.unit;
    app.current_params.order = app.export_settings.order;
    app.current_params.channels.resize(app.data->channels.size());
    for (std::size_t i = 0; i < app.data->channels.size(); ++i) {
        const auto &channel = app.data->channels[i];
        auto &draft = app.current_params.channels[i];
        draft.selected = channel.selected;
        draft.direction = channel.direction;
        draft.quantity = channel.quantity;
        draft.sensitivity_text =
            channel.sensitivity ? format_exact_number(*channel.sensitivity) : std::string{};
        draft.sensitivity_origin = channel.sensitivity ? channel.sensitivity_origin : std::string{};
    }
}

bool draft_matches_data(const App &app) {
    return app.data && app.current_params.active &&
           app.current_params.source == app.data->source &&
           app.current_params.channels.size() == app.data->channels.size();
}

bool validate_params_draft(const App &app, std::vector<std::string> &errors) {
    errors.clear();
    if (!draft_matches_data(app)) {
        errors.push_back("当前文件已变化，请重新打开当前文件参数");
        return false;
    }
    if (!valid_direction_order(app.current_params.order))
        errors.push_back("通道顺序必须为 EW、NS、UD 的排列");
    const auto &channels = app.data->channels;
    std::set<Direction> seen;
    for (std::size_t i = 0; i < channels.size(); ++i) {
        const auto &channel = channels[i];
        const auto &draft = app.current_params.channels[i];
        const std::string label = channel.source_name;
        if (draft.quantity != Quantity::Unknown && draft.quantity != Quantity::Acceleration &&
            draft.quantity != Quantity::Velocity && draft.quantity != Quantity::Displacement &&
            draft.quantity != Quantity::Dimensionless) {
            errors.push_back("通道 " + label + " 的物理量无效");
        }
        if (channel.file_quantity != Quantity::Unknown && draft.quantity != channel.file_quantity) {
            errors.push_back("通道 " + label + " 的文件物理量为" +
                             std::string(quantity_name(channel.file_quantity)) +
                             "，不能改为其他物理量");
        }
        if (channel.file_quantity == Quantity::Unknown && draft.quantity != Quantity::Unknown &&
            draft.quantity != Quantity::Acceleration) {
            errors.push_back("通道 " + label + " 仅可在物理量未指定时确认为加速度");
        }
        if (channel.sample_kind == SampleKind::Counts &&
            draft.quantity == Quantity::Acceleration) {
            const auto text = trim_text(draft.sensitivity_text);
            if (!text.empty()) {
                double value = 0.0;
                if (!parse_positive_number(text, value)) {
                    errors.push_back("通道 " + label +
                                     " 的灵敏度无效：请输入有限正数（count/(m/s²)），或留空表示未设置");
                }
            }
        }
        if (draft.selected && draft.direction == Direction::Unknown) {
            // 未知方向属于可保留的缺失参数；允许继续查看原始计数。
        } else if (draft.selected) {
            if (!seen.insert(draft.direction).second) {
                errors.push_back("方向 " + std::string(direction_name(draft.direction)) +
                                 " 有多个已选通道，请修正映射或取消选择");
            }
        }
    }
    return errors.empty();
}

void apply_params_draft(App &app) {
    if (!app.data) return;
    auto &channels = app.data->channels;
    if (app.current_params.channels.size() != channels.size()) return;
    for (std::size_t i = 0; i < channels.size(); ++i) {
        auto &channel = channels[i];
        const auto &draft = app.current_params.channels[i];
        channel.selected = draft.selected;
        channel.direction = draft.direction;
        channel.quantity = draft.quantity;
        if (channel.sample_kind == SampleKind::Counts &&
            draft.quantity == Quantity::Acceleration) {
            const auto text = trim_text(draft.sensitivity_text);
            if (text.empty()) {
                channel.sensitivity.reset();
                channel.sensitivity_origin.clear();
            } else {
                double value = 0.0;
                if (parse_positive_number(text, value)) {
                    channel.sensitivity = value;
                    channel.sensitivity_origin =
                        draft.sensitivity_origin.empty() ? "手动" : draft.sensitivity_origin;
                }
            }
        }
    }
    app.export_settings.unit = app.current_params.unit;
    app.export_settings.order = app.current_params.order;
    app.recompute_current();
    app.refresh_plot_data_range();
    app.status_message = "已应用当前文件参数";
}
} // namespace

void open_current_params_dialog(App &app) {
    if (!app.data || app.busy()) return;
    initialize_params_draft(app);
    app.current_params_open = true;
}

void draw_file_details_window(App &app) {
    if (!app.file_details_open) return;
    static const char *kPopup = "文件详细信息##mdc";
    if (!ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 desired(std::min(display.x * 0.92f, std::clamp(display.x * 0.68f, 760.0f, 1100.0f)),
                         std::min(display.y * 0.92f, std::clamp(display.y * 0.78f, 540.0f, 820.0f)));
    ImGui::SetNextWindowSize(desired, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(560.0f, 380.0f),
                                        ImVec2(display.x * 0.96f, display.y * 0.94f));
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        app.file_details_open = false;
        return;
    }
    if (!app.data) {
        ImGui::TextUnformatted("当前没有已打开的文件。");
        if (ImGui::Button("关闭", ImVec2(120.0f, 0.0f))) {
            app.file_details_open = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }
    const auto &data = *app.data;
    const float footer_height = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    ImGui::BeginChild("##details_body", ImVec2(0.0f, -footer_height), false);
    if (ImGui::BeginTabBar("##details_tabs")) {
        if (ImGui::BeginTabItem("基本信息")) {
            const auto summary = summarize_file(data, app.export_settings.unit);
            if (ImGui::BeginTable("##basic_info", 2,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("项目", ImGuiTableColumnFlags_WidthFixed, 150.0f);
                ImGui::TableSetupColumn("值", ImGuiTableColumnFlags_WidthStretch);
                const auto row = [](const char *name, const std::string &value) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(name);
                    ImGui::TableNextColumn();
                    ImGui::TextWrapped("%s", value.c_str());
                };
                const auto path = path_to_utf8(data.source);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted("完整路径");
                ImGui::TableNextColumn();
                ImGui::TextWrapped("%s", path.c_str());
                if (ImGui::SmallButton("复制路径")) ImGui::SetClipboardText(path.c_str());
                row("文件格式", std::string(format_name(data.format)) + " / " + data.format_detail);
                row("采样率", summary.rate);
                row("采样间隔", summary.interval);
                row("起始时间", summary.start_time);
                row("样本数量", summary.sample_count);
                row("记录时长（N/fs）", summary.record_duration);
                row("首末样本跨度（(N-1)/fs）", summary.sample_span);
                row("时间连续性", summary.continuity);
                row("通道数量", std::to_string(summary.total_channels) + "（已选中 " +
                                   std::to_string(summary.selected_channels) + "）");
                row("当前显示/导出单位", summary.unit);
                ImGui::EndTable();
            }
            ImGui::TextDisabled("录音时长与首末样本跨度分别按 N/fs 与 (N-1)/fs 显示；"
                                "存在时间间断或通道元数据不一致时不使用 N/fs 作为整段历时。");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("通道信息")) {
            const float table_height = std::max(120.0f, ImGui::GetContentRegionAvail().y);
            if (ImGui::BeginTable("##detail_channels", 12,
                                  ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY,
                                  ImVec2(0.0f, table_height))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("原始通道", ImGuiTableColumnFlags_WidthFixed, 190.0f);
                ImGui::TableSetupColumn("方向", ImGuiTableColumnFlags_WidthFixed, 66.0f);
                ImGui::TableSetupColumn("选中", ImGuiTableColumnFlags_WidthFixed, 50.0f);
                ImGui::TableSetupColumn("采样率", ImGuiTableColumnFlags_WidthFixed, 90.0f);
                ImGui::TableSetupColumn("起始时间", ImGuiTableColumnFlags_WidthFixed, 210.0f);
                ImGui::TableSetupColumn("样本数", ImGuiTableColumnFlags_WidthFixed, 84.0f);
                ImGui::TableSetupColumn("原始样本异常", ImGuiTableColumnFlags_WidthFixed, 250.0f);
                ImGui::TableSetupColumn("当前输出异常", ImGuiTableColumnFlags_WidthFixed, 250.0f);
                ImGui::TableSetupColumn("文件灵敏度", ImGuiTableColumnFlags_WidthFixed, 120.0f);
                ImGui::TableSetupColumn("生效灵敏度", ImGuiTableColumnFlags_WidthFixed, 120.0f);
                ImGui::TableSetupColumn("来源", ImGuiTableColumnFlags_WidthFixed, 62.0f);
                ImGui::TableSetupColumn("物理量 / 状态", ImGuiTableColumnFlags_WidthFixed, 190.0f);
                ImGui::TableHeadersRow();
                for (const auto &channel : data.channels) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(channel.source_name.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(std::string(direction_name(channel.direction)).c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(channel.selected ? "是" : "否");
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(format_rate(channel.sample_rate).c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(channel.start_time ? format_time(*channel.start_time).c_str()
                                                              : "未知");
                    ImGui::TableNextColumn();
                    ImGui::Text("%zu", channel.raw_samples.size());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(validity_text(channel.raw_validity).c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(validity_text(channel.display_validity).c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(channel.file_sensitivity
                                                ? format_exact_number(*channel.file_sensitivity).c_str()
                                                : "未提供");
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(channel.sensitivity
                                                ? format_exact_number(*channel.sensitivity).c_str()
                                                : "未设置");
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(channel.sensitivity_origin.empty()
                                                ? "—"
                                                : channel.sensitivity_origin.c_str());
                    ImGui::TableNextColumn();
                    std::string status = std::string(quantity_name(channel.quantity));
                    if (channel.quantity != channel.file_quantity)
                        status += "（手动确认）";
                    else if (channel.file_quantity == Quantity::Unknown)
                        status += "（文件未指定）";
                    status += channel.converted ? " / 已换算" : " / 未换算";
                    ImGui::TextUnformatted(status.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("读取提示与当前问题")) {
            draw_read_hints(data);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
    ImGui::Separator();
    if (ImGui::Button("关闭", ImVec2(120.0f, 0.0f))) {
        app.file_details_open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("完整读取信息和原始提示可在本窗口查看；参数编辑请使用“当前文件参数”。");
    ImGui::EndPopup();
}

void draw_current_params_window(App &app) {
    if (!app.current_params_open) return;
    static const char *kPopup = "当前文件参数##mdc";
    if (!ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const ImVec2 desired(std::min(display.x * 0.94f, std::clamp(display.x * 0.78f, 900.0f, 1240.0f)),
                         std::min(display.y * 0.92f, std::clamp(display.y * 0.82f, 600.0f, 860.0f)));
    ImGui::SetNextWindowSize(desired, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(700.0f, 460.0f),
                                        ImVec2(display.x * 0.96f, display.y * 0.94f));
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        app.current_params_open = false;
        app.current_params.active = false;
        return;
    }
    if (!draft_matches_data(app)) {
        ImGui::TextWrapped("当前文件已变化，请关闭本窗口并重新打开“当前文件参数”。");
        if (ImGui::Button("关闭", ImVec2(120.0f, 0.0f))) {
            app.current_params_open = false;
            app.current_params.active = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }
    auto &draft = app.current_params;
    const auto &data = *app.data;
    const bool busy = app.busy();
    const float footer_height = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    ImGui::BeginChild("##params_body", ImVec2(0.0f, -footer_height), false);
    ImGui::BeginDisabled(busy);
    if (busy) {
        ImGui::TextColored(ImVec4(0.8f, 0.45f, 0.1f, 1.0f), "后台任务进行中，暂不能修改或应用参数。");
    }
    ImGui::SetNextItemWidth(150.0f);
    unit_combo("显示/导出单位##params_unit", draft.unit);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(240.0f);
    order_combo("通道顺序##params_order", draft.order);
    ImGui::TextDisabled("灵敏度单位：count/(m/s²)。留空表示未设置；修改仅在点击“应用”或“确定”后生效。");

    if (ImGui::Button("全部恢复原始文件值")) {
        for (std::size_t i = 0; i < data.channels.size(); ++i) {
            const auto &source = data.channels[i];
            auto &entry = draft.channels[i];
            entry.selected = source.file_selected;
            entry.direction = source.file_direction;
            entry.quantity = source.file_quantity;
            entry.sensitivity_text = source.file_sensitivity
                                         ? format_exact_number(*source.file_sensitivity)
                                         : std::string{};
            entry.sensitivity_origin = source.file_sensitivity ? "文件" : "";
        }
    }
    ImGui::SameLine();
    const auto fallback = format_fallback_sensitivity(app.settings, data.format);
    ImGui::BeginDisabled(!fallback.has_value());
    if (ImGui::Button("使用格式备用值")) {
        if (fallback) {
            for (std::size_t i = 0; i < data.channels.size(); ++i) {
                const auto &source = data.channels[i];
                auto &entry = draft.channels[i];
                if (source.sample_kind == SampleKind::Counts &&
                    entry.quantity == Quantity::Acceleration && !source.file_sensitivity) {
                    entry.sensitivity_text = format_exact_number(*fallback);
                    entry.sensitivity_origin = "默认";
                }
            }
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("仅作用于文件未提供灵敏度的原始计数通道；请输入并确认有效的 count/(m/s²) 备用值。");

    ImGui::SetNextItemWidth(260.0f);
    ImGui::InputTextWithHint("##unified_sensitivity", "统一灵敏度 count/(m/s²)", &draft.unified_sensitivity_text);
    ImGui::SameLine();
    if (ImGui::Button("应用到适用通道")) {
        for (std::size_t i = 0; i < data.channels.size(); ++i) {
            if (data.channels[i].sample_kind != SampleKind::Counts ||
                draft.channels[i].quantity != Quantity::Acceleration)
                continue;
            draft.channels[i].sensitivity_text = draft.unified_sensitivity_text;
            draft.channels[i].sensitivity_origin =
                trim_text(draft.unified_sensitivity_text).empty() ? "" : "手动";
        }
    }
    ImGui::TextDisabled("统一设置作用于所有原始计数且物理量为加速度的通道；已是物理量的通道不受影响。");

    const float table_height = std::max(140.0f, ImGui::GetContentRegionAvail().y - 4.0f);
    if (ImGui::BeginTable("##params_channels", 7,
                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_ScrollY,
                          ImVec2(0.0f, table_height))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("选中", ImGuiTableColumnFlags_WidthFixed, 42.0f);
        ImGui::TableSetupColumn("原始通道", ImGuiTableColumnFlags_WidthFixed, 190.0f);
        ImGui::TableSetupColumn("方向", ImGuiTableColumnFlags_WidthFixed, 120.0f);
        ImGui::TableSetupColumn("物理量", ImGuiTableColumnFlags_WidthFixed, 150.0f);
        ImGui::TableSetupColumn("灵敏度 count/(m/s²)", ImGuiTableColumnFlags_WidthFixed, 170.0f);
        ImGui::TableSetupColumn("来源", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableSetupColumn("操作", ImGuiTableColumnFlags_WidthFixed, 86.0f);
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < data.channels.size(); ++i) {
            const auto &source = data.channels[i];
            auto &entry = draft.channels[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Checkbox("##selected", &entry.selected);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(source.source_name.c_str());
            if (!source.channel_code.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("(%s)", source.channel_code.c_str());
            }
            ImGui::TableNextColumn();
            static const char *direction_items[] = {"未指定", "EW", "NS", "UD"};
            int direction_index = 0;
            switch (entry.direction) {
                case Direction::Unknown: direction_index = 0; break;
                case Direction::EW: direction_index = 1; break;
                case Direction::NS: direction_index = 2; break;
                case Direction::UD: direction_index = 3; break;
            }
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::Combo("##direction", &direction_index, direction_items, 4)) {
                switch (direction_index) {
                    case 0: entry.direction = Direction::Unknown; break;
                    case 1: entry.direction = Direction::EW; break;
                    case 2: entry.direction = Direction::NS; break;
                    case 3: entry.direction = Direction::UD; break;
                }
            }
            ImGui::TableNextColumn();
            if (source.sample_kind == SampleKind::Counts &&
                source.file_quantity == Quantity::Unknown) {
                static const char *quantity_items[] = {"未指定（保留原始计数）", "加速度"};
                int quantity_index = entry.quantity == Quantity::Acceleration ? 1 : 0;
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::Combo("##quantity", &quantity_index, quantity_items, 2)) {
                    entry.quantity = quantity_index == 1 ? Quantity::Acceleration : Quantity::Unknown;
                }
            } else {
                ImGui::TextUnformatted(std::string(quantity_name(source.file_quantity)).c_str());
            }
            ImGui::TableNextColumn();
            const bool applicable = source.sample_kind == SampleKind::Counts &&
                                    entry.quantity == Quantity::Acceleration;
            if (applicable) {
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::InputTextWithHint("##sensitivity", "未设置", &entry.sensitivity_text)) {
                    entry.sensitivity_origin =
                        trim_text(entry.sensitivity_text).empty() ? "" : "手动";
                }
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("输入有限正数，单位 count/(m/s²)；留空表示未设置。");
            } else {
                ImGui::TextDisabled("不适用");
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(applicable ? (entry.sensitivity_origin.empty() ? "未设置"
                                                                                    : entry.sensitivity_origin.c_str())
                                              : "—");
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("恢复文件")) {
                entry.selected = source.file_selected;
                entry.direction = source.file_direction;
                entry.quantity = source.file_quantity;
                entry.sensitivity_text = source.file_sensitivity
                                             ? format_exact_number(*source.file_sensitivity)
                                             : std::string{};
                entry.sensitivity_origin = source.file_sensitivity ? "文件" : "";
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (!data.channels.empty() && data.channels.size() > 3) {
        ImGui::TextDisabled("文件解析到 %zu 个通道（超过 3 个）；请明确选择目标通道并在应用前修正方向冲突。",
                            data.channels.size());
    }
    ImGui::EndDisabled(); // busy
    ImGui::EndChild();

    ImGui::Separator();
    bool apply_clicked = false;
    bool ok_clicked = false;
    bool cancel_clicked = false;
    ImGui::BeginDisabled(busy);
    apply_clicked = ImGui::Button("应用", ImVec2(100.0f, 0.0f));
    ImGui::SameLine();
    ok_clicked = ImGui::Button("确定", ImVec2(100.0f, 0.0f));
    ImGui::EndDisabled();
    ImGui::SameLine();
    cancel_clicked = ImGui::Button("取消", ImVec2(100.0f, 0.0f));
    ImGui::SameLine();
    ImGui::TextDisabled("应用后保留弹窗；取消丢弃自上次应用以来尚未提交的修改。");

    if (apply_clicked || ok_clicked) {
        std::vector<std::string> errors;
        if (validate_params_draft(app, errors)) {
            apply_params_draft(app);
            if (ok_clicked) {
                app.current_params_open = false;
                app.current_params.active = false;
                ImGui::CloseCurrentPopup();
            }
        } else {
            app.open_error("当前文件参数无效", join_errors(errors));
        }
    }
    if (cancel_clicked) {
        app.current_params_open = false;
        app.current_params.active = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

} // namespace mdc::ui
