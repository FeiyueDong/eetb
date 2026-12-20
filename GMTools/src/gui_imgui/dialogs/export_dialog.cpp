#include "dialogs/export_dialog.hpp"

#include "app.hpp"
#include "common/file_dialog.hpp"
#include "common/format.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <system_error>
#include <vector>

namespace gmtools::imgui {
namespace {

constexpr const char* kExportPopupId = "导出波形###gmtools_export_modal";

std::optional<Unit> peer_unit(FormatId format) {
    switch (format) {
    case FormatId::At2: return Unit::G;
    case FormatId::Vt2: return Unit::Cmps;
    case FormatId::Dt2: return Unit::Cm;
    default: return std::nullopt;
    }
}

std::vector<std::size_t> selected_channels(const ExportDialogState& state) {
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < state.channels.size(); ++i)
        if (state.channels[i])
            result.push_back(i + 1);
    return result;
}

std::vector<Unit> common_output_units(const FileData& data, const std::vector<std::size_t>& selected) {
    if (selected.empty())
        return {};
    std::optional<Quantity> common;
    for (const auto channel : selected) {
        if (channel == 0 || channel > data.traces.size())
            return {};
        const auto& trace = data.traces[channel - 1];
        if (!unit_factor(trace.unit, trace.unit))
            return {};
        if (!common)
            common = trace.quantity;
        else if (*common != trace.quantity)
            return {};
    }
    std::vector<Unit> result;
    if (!common)
        return result;
    for (const auto unit : units())
        if (unit_factor(unit, unit) && quantity_for(unit) == *common)
            result.push_back(unit);
    return result;
}

WriteOptions make_writer(const ExportDialogState& state, const FileData& data,
                         const std::vector<std::size_t>& selected, std::string& unit_warning) {
    WriteOptions writer;
    writer.format = state.format;
    if (const auto fixed = peer_unit(state.format)) {
        writer.output_unit = fixed;
    } else if (state.format == FormatId::Sac && state.sac_standard_units) {
        writer.output_unit.reset();
    } else if (state.output_unit) {
        const auto choices = common_output_units(data, selected);
        if (std::ranges::find(choices, *state.output_unit) != choices.end()) {
            writer.output_unit = state.output_unit;
        } else {
            unit_warning = "所选输出单位不适用于当前已选通道，导出将保持原单位。";
        }
    }
    if (is_generic_text(state.format)) {
        writer.text_time_values = state.text_time_values;
        if (state.text_header_mode > 0)
            writer.text_header = static_cast<TextHeader>(state.text_header_mode - 1);
        if (state.format == FormatId::Text || state.format == FormatId::Dat)
            writer.text_delimiter = state.text_delimiter;
        if (state.precision > 0)
            writer.precision = static_cast<std::size_t>(state.precision);
    } else if (state.format == FormatId::Sac) {
        writer.sac_version = state.sac_version;
        writer.sac_standard_units = state.sac_standard_units;
    } else if (state.format == FormatId::Mseed || state.format == FormatId::Mseed2) {
        writer.mseed_encoding = state.mseed_encoding;
    }
    return writer;
}

struct ExportRequestBuild {
    std::vector<std::size_t> selected;
    ExportOptions options;
    ExportPlan plan;
    bool plan_attempted{false};
    std::string validation_error;
    std::string plan_error;
    std::string overwrite_warning;
    std::string unit_warning;
    std::vector<bool> target_exists;
    bool source_conflict{false};
    bool ready{false};
};

ExportRequestBuild build_request(const ExportDialogState& state, const FileData& data,
                                 const std::filesystem::path& source_path) {
    ExportRequestBuild result;
    result.selected = selected_channels(state);
    if (result.selected.empty()) {
        result.validation_error = "请选择至少一个导出通道。";
        return result;
    }
    if (trim(state.output_directory).empty()) {
        result.validation_error = "请选择输出目录。";
        return result;
    }
    result.options.writer = make_writer(state, data, result.selected, result.unit_warning);
    result.options.output = path_from_utf8(trim(state.output_directory));
    result.options.channels = result.selected;
    result.options.overwrite = state.overwrite;
    result.plan = plan_export(data, source_path, result.options);
    result.plan_attempted = true;
    if (has_errors(result.plan.diagnostics)) {
        result.plan_error = diagnostic_text(result.plan.diagnostics);
        return result;
    }
    result.target_exists.assign(result.plan.targets.size(), false);
    std::size_t existing = 0;
    for (std::size_t i = 0; i < result.plan.targets.size(); ++i) {
        std::error_code ec;
        const bool exists = std::filesystem::exists(result.plan.targets[i], ec);
        result.target_exists[i] = exists && !ec;
        if (result.target_exists[i]) {
            ++existing;
            std::error_code equivalent_ec;
            if (std::filesystem::equivalent(result.plan.targets[i], source_path, equivalent_ec) && !equivalent_ec)
                result.source_conflict = true;
        }
    }
    if (result.source_conflict) {
        result.plan_error = "目标文件与源文件相同；为防止覆盖源文件，不能导出到该路径。";
        return result;
    }
    if (existing > 0 && !state.overwrite) {
        result.overwrite_warning = std::to_string(existing) +
                                   " 个目标文件已存在；如需替换，请勾选“允许覆盖已存在的目标文件”。";
        return result;
    }
    result.ready = true;
    return result;
}

void reset_writer_for_format(ExportDialogState& state, FormatId format) {
    state.format = format;
    state.output_unit.reset();
    state.text_time_values = false;
    state.text_header_mode = 0;
    state.precision = 0;
    state.sac_version = 7;
    state.sac_standard_units = false;
    state.mseed_encoding = MseedEncoding::Float64;
    state.text_delimiter = (format == FormatId::Csv)
                               ? Delimiter::Comma
                               : (format == FormatId::Tsv ? Delimiter::Tab : Delimiter::Whitespace);
}

} // namespace

