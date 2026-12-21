#include "dialogs/export_dialog.hpp"

#include "app.hpp"
#include "common/conversion_controls.hpp"
#include "common/file_dialog.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace gmtools::imgui {
namespace {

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

struct SelectedTraces {
    std::vector<std::size_t> source_channels;
    std::vector<const Trace*> traces;
    std::vector<std::size_t> local_channels; // 1-based positions for original or processed result
    std::vector<std::size_t> missing_channels;
};

const ProcessingTrace* valid_processed(const Workspace& ws, std::size_t channel_index) {
    if (!ws.processing_result_valid(channel_index))
        return nullptr;
    return ws.processing.result_for(channel_index);
}

SelectedTraces collect_selected(const ExportDialogState& state, const Workspace& ws) {
    SelectedTraces selected;
    if (!ws.record.valid())
        return selected;
    const auto channel_count = ws.record.channel_count();
    for (std::size_t i = 0; i < state.channels.size() && i < channel_count; ++i) {
        if (!state.channels[i])
            continue;
        const auto source_channel = i + 1;
        if (state.source == ExportSource::Original) {
            selected.source_channels.push_back(source_channel);
            selected.traces.push_back(&ws.record.record->data.traces[i]);
            selected.local_channels.push_back(source_channel);
            continue;
        }
        const auto* processed = valid_processed(ws, i);
        if (!processed) {
            selected.missing_channels.push_back(source_channel);
            continue;
        }
        const auto found = std::ranges::find(ws.processing.results.channels, source_channel);
        if (found == ws.processing.results.channels.end()) {
            selected.missing_channels.push_back(source_channel);
            continue;
        }
        const auto local = static_cast<std::size_t>(found - ws.processing.results.channels.begin()) + 1;
        selected.source_channels.push_back(source_channel);
        selected.traces.push_back(&processed->trace);
        selected.local_channels.push_back(local);
    }
    return selected;
}

std::vector<Unit> common_output_units(const std::vector<const Trace*>& traces) {
    if (traces.empty())
        return {};
    std::optional<Quantity> common;
    for (const auto* trace : traces) {
        if (!trace || !unit_factor(trace->unit, trace->unit))
            return {};
        if (!common)
            common = trace->quantity;
        else if (*common != trace->quantity)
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

WriteOptions make_writer(const ExportDialogState& state, bool processed,
                         const std::vector<const Trace*>& selected, std::string& unit_warning) {
    WriteOptions writer;
    writer.format = state.format;
    if (const auto fixed = peer_unit(state.format)) {
        writer.output_unit = fixed;
    } else if (state.format == FormatId::Sac && state.sac_standard_units) {
        writer.output_unit.reset();
    } else if (state.output_unit) {
        const auto choices = common_output_units(selected);
        if (std::ranges::find(choices, *state.output_unit) != choices.end()) {
            writer.output_unit = state.output_unit;
        } else {
            unit_warning = processed
                               ? tr("所选输出单位不适用于当前已选处理后通道，导出将保持各结果原单位。")
                               : tr("所选输出单位不适用于当前已选通道，导出将保持原单位。");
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

std::optional<std::filesystem::path> report_path_for(const ExportDialogState& state,
                                                      const Workspace& ws) {
    if (!state.execution_report)
        return std::nullopt;
    const auto directory = trim(state.output_directory);
    if (directory.empty())
        return std::nullopt;
    auto stem = path_to_utf8(ws.record.source_path.stem());
    if (stem.empty())
        stem = "record";
    return path_from_utf8(directory) /
           path_from_utf8(stem + "_processed_report.json");
}

std::string warning_text(const Diagnostics& diagnostics) {
    std::string text;
    for (const auto& diagnostic : diagnostics) {
        if (diagnostic.severity != Severity::Warning)
            continue;
        if (!text.empty())
            text += '\n';
        text += describe(diagnostic);
    }
    return text;
}

struct PreviewItem {
    std::filesystem::path target;
    std::string label;
    bool exists{false};
};

struct ExportRequestBuild {
    SelectedTraces selected;
    ExportOptions original_options;
    std::optional<ProcessingExportOptions> processing_options;
    std::vector<std::filesystem::path> targets;
    std::vector<PreviewItem> preview;
    std::string validation_error;
    std::string plan_error;
    std::string warnings;
    std::string overwrite_warning;
    std::string unit_warning;
    bool ready{false};
};

ExportRequestBuild build_request(const ExportDialogState& state, const Workspace& ws,
                                 const std::filesystem::path& source_path) {
    ExportRequestBuild result;
    if (!ws.record.valid()) {
        result.validation_error = tr("当前没有可导出的记录。");
        return result;
    }
    const auto& data = ws.record.record->data;
    result.selected = collect_selected(state, ws);
    if (result.selected.source_channels.empty()) {
        result.validation_error = tr("请选择至少一个导出通道。");
        return result;
    }
    const auto directory = trim(state.output_directory);
    if (directory.empty()) {
        result.validation_error = tr("请选择输出目录。");
        return result;
    }
    const auto output = path_from_utf8(directory);
    const bool processed = state.source == ExportSource::Processed;

    if (processed) {
        if (!ws.processing.has_results() ||
            ws.processing.results_recipe_version != ws.processing.recipe_version) {
            result.validation_error =
                tr("当前没有与配方/源数据一致的有效处理后结果；请先完成信号处理。");
            return result;
        }
        if (!result.selected.missing_channels.empty()) {
            std::string names;
            for (const auto channel : result.selected.missing_channels) {
                if (!names.empty())
                    names += tr("、");
                names += trace_title(data.traces[channel - 1], channel);
            }
            result.validation_error =
                tr("所选通道缺少有效处理后结果：") + names +
                tr("。请重新处理这些通道或取消勾选；不会以原始数据替代。");
            return result;
        }
        ExportOptions waveform;
        waveform.writer = make_writer(state, true, result.selected.traces, result.unit_warning);
        waveform.output = output;
        waveform.channels = result.selected.local_channels;
        waveform.overwrite = state.overwrite;
        ProcessingExportOptions options;
        options.waveform = waveform;
        options.overwrite = state.overwrite;
        options.history_sidecar = state.history_sidecar;
        if (state.execution_report) {
            const auto report = report_path_for(state, ws);
            if (!report) {
                result.validation_error = tr("请输入有效的输出目录以写出处理执行报告。");
                return result;
            }
            options.report_path = *report;
        }
        const auto plan = plan_processing_export(ws.processing.results, ws.processing.results_recipe,
                                                 data, source_path, options);
        result.warnings = warning_text(plan.diagnostics);
        if (has_errors(plan.diagnostics)) {
            result.plan_error = diagnostic_text(plan.diagnostics);
            return result;
        }
        if (plan.targets.empty()) {
            result.plan_error = tr("没有规划出可写出的目标文件。");
            return result;
        }
        result.processing_options = options;
        result.targets = plan.targets;
        for (const auto& target : plan.targets) {
            PreviewItem item;
            item.target = target;
            const auto label_for = [&](const std::vector<std::filesystem::path>& paths,
                                       const std::string& prefix) -> std::optional<std::string> {
                const auto found = std::ranges::find(paths, target);
                if (found == paths.end())
                    return std::nullopt;
                const auto index = static_cast<std::size_t>(found - paths.begin());
                if (index < result.selected.source_channels.size())
                    return prefix +
                           trace_title(data.traces[result.selected.source_channels[index] - 1],
                                       result.selected.source_channels[index]);
                return prefix;
            };
            if (const auto label = label_for(plan.waveform_targets, "")) {
                item.label = *label;
            } else if (const auto label = label_for(plan.history_targets, tr("处理历史 · "))) {
                if (const auto found = std::ranges::find(plan.history_targets, target);
                    found != plan.history_targets.end()) {
                    const auto index = static_cast<std::size_t>(found - plan.history_targets.begin());
                    if (index < result.selected.source_channels.size())
                        item.label = tr("处理历史 · ") +
                                     trace_title(data.traces[result.selected.source_channels[index] - 1],
                                                 result.selected.source_channels[index]);
                    else
                        item.label = tr("处理历史侧车");
                } else {
                    item.label = *label;
                }
            } else if (plan.report_target && target == *plan.report_target) {
                item.label = tr("处理执行报告（全部结果通道）");
            } else if (plan.recipe_target && target == *plan.recipe_target) {
                item.label = tr("处理配方");
            } else {
                item.label = tr("输出文件");
            }
            result.preview.push_back(std::move(item));
        }
    } else {
        ExportOptions options;
        options.writer = make_writer(state, false, result.selected.traces, result.unit_warning);
        options.output = output;
        options.channels = result.selected.source_channels;
        options.overwrite = state.overwrite;
        const auto plan = plan_export(data, source_path, options);
        result.warnings = warning_text(plan.diagnostics);
        if (has_errors(plan.diagnostics)) {
            result.plan_error = diagnostic_text(plan.diagnostics);
            return result;
        }
        result.original_options = options;
        result.targets = plan.targets;
        for (std::size_t i = 0; i < plan.targets.size(); ++i) {
            PreviewItem item;
            item.target = plan.targets[i];
            if (i < result.selected.source_channels.size()) {
                const auto channel = result.selected.source_channels[i];
                item.label = trace_title(data.traces[channel - 1], channel);
            } else {
                item.label = tr("输出文件");
            }
            result.preview.push_back(std::move(item));
        }
    }

    std::size_t existing = 0;
    bool source_conflict = false;
    for (auto& item : result.preview) {
        std::error_code ec;
        const bool exists = std::filesystem::exists(item.target, ec);
        item.exists = exists && !ec;
        if (!item.exists)
            continue;
        ++existing;
        std::error_code equivalent_ec;
        if (std::filesystem::equivalent(item.target, source_path, equivalent_ec) &&
            !equivalent_ec)
            source_conflict = true;
    }
    if (source_conflict) {
        result.plan_error = tr("目标文件与源文件相同；为防止覆盖源文件，不能导出到该路径。");
        return result;
    }
    if (existing > 0 && !state.overwrite) {
        result.overwrite_warning =
            std::to_string(existing) +
            tr(" 个目标文件已存在；如需替换，请勾选“允许覆盖已存在的目标文件”。");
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

WriteOptions export_writer_view(const ExportDialogState& state) {
    WriteOptions writer;
    writer.format = state.format;
    writer.output_unit = state.output_unit;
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

void sync_export_writer_view(ExportDialogState& state, const WriteOptions& writer) {
    if (is_generic_text(state.format)) {
        state.text_time_values = writer.text_time_values.value_or(false);
        state.text_header_mode =
            writer.text_header ? static_cast<int>(*writer.text_header) + 1 : 0;
        if (state.format == FormatId::Text || state.format == FormatId::Dat)
            state.text_delimiter = writer.text_delimiter.value_or(Delimiter::Whitespace);
        state.precision = writer.precision ? static_cast<int>(*writer.precision) : 0;
    } else if (state.format == FormatId::Sac) {
        state.sac_version = writer.sac_version.value_or(7);
        state.sac_standard_units = writer.sac_standard_units.value_or(false);
    } else if (state.format == FormatId::Mseed || state.format == FormatId::Mseed2) {
        state.mseed_encoding = writer.mseed_encoding.value_or(MseedEncoding::Float64);
    }
}

bool apply_output_preset(ExportDialogState& state, const ConversionPreset& preset,
                         std::string& error) {
    error.clear();
    const auto& write = preset.write;
    if (!write_format_writable(write.format)) {
        error = tr("预设目标格式在当前构建不可写出");
        return false;
    }
    std::string semantics;
    if (!validate_write_semantics(write, semantics)) {
        error = tr("预设 Writer 配置不适用于当前导出：") + semantics;
        return false;
    }
    reset_writer_for_format(state, write.format);
    state.format = write.format;
    state.output_unit = write.output_unit;
    if (is_generic_text(write.format)) {
        state.text_time_values = write.text_time_values.value_or(false);
        state.text_header_mode =
            write.text_header ? static_cast<int>(*write.text_header) + 1 : 0;
        if (write.format == FormatId::Text || write.format == FormatId::Dat)
            state.text_delimiter = write.text_delimiter.value_or(Delimiter::Whitespace);
        state.precision = write.precision ? static_cast<int>(*write.precision) : 0;
    } else if (write.format == FormatId::Sac) {
        state.sac_version = write.sac_version.value_or(7);
        state.sac_standard_units = write.sac_standard_units.value_or(false);
        if (state.sac_standard_units)
            state.output_unit.reset();
    } else if (write.format == FormatId::Mseed || write.format == FormatId::Mseed2) {
        state.mseed_encoding = write.mseed_encoding.value_or(MseedEncoding::Float64);
    } else if (peer_unit(write.format)) {
        if (const auto fixed = peer_unit(write.format))
            state.output_unit = fixed;
    }
    state.error_text.clear();
    return true;
}

struct ExportCompletionMeta {
    bool processed{false};
    std::filesystem::path directory;
    WriteOptions writer;
    std::vector<std::filesystem::path> targets;
    std::vector<std::size_t> selected_source_channels;
};

}  // namespace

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
    history_sidecar = true;
    execution_report = false;
    presets = load_preset_entries();
    preset_choice = 0;
    preset_message.clear();

    channels = ws.selection.processing_selected;
    channels.resize(ws.record.channel_count(), false);

    const bool any_processed = ws.processing.has_results() &&
                               ws.processing.results_recipe_version ==
                                   ws.processing.recipe_version;
    const bool viewed_processed = ws.processing_result_valid(ws.selection.view_channel);
    source = (any_processed && viewed_processed &&
              ws.selection.analysis_object != AnalysisObject::Original)
                 ? ExportSource::Processed
                 : ExportSource::Original;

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
    const auto build = build_request(*this, ws, ws.record.source_path);
    if (!build.ready) {
        error_text = !build.validation_error.empty()
                         ? build.validation_error
                         : (!build.plan_error.empty() ? build.plan_error : build.overwrite_warning);
        return;
    }
    const auto source_path = ws.record.source_path;
    auto outcome = std::make_shared<ExportResult>();
    auto* app_ptr = &app;
    const bool processed = source == ExportSource::Processed;
    ExportCompletionMeta meta;
    meta.processed = processed;
    meta.targets = build.targets;
    meta.selected_source_channels = build.selected.source_channels;
    if (processed) {
        meta.writer = build.processing_options->waveform->writer;
        meta.directory = build.processing_options->waveform->output;
    } else {
        meta.writer = build.original_options.writer;
        meta.directory = build.original_options.output;
    }

    busy = true;
    has_result = false;
    error_text.clear();
    result_message = processed
                         ? std::string{tr("正在导出 ")} +
                               std::to_string(build.preview.size()) +
                               tr(" 个目标（处理后数据）…")
                         : std::string{tr("正在导出 ")} +
                               std::to_string(build.selected.source_channels.size()) +
                               tr(" 个通道（原始数据）…");
    const auto completion = [this, app_ptr, outcome, meta] {
        if (!open)
            return;
        busy = false;
        if (!app_ptr->task_error.empty()) {
            error_text = tr("导出失败：") + app_ptr->task_error;
            result_message = tr("导出失败");
            return;
        }
        has_result = true;
        result = *outcome;
        const bool failed = has_errors(result.diagnostics);
        result_message = failed
                             ? std::string{tr("导出未完成 · 已写出 ")} +
                                   std::to_string(result.written.size()) + tr(" 个文件")
                             : std::string{tr("已导出 ")} +
                                   std::to_string(result.written.size()) + tr(" 个文件");
        if (result.written.empty())
            result_message = tr("导出未写出任何文件");
        if (!meta.processed) {
            std::vector<std::size_t> exported;
            for (std::size_t i = 0; i < meta.targets.size() &&
                                    i < meta.selected_source_channels.size();
                 ++i) {
                if (std::ranges::find(result.written, meta.targets[i]) != result.written.end())
                    exported.push_back(meta.selected_source_channels[i]);
            }
            app_ptr->workspace.mark_exported(exported);
        }
        if (app_ptr->settings.remember_directories) {
            // 最近输出目录取实际写出目标的父目录，而不是该目录的上一级。
            if (!result.written.empty()) {
                const auto parent = result.written.front().parent_path();
                app_ptr->settings.last_output_dir =
                    path_to_utf8(parent.empty() ? std::filesystem::path{"."} : parent);
            }
        }
        if (app_ptr->settings.remember_export_settings) {
            app_ptr->settings.export_format = meta.writer.format;
            app_ptr->settings.export_unit = meta.writer.output_unit;
        }
        std::string status = result_message;
        if (!result.written.empty())
            status += tr("：") + path_to_utf8(result.written.front());
        app_ptr->set_status(status);
    };

    bool started = false;
    if (processed) {
        const auto result_snapshot = ws.processing.results;
        const auto recipe_snapshot = ws.processing.results_recipe;
        FileData source_attrs;
        source_attrs.attributes = ws.record.record->data.attributes;
        const auto options = *build.processing_options;
        started = app.start_task(
            TaskKind::Export, result_message,
            [result_snapshot, recipe_snapshot, source_attrs, source_path, options,
             outcome](std::stop_token) {
                *outcome = export_processing_result(result_snapshot, recipe_snapshot, source_attrs,
                                                    source_path, options);
            },
            completion);
    } else {
        const auto snapshot = ws.record.record;
        const auto options = build.original_options;
        started = app.start_task(
            TaskKind::Export, result_message,
            [snapshot, source_path, options, outcome](std::stop_token) {
                *outcome = export_file(snapshot->data, source_path, options);
            },
            completion);
    }
    if (!started) {
        busy = false;
        error_text = tr("当前已有任务正在执行，请稍后再导出。");
    }
}

void ExportDialogState::draw(App& app) {
    const std::string popup_id = std::string{tr("导出波形")} + "###gmtools_export_modal";
    const char* export_popup_id = popup_id.c_str();
    if (!open) {
        if (ImGui::IsPopupOpen(export_popup_id)) {
            if (ImGui::BeginPopupModal(export_popup_id, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
        }
        return;
    }
    if (!ImGui::IsPopupOpen(export_popup_id))
        ImGui::OpenPopup(export_popup_id);
    if (!begin_modal(export_popup_id, ImVec2(960.0f, 820.0f), ImVec2(660.0f, 500.0f)))
        return;

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !busy) {
        close_dialog();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    auto& ws = app.workspace;
    if (!ws.record.valid()) {
        muted_text(tr("当前没有可导出的记录。"));
        if (primary_button(tr("关闭"), ImVec2(100.0f, 0.0f)) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            close_dialog();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
        return;
    }
    const auto& data = ws.record.record->data;
    if (channels.size() != data.traces.size())
        channels.resize(data.traces.size(), false);

    ImGui::TextColored(accent_color(), "%s", tr("导出波形"));
    ImGui::SameLine();
    const std::string source_name = path_to_utf8(ws.record.source_path.filename());
    truncated_text("##export_file", source_name, path_to_utf8(ws.record.source_path),
                   ImGui::GetContentRegionAvail().x * 0.45f);
    ImGui::SameLine();
    muted_text(source == ExportSource::Original
                   ? tr("每个通道独立写出的原始数据")
                   : tr("每个通道独立写出的有效处理后数据"));
    ImGui::Separator();

    bool start_clicked = false;
    bool close_clicked = false;
    ExportRequestBuild build;
    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 8.0f;
    ImGui::BeginChild("##export_body", ImVec2(0.0f, -footer_height), false);
    ImGui::BeginDisabled(busy);

    const bool any_processed = ws.processing.has_results() &&
                               ws.processing.results_recipe_version ==
                                   ws.processing.recipe_version;
    ImGui::TextUnformatted(tr("数据来源"));
    ImGui::SameLine(150.0f);
    if (ImGui::RadioButton((std::string{tr("原始数据")} + "##export_source_original").c_str(),
                           source == ExportSource::Original)) {
        if (source != ExportSource::Original) {
            source = ExportSource::Original;
            has_result = false;
            error_text.clear();
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!any_processed);
    if (ImGui::RadioButton((std::string{tr("处理后数据")} + "##export_source_processed").c_str(),
                           source == ExportSource::Processed)) {
        if (source != ExportSource::Processed) {
            source = ExportSource::Processed;
            has_result = false;
            error_text.clear();
        }
    }
    ImGui::EndDisabled();
    tooltip_if_hovered(any_processed
                           ? tr("处理后的每个通道独立写出，并可按需附加处理历史侧车与执行报告；"
                                "不会与原始数据混写在同一文件。")
                           : tr("当前没有与配方/源数据一致的有效处理后结果；请先完成信号处理。"));
    ImGui::SameLine();
    muted_text(source == ExportSource::Original
                   ? tr("原始与处理后波形始终分文件、分次导出。")
                   : tr("仅使用当前有效处理结果；缺少结果的通道会被拒绝。"));
    ImGui::Spacing();

    ImGui::SeparatorText(tr("转换预设（仅应用输出）"));
    if (preset_choice < 0 || preset_choice > static_cast<int>(presets.size()))
        preset_choice = 0;
    ImGui::TextUnformatted(tr("仅应用输出预设"));
    ImGui::SameLine(150.0f);
    ImGui::SetNextItemWidth(300.0f);
    const std::string preset_preview =
        preset_choice > 0 && preset_choice <= static_cast<int>(presets.size())
            ? presets[static_cast<std::size_t>(preset_choice - 1)].name +
                  (presets[static_cast<std::size_t>(preset_choice - 1)].valid
                       ? ""
                       : tr("（无法加载）"))
            : std::string{tr("选择输出预设…")};
    if (ImGui::BeginCombo("##export_preset_select", preset_preview.c_str())) {
        if (ImGui::Selectable(tr("（不应用预设）"), preset_choice == 0))
            preset_choice = 0;
        for (std::size_t i = 0; i < presets.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            const auto& entry = presets[i];
            const std::string label = entry.name + (entry.valid ? "" : tr("（无法加载）"));
            const bool selected = preset_choice == static_cast<int>(i) + 1;
            if (ImGui::Selectable(label.c_str(), selected))
                preset_choice = static_cast<int>(i) + 1;
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s\n%s", entry.summary.c_str(), path_to_utf8(entry.path).c_str());
            if (selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    const bool can_apply_preset =
        preset_choice > 0 && preset_choice <= static_cast<int>(presets.size()) &&
        presets[static_cast<std::size_t>(preset_choice - 1)].valid;
    ImGui::BeginDisabled(!can_apply_preset);
    if (ImGui::Button(tr("仅应用输出"))) {
        const auto& entry = presets[static_cast<std::size_t>(preset_choice - 1)];
        std::string preset_error;
        if (!apply_output_preset(*this, entry.preset, preset_error)) {
            error_text = tr("无法仅应用输出预设：") + preset_error;
            preset_message.clear();
        } else {
            error_text.clear();
            preset_message = tr("已仅应用输出预设：") + entry.name +
                             tr("（未修改当前记录、导出通道或数据来源）");
            app.set_status(std::string{tr("已仅应用转换预设“")} + entry.name +
                           tr("”的输出配置；当前记录、通道选择与数据来源未改变"));
        }
    }
    ImGui::EndDisabled();
    tooltip_if_hovered(tr("只应用预设的输出格式、单位与 Writer 选项；不重新解析、不改导出通道/数据来源，不使分析结果失效。"));
    if (!preset_message.empty())
        muted_text(preset_message);
    ImGui::PushTextWrapPos(0.0f);
    muted_text(tr("仅应用输出不会应用预设的 ReadOptions 或 ChannelSelection，也不会改变当前导出通道选择、数据来源、目录与覆盖授权。"));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    ImGui::SeparatorText(tr("导出通道"));
    auto selected = selected_channels(*this);
    muted_text(std::string{tr("已选择 ")} + std::to_string(selected.size()) + " / " +
               std::to_string(data.traces.size()) +
               tr(" 个通道；本窗口选择独立于主界面处理勾选，不改变处理范围。"));
    if (ImGui::SmallButton(tr("当前通道"))) {
        std::fill(channels.begin(), channels.end(), false);
        if (ws.selection.view_channel < channels.size())
            channels[ws.selection.view_channel] = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(tr("主界面已勾选"))) {
        channels = ws.selection.processing_selected;
        channels.resize(data.traces.size(), false);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(tr("全部通道")))
        std::fill(channels.begin(), channels.end(), true);
    if (source == ExportSource::Processed) {
        ImGui::SameLine();
        if (ImGui::SmallButton(tr("仅有有效结果"))) {
            channels.resize(data.traces.size(), false);
            for (std::size_t i = 0; i < channels.size(); ++i)
                channels[i] = valid_processed(ws, i) != nullptr;
        }
    }
    ImGui::BeginChild("##export_channels", ImVec2(0.0f, 140.0f), ImGuiChildFlags_Borders);
    for (std::size_t i = 0; i < data.traces.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        bool checked = channels[i];
        const std::string title = trace_title(data.traces[i], i + 1);
        if (ImGui::Checkbox(title.c_str(), &checked))
            channels[i] = checked;
        ImGui::SameLine();
        if (source == ExportSource::Processed) {
            if (const auto* processed = valid_processed(ws, i)) {
                muted_text(channel_meta_line(processed->trace));
            } else {
                ImGui::TextColored(warning_color(), "%s", tr("缺少有效处理后结果，请重新处理"));
            }
        } else {
            muted_text(channel_meta_line(data.traces[i]));
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", title.c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();
    selected = selected_channels(*this);
    const auto selected_traces = collect_selected(*this, ws);

    ImGui::SeparatorText(tr("输出格式"));
    const std::string current_format = format_text(format);
    if (ImGui::BeginCombo("##export_format", current_format.c_str())) {
        for (const auto& info : formats()) {
            if (!info.writable)
                continue;
            ImGui::PushID(static_cast<int>(info.id));
            std::string label = format_text(info.id);
            if (std::string_view{info.notes}.starts_with("experimental:"))
                label += tr(" · 实验性");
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

    ImGui::TextUnformatted(tr("输出单位"));
    ImGui::SameLine(150.0f);
    if (const auto forced = peer_unit(format)) {
        ImGui::TextDisabled(tr("%s（由格式固定）"), std::string{name(*forced)}.c_str());
    } else if (format == FormatId::Sac && sac_standard_units) {
        ImGui::TextDisabled("%s", tr("标准纳米单位（按各通道物理量）"));
    } else {
        const auto choices = common_output_units(selected_traces.traces);
        if (output_unit && std::ranges::find(choices, *output_unit) == choices.end())
            output_unit.reset();
        const std::string current_unit =
            output_unit ? std::string{name(*output_unit)} : std::string{tr("保持原单位")};
        ImGui::BeginDisabled(choices.empty());
        ImGui::SetNextItemWidth(260.0f);
        if (ImGui::BeginCombo("##export_unit", current_unit.c_str())) {
            if (ImGui::Selectable(tr("保持原单位"), !output_unit))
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
        tooltip_if_hovered(tr("只有所有已选可用通道具有同一已知物理量时才可选择共同输出单位；否则保持各通道原单位。"));
    }

    ImGui::SeparatorText(tr("Writer 选项"));
    {
        WriteOptions writer_view = export_writer_view(*this);
        if (draw_writer_specific_options(writer_view))
            sync_export_writer_view(*this, writer_view);
    }

    if (source == ExportSource::Processed) {
        ImGui::SeparatorText(tr("处理历史与执行报告"));
        ImGui::Checkbox((std::string{tr("为每个波形写出处理历史侧车（.processing.json）")} +
                         "##export_sidecar").c_str(),
                        &history_sidecar);
        tooltip_if_hovered(tr("侧车记录实际执行配方的展开步骤、处理历史、来源、输出元数据与单位换算；"
                              "默认写出，随对应波形文件一同发布。"));
        ImGui::SameLine();
        ImGui::Checkbox((std::string{tr("写出处理执行报告")} + "##export_report").c_str(),
                        &execution_report);
        tooltip_if_hovered(tr("可选 JSON 报告，包含实际配方、全部当前有效结果通道、执行历史、偏移/重采样信息和诊断。"));
        if (execution_report) {
            const auto report = report_path_for(*this, ws);
            muted_text(report ? tr("报告目标：") + path_to_utf8(report->filename())
                              : std::string{tr("请先填写输出目录以确定报告文件名。")});
        }
        const bool writer_keeps_history =
            is_generic_text(format) && text_header_mode == 3;
        if (!history_sidecar && !writer_keeps_history) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(warning_color(),
                               "%s",
                               tr("当前 Writer 选项不会完整保存处理历史；建议启用侧车或选择“波形元数据”表头。"));
            ImGui::PopTextWrapPos();
        }
    }

    ImGui::SeparatorText(tr("输出位置"));
    ImGui::TextUnformatted(tr("目录"));
    ImGui::SameLine(150.0f);
    ImGui::SetNextItemWidth(-110.0f);
    ImGui::InputTextWithHint("##export_directory", tr("选择或输入输出目录"), &output_directory);
    ImGui::SameLine();
    if (ImGui::Button(tr("选择目录…"))) {
        std::string start = trim(output_directory);
        if (start.empty() && app.settings.remember_directories)
            start = app.settings.last_output_dir;
        const auto picked = pick_folder_dialog(start);
        if (!picked.error.empty())
            error_text = tr("选择目录失败：") + picked.error;
        else if (picked.path) {
            error_text.clear();
            output_directory = path_to_utf8(*picked.path);
        }
    }
    ImGui::Checkbox((std::string{tr("允许覆盖已存在的目标文件")} + "##export_overwrite").c_str(),
                    &overwrite);
    tooltip_if_hovered(tr("默认不授权覆盖；该授权只属于当前导出窗口，新文件或重新解析后重置。源文件始终不会被覆盖。"));

    ImGui::SeparatorText(tr("输出预览"));
    build = build_request(*this, ws, ws.record.source_path);
    if (!build.validation_error.empty()) {
        ImGui::TextColored(warning_color(), "%s", build.validation_error.c_str());
    } else if (!build.plan_error.empty()) {
        ImGui::TextColored(error_color(), "%s", build.plan_error.c_str());
    } else if (!build.preview.empty()) {
        ImGui::TextUnformatted(tr("将写出以下文件："));
        ImGui::BeginChild("##export_preview", ImVec2(0.0f, 86.0f), ImGuiChildFlags_Borders);
        for (const auto& item : build.preview) {
            const std::string filename = path_to_utf8(item.target.filename());
            const std::string full = path_to_utf8(item.target);
            ImGui::Bullet();
            ImGui::SameLine();
            truncated_text("##target", filename, item.label + "\n" + full,
                           std::max(120.0f, ImGui::GetContentRegionAvail().x - 170.0f));
            ImGui::SameLine();
            ImGui::TextColored(item.exists ? warning_color() : success_color(), "%s",
                               item.exists ? tr("已存在，需授权覆盖") : tr("新文件"));
        }
        ImGui::EndChild();
        if (!build.overwrite_warning.empty())
            ImGui::TextColored(warning_color(), "%s", build.overwrite_warning.c_str());
    }
    if (!build.warnings.empty())
        wrapped_text(tr("说明：") + build.warnings);
    if (!build.unit_warning.empty())
        muted_text(build.unit_warning);

    if (busy) {
        ImGui::Spacing();
        ImGui::TextColored(accent_color(), "%s", result_message.c_str());
    } else if (has_result) {
        ImGui::SeparatorText(tr("导出结果"));
        ImGui::TextColored(has_errors(result.diagnostics) ? error_color() : success_color(), "%s",
                           result_message.c_str());
        std::string written_text;
        for (const auto& path : result.written) {
            if (!written_text.empty())
                written_text += '\n';
            written_text += path_to_utf8(path);
        }
        text_panel("##export_written", written_text, ImVec2(0.0f, 70.0f), false,
                   tr("（没有文件被写出）"));
        if (!result.diagnostics.empty())
            text_panel("##export_diagnostics", diagnostic_text(result.diagnostics),
                       ImVec2(0.0f, 70.0f), true, tr("（无诊断）"));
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
    if (ImGui::Button(has_result ? tr("关闭") : tr("取消"), ImVec2(button_width, 0.0f)))
        close_clicked = true;
    ImGui::SameLine();
    const bool can_execute = build.ready && !busy;
    ImGui::BeginDisabled(!can_execute);
    if (primary_button(tr("开始导出"), ImVec2(button_width, 0.0f)))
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

}  // namespace gmtools::imgui