void ExportDialogState::reset_writer_options() { reset_writer_for_format(*this, format); }

void ExportDialogState::open_dialog(App& app) {
    auto& ws = app.workspace;
    if (!ws.record.valid())
        return;
    open = true;
    busy = false;
    has_result = false;
    result = ExportResult{};
    result_message.clear();
    error_text.clear();

    channels = ws.selection.processing_selected;
    channels.resize(ws.record.channel_count(), false);

    FormatId initial = app.settings.export_format;
    bool writable = false;
    for (const auto& info : formats())
        if (info.id == initial && info.writable)
            writable = true;
    if (!writable)
        initial = FormatId::Csv;
    reset_writer_for_format(*this, initial);

    std::string directory;
    if (app.settings.remember_directories && !app.settings.last_output_dir.empty()) {
        std::error_code ec;
        if (std::filesystem::is_directory(path_from_utf8(app.settings.last_output_dir), ec) && !ec)
            directory = app.settings.last_output_dir;
    }
    if (directory.empty()) {
        const auto parent = ws.record.source_path.parent_path();
        directory = path_to_utf8(parent.empty() ? std::filesystem::path{"."} : parent);
    }
    output_directory = std::move(directory);
    overwrite = false;
    if (app.settings.remember_export_settings && app.settings.export_unit)
        output_unit = app.settings.export_unit;
}

void ExportDialogState::close_dialog() {
    open = false;
    error_text.clear();
}

void ExportDialogState::start_export(App& app) {
    if (busy || !app.workspace.record.valid())
        return;
    auto& ws = app.workspace;
    const auto build = build_request(*this, ws.record.record->data, ws.record.source_path);
    if (!build.ready) {
        error_text = !build.validation_error.empty()
                         ? build.validation_error
                         : (!build.plan_error.empty() ? build.plan_error : build.overwrite_warning);
        return;
    }
    const std::shared_ptr<const ReadResult> snapshot = ws.record.record;
    const auto source_path = ws.record.source_path;
    const auto options = build.options;
    const auto targets = build.plan.targets;
    const auto selected = build.selected;
    auto outcome = std::make_shared<ExportResult>();
    auto* app_ptr = &app;

    busy = true;
    has_result = false;
    error_text.clear();
    result_message = "正在导出 " + std::to_string(selected.size()) + " 个通道…";
    const bool started = app.start_task(
        TaskKind::Export, result_message,
        [snapshot, source_path, options, outcome] {
            *outcome = export_file(snapshot->data, source_path, options);
        },
        [this, app_ptr, outcome, options, targets, selected] {
            if (!open)
                return;
            busy = false;
            if (!app_ptr->task_error.empty()) {
                error_text = "导出失败：" + app_ptr->task_error;
                result_message = "导出失败";
                return;
            }
            has_result = true;
            result = *outcome;
            const bool failed = has_errors(result.diagnostics);
            result_message = failed
                                 ? "导出未完成 · 已写出 " + std::to_string(result.written.size()) + " 个文件"
                                 : "已导出 " + std::to_string(result.written.size()) + " 个文件";
            if (result.written.empty())
                result_message = "导出未写出任何文件";
            std::vector<std::size_t> exported;
            for (std::size_t i = 0; i < targets.size() && i < selected.size(); ++i) {
                if (std::ranges::find(result.written, targets[i]) != result.written.end())
                    exported.push_back(selected[i]);
            }
            app_ptr->workspace.mark_exported(exported);
            if (app_ptr->settings.remember_directories) {
                const auto parent = options.output.parent_path();
                app_ptr->settings.last_output_dir = path_to_utf8(parent.empty() ? std::filesystem::path{"."} : parent);
            }
            if (app_ptr->settings.remember_export_settings) {
                app_ptr->settings.export_format = options.writer.format;
                app_ptr->settings.export_unit = options.writer.output_unit;
            }
            std::string status = result_message;
            if (!result.written.empty())
                status += "：" + path_to_utf8(result.written.front());
            app_ptr->set_status(status);
        });
    if (!started) {
        busy = false;
        error_text = "当前已有任务正在执行，请稍后再导出。";
    }
}

void ExportDialogState::draw(App& app) {
    if (!open) {
        if (ImGui::IsPopupOpen(kExportPopupId)) {
            if (ImGui::BeginPopupModal(kExportPopupId, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
        }
        return;
    }
    if (!ImGui::IsPopupOpen(kExportPopupId))
        ImGui::OpenPopup(kExportPopupId);
    if (!begin_modal(kExportPopupId, ImVec2(900.0f, 760.0f), ImVec2(640.0f, 480.0f)))
        return;

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !busy) {
        close_dialog();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    auto& ws = app.workspace;
    if (!ws.record.valid()) {
        muted_text("当前没有可导出的记录。");
        if (primary_button("关闭", ImVec2(100.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            close_dialog();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }
    const auto& data = ws.record.record->data;
    if (channels.size() != data.traces.size())
        channels.resize(data.traces.size(), false);

    ImGui::TextColored(accent_color(), "导出波形");
    ImGui::SameLine();
    const std::string source_name = path_to_utf8(ws.record.source_path.filename());
    truncated_text("##export_file", source_name, path_to_utf8(ws.record.source_path),
                   ImGui::GetContentRegionAvail().x * 0.55f);
    ImGui::SameLine();
    muted_text("每个通道独立写出的原始数据");
    ImGui::Separator();

    bool start_clicked = false;
    bool close_clicked = false;
    ExportRequestBuild build;
    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 8.0f;
    ImGui::BeginChild("##export_body", ImVec2(0.0f, -footer_height), false);
    ImGui::BeginDisabled(busy);

    ImGui::TextUnformatted("数据来源");
    ImGui::SameLine(150.0f);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("原始数据");
    ImGui::SameLine();
    muted_text("处理后 / 对比将在 G03 阶段接入");
    ImGui::Spacing();

    ImGui::SeparatorText("导出通道");
    std::vector<std::size_t> selected = selected_channels(*this);
    muted_text("已选择 " + std::to_string(selected.size()) + " / " + std::to_string(data.traces.size()) +
               " 个通道；本窗口选择独立于主界面处理勾选。");
    if (ImGui::SmallButton("当前通道")) {
        std::fill(channels.begin(), channels.end(), false);
        if (ws.selection.view_channel < channels.size())
            channels[ws.selection.view_channel] = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("主界面已勾选")) {
        channels = ws.selection.processing_selected;
        channels.resize(data.traces.size(), false);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("全部通道"))
        std::fill(channels.begin(), channels.end(), true);
    ImGui::BeginChild("##export_channels", ImVec2(0.0f, 140.0f), ImGuiChildFlags_Borders);
    for (std::size_t i = 0; i < data.traces.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        bool checked = channels[i];
        if (ImGui::Checkbox(trace_title(data.traces[i], i + 1).c_str(), &checked))
            channels[i] = checked;
        ImGui::SameLine();
        muted_text(channel_meta_line(data.traces[i]));
        ImGui::PopID();
    }
    ImGui::EndChild();
    selected = selected_channels(*this);

    ImGui::SeparatorText("输出格式");
    const std::string current_format = format_text(format);
    if (ImGui::BeginCombo("##export_format", current_format.c_str())) {
        for (const auto& info : formats()) {
            if (!info.writable)
                continue;
            ImGui::PushID(static_cast<int>(info.id));
            std::string label = format_text(info.id);
            if (std::string_view{info.notes}.starts_with("experimental:"))
                label += " · 实验性";
            const bool is_selected = format == info.id;
            if (ImGui::Selectable(label.c_str(), is_selected)) {
                if (format != info.id)
                    reset_writer_for_format(*this, info.id);
            }
            if (ImGui::IsItemHovered() && !info.notes.empty())
                ImGui::SetTooltip("%s", std::string{info.notes}.c_str());
            if (is_selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }

    ImGui::TextUnformatted("输出单位");
    ImGui::SameLine(150.0f);
    if (const auto forced = peer_unit(format)) {
        ImGui::TextDisabled("%s（由格式固定）", std::string{name(*forced)}.c_str());
    } else if (format == FormatId::Sac && sac_standard_units) {
        ImGui::TextDisabled("标准纳米单位（按各通道物理量）");
    } else {
        const auto choices = common_output_units(data, selected);
        if (output_unit && std::ranges::find(choices, *output_unit) == choices.end())
            output_unit.reset();
        const std::string current_unit = output_unit ? std::string{name(*output_unit)} : "保持原单位";
        ImGui::BeginDisabled(choices.empty());
        ImGui::SetNextItemWidth(260.0f);
        if (ImGui::BeginCombo("##export_unit", current_unit.c_str())) {
            if (ImGui::Selectable("保持原单位", !output_unit))
                output_unit.reset();
            for (const auto unit : choices) {
                ImGui::PushID(static_cast<int>(unit));
                const bool is_selected = output_unit && *output_unit == unit;
                if (ImGui::Selectable(std::string{name(unit)}.c_str(), is_selected))
                    output_unit = unit;
                if (is_selected)
                    ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        tooltip_if_hovered("只有所有已选通道具有同一已知物理量时才可选择共同输出单位；否则保持各通道原单位。");
    }

    ImGui::SeparatorText("Writer 选项");
    if (is_generic_text(format)) {
        int time_index = text_time_values ? 1 : 0;
        ImGui::TextUnformatted("列内容");
        ImGui::SameLine(150.0f);
        ImGui::SetNextItemWidth(240.0f);
        if (ImGui::Combo("##text_columns", &time_index, "仅幅值\0经过时间 + 幅值\0"))
            text_time_values = time_index == 1;
        ImGui::TextUnformatted("表头");
        ImGui::SameLine(150.0f);
        ImGui::SetNextItemWidth(240.0f);
        ImGui::Combo("##text_header", &text_header_mode,
                     "格式默认\0无\0列名\0波形元数据\0");
        if (format == FormatId::Text || format == FormatId::Dat) {
            int delimiter_index = std::clamp(static_cast<int>(text_delimiter) - 1, 0, 2);
            ImGui::TextUnformatted("分隔符");
            ImGui::SameLine(150.0f);
            ImGui::SetNextItemWidth(240.0f);
            if (ImGui::Combo("##text_delimiter", &delimiter_index, "空白\0逗号\0制表符\0"))
                text_delimiter = static_cast<Delimiter>(delimiter_index + 1);
        }
        ImGui::TextUnformatted("幅值有效数字");
        ImGui::SameLine(150.0f);
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::InputInt("##precision", &precision, 0, 0, ImGuiInputTextFlags_CharsDecimal))
            precision = std::clamp(precision, 0, 17);
        ImGui::SameLine();
        muted_text("0 = 完整精度");
        ImGui::PushTextWrapPos(0.0f);
        muted_text(text_header_mode == 3 ? "波形元数据表头保存基本波形元数据与支持的处理历史/来源字段。"
                                         : "选择“波形元数据”表头可保留时间、单位与通道标识；纯文本输出可能省略部分元数据。");
        ImGui::PopTextWrapPos();
    } else if (format == FormatId::Sac) {
        int version_index = sac_version == 6 ? 1 : 0;
        ImGui::TextUnformatted("SAC 版本");
        ImGui::SameLine(150.0f);
        ImGui::SetNextItemWidth(260.0f);
        if (ImGui::Combo("##sac_version", &version_index, "7 · double 时间页\0" "6 · float 时间\0"))
            sac_version = version_index == 1 ? 6 : 7;
        int unit_mode = sac_standard_units ? 1 : 0;
        ImGui::TextUnformatted("样本单位");
        ImGui::SameLine(150.0f);
        ImGui::SetNextItemWidth(260.0f);
        if (ImGui::Combo("##sac_units", &unit_mode, "保持所选单位\0标准纳米单位\0"))
            sac_standard_units = unit_mode == 1;
        ImGui::PushTextWrapPos(0.0f);
        muted_text("SAC 样本以 float32 写出；v6 使用 float32 时间字段，v7 使用双精度时间页。");
        ImGui::PopTextWrapPos();
    } else if (format == FormatId::Mseed || format == FormatId::Mseed2) {
        int encoding_index = static_cast<int>(mseed_encoding);
        ImGui::TextUnformatted("编码");
        ImGui::SameLine(150.0f);
        ImGui::SetNextItemWidth(240.0f);
        if (ImGui::Combo("##mseed_encoding", &encoding_index,
                         "FLOAT64\0FLOAT32\0INT32\0Steim-2\0"))
            mseed_encoding = static_cast<MseedEncoding>(encoding_index);
        ImGui::PushTextWrapPos(0.0f);
        muted_text("miniSEED 输出需要 UTC、采样间隔和符合版本约束的 FDSN 源标识。");
        ImGui::PopTextWrapPos();
    } else {
        muted_text("PEER 输出需要采样间隔和兼容的物理单位（AT2→g、VT2→cm/s、DT2→cm）。");
    }

    ImGui::SeparatorText("输出位置");
    ImGui::TextUnformatted("目录");
    ImGui::SameLine(150.0f);
    ImGui::SetNextItemWidth(-110.0f);
    ImGui::InputTextWithHint("##export_directory", "选择或输入输出目录", &output_directory);
    ImGui::SameLine();
    if (ImGui::Button("选择目录…")) {
        std::string start = trim(output_directory);
        if (start.empty() && app.settings.remember_directories)
            start = app.settings.last_output_dir;
        const auto picked = pick_folder_dialog(start);
        if (!picked.error.empty())
            error_text = "选择目录失败：" + picked.error;
        else if (picked.path) {
            error_text.clear();
            output_directory = path_to_utf8(*picked.path);
        }
    }
    ImGui::Checkbox("允许覆盖已存在的目标文件", &overwrite);
    tooltip_if_hovered("默认不授权覆盖；该授权只属于当前导出窗口，新文件或重新解析后重置。源文件始终不会被覆盖。");

    ImGui::SeparatorText("输出预览");
    build = build_request(*this, data, ws.record.source_path);
    if (!build.validation_error.empty()) {
        ImGui::TextColored(warning_color(), "%s", build.validation_error.c_str());
    } else if (!build.plan_error.empty()) {
        ImGui::TextColored(error_color(), "%s", build.plan_error.c_str());
    } else if (build.plan_attempted && !has_errors(build.plan.diagnostics)) {
        ImGui::TextUnformatted("将写出以下文件：");
        for (std::size_t i = 0; i < build.plan.targets.size(); ++i) {
            const auto& target = build.plan.targets[i];
            const std::string filename = path_to_utf8(target.filename());
            const std::string full = path_to_utf8(target);
            const bool exists = i < build.target_exists.size() && build.target_exists[i];
            ImGui::Bullet();
            ImGui::SameLine();
            truncated_text("##target", filename,
                           (selected.size() == build.selected.size() && i < selected.size()
                                ? trace_title(data.traces[selected[i] - 1], selected[i]) + "\n" : "") + full,
                           ImGui::GetContentRegionAvail().x - 180.0f);
            ImGui::SameLine();
            ImGui::TextColored(exists ? warning_color() : success_color(), "%s",
                               exists ? "已存在，需授权覆盖" : "新文件");
        }
        if (!build.overwrite_warning.empty())
            ImGui::TextColored(warning_color(), "%s", build.overwrite_warning.c_str());
    }
    if (!build.unit_warning.empty())
        muted_text(build.unit_warning);

    if (busy) {
        ImGui::Spacing();
        ImGui::TextColored(accent_color(), "%s", result_message.c_str());
    } else if (has_result) {
        ImGui::SeparatorText("导出结果");
        ImGui::TextColored(has_errors(result.diagnostics) ? error_color() : success_color(), "%s",
                           result_message.c_str());
        std::string written_text;
        for (const auto& path : result.written) {
            if (!written_text.empty())
                written_text += '\n';
            written_text += path_to_utf8(path);
        }
        text_panel("##export_written", written_text, ImVec2(0.0f, 80.0f), false, "（没有文件被写出）");
        if (!result.diagnostics.empty())
            text_panel("##export_diagnostics", diagnostic_text(result.diagnostics), ImVec2(0.0f, 90.0f),
                       true, "（无诊断）");
    }
    if (!error_text.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(error_color(), "%s", error_text.c_str());
    }

    ImGui::EndDisabled();
    ImGui::EndChild();

    ImGui::Separator();
    const float button_width = 130.0f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float right_group_width = button_width * 2.0f + spacing;
    const float right_start = ImGui::GetWindowContentRegionMax().x - right_group_width;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right_start));
    ImGui::BeginDisabled(busy);
    if (ImGui::Button(has_result ? "关闭" : "取消", ImVec2(button_width, 0.0f)))
        close_clicked = true;
    ImGui::SameLine();
    const bool can_execute = build.ready && !busy;
    ImGui::BeginDisabled(!can_execute);
    if (primary_button("开始导出", ImVec2(button_width, 0.0f)))
        start_clicked = true;
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    if (close_clicked) {
        close_dialog();
        ImGui::CloseCurrentPopup();
    } else if (start_clicked) {
        start_export(app);
    }
    ImGui::EndPopup();
}

} // namespace gmtools::imgui
