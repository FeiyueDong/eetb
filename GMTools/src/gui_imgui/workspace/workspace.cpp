#include "workspace/workspace.hpp"

#include "common/format.hpp"

#include <algorithm>
#include <cmath>

namespace gmtools::imgui {

std::size_t RecordState::channel_count() const {
    return record ? record->data.traces.size() : 0;
}

bool RecordState::has_unexported_edits() const {
    return std::ranges::any_of(unexported_edits, [](bool edited) { return edited; });
}

std::size_t SelectionState::checked_count() const {
    return static_cast<std::size_t>(
        std::ranges::count(processing_selected, true));
}

void SelectionState::select_all(bool checked) {
    std::fill(processing_selected.begin(), processing_selected.end(), checked);
}

const Trace* Workspace::viewed_trace() const { return trace_at(selection.view_channel); }

Trace* Workspace::viewed_trace() { return trace_at(selection.view_channel); }

const Trace* Workspace::trace_at(std::size_t channel) const {
    if (!record.record || channel >= record.record->data.traces.size())
        return nullptr;
    return &record.record->data.traces[channel];
}

Trace* Workspace::trace_at(std::size_t channel) {
    if (!record.record || channel >= record.record->data.traces.size())
        return nullptr;
    return &record.record->data.traces[channel];
}

std::vector<std::size_t> Workspace::checked_channels() const {
    std::vector<std::size_t> result;
    for (std::size_t i = 0; i < selection.processing_selected.size(); ++i)
        if (selection.processing_selected[i])
            result.push_back(i + 1);
    return result;
}

void Workspace::set_view_channel(std::size_t channel) {
    const auto count = record.channel_count();
    if (count == 0 || channel >= count)
        return;
    if (selection.view_channel == channel)
        return;
    selection.view_channel = channel;
    reset_plot_view();
}

void Workspace::commit_import(std::filesystem::path path, std::shared_ptr<const InputFile> input,
                              ReadOptions options, std::shared_ptr<ReadResult> result,
                              std::string import_method) {
    record.source_path = std::move(path);
    record.input = std::move(input);
    record.read_options = std::move(options);
    record.record = std::move(result);
    record.import_method = std::move(import_method);
    ++record.version;
    if (record.version == 0)
        record.version = 1;
    const auto count = record.channel_count();
    record.channel_versions.assign(count, 1);
    record.unexported_edits.assign(count, false);
    selection.processing_selected.assign(count, true);
    selection.view_channel = 0;
    selection.analysis_object = AnalysisObject::Original;
    processing = ProcessingState{};
    analysis = AnalysisState{};
    reset_plot_view();
}

void Workspace::mark_channel_edited(std::size_t channel, bool semantic) {
    if (!record.record || channel >= record.record->data.traces.size())
        return;
    if (record.unexported_edits.size() != record.record->data.traces.size())
        record.unexported_edits.resize(record.record->data.traces.size(), false);
    record.unexported_edits[channel] = true;
    if (semantic) {
        // 保留旧结果供未来界面标记失效，但绝不允许继续作为当前有效结果。
        processing = ProcessingState{};
        analysis = AnalysisState{};
        ++record.version;
        if (record.version == 0)
            record.version = 1;
        if (channel < record.channel_versions.size()) {
            ++record.channel_versions[channel];
            if (record.channel_versions[channel] == 0)
                record.channel_versions[channel] = 1;
        }
        plot.cache.valid = false;
        plot.reset_y = true;
    }
}

void Workspace::mark_exported(const std::vector<std::size_t>& channels) {
    for (auto channel : channels) {
        if (channel >= 1 && channel - 1 < record.unexported_edits.size())
            record.unexported_edits[channel - 1] = false;
    }
}

void Workspace::reset_plot_view() {
    plot.cache.valid = false;
    plot.reset_y = true;
    plot.need_reset = true;
    const auto* trace = viewed_trace();
    if (!trace)
        return;
    const bool time_mode = trace_uses_time(*trace);
    double lower = 0.0;
    double upper = 1.0;
    trace_x_domain(*trace, time_mode, lower, upper);
    plot.x_axis = AxisView{};
    plot.x_axis.set_full(lower, upper);
    plot.time_mode = time_mode;
    plot.channel = selection.view_channel;
    plot.channel_version = record.channel_versions.empty()
                               ? 0
                               : record.channel_versions[selection.view_channel];
    plot.initialized = true;
}

void Workspace::sync_plot_state(bool force_reset) {
    const auto* trace = viewed_trace();
    if (!trace) {
        plot = PlotState{};
        return;
    }
    const auto version = record.channel_versions.empty()
                             ? 0
                             : record.channel_versions[selection.view_channel];
    const bool time_mode = trace_uses_time(*trace);
    if (force_reset || !plot.initialized || plot.channel != selection.view_channel ||
        plot.channel_version != version || plot.time_mode != time_mode) {
        reset_plot_view();
    }
}

QuickImportDecision assess_quick_import(const InputFile& input, const std::filesystem::path& path) {
    QuickImportDecision decision;
    decision.options = ReadOptions{};
    decision.options.extension_hint = path_to_utf8(path.extension());
    if (input.bytes.empty()) {
        decision.reason = "输入文件为空";
        return decision;
    }
    decision.result = std::make_shared<ReadResult>(read(input.bytes, decision.options));
    const auto& result = *decision.result;
    if (has_errors(input.diagnostics) || has_errors(result.diagnostics)) {
        decision.reason = "自动解析产生错误，需要配置导入";
        return decision;
    }
    if (result.data.traces.empty() || result.data.source_format == FormatId::Auto) {
        decision.reason = "未识别出可用通道";
        return decision;
    }
    if (!result.diagnostics.empty()) {
        decision.reason = "自动解析存在需要确认的诊断，进入配置导入";
        return decision;
    }
    for (const auto& trace : result.data.traces) {
        if (trace.samples.empty()) {
            decision.reason = "存在空通道";
            return decision;
        }
        if (!trace.dt_seconds || !std::isfinite(*trace.dt_seconds) || *trace.dt_seconds <= 0.0) {
            decision.reason = "采样间隔未知，需要配置导入";
            return decision;
        }
        if (trace.quantity == Quantity::Unknown || trace.unit == Unit::Unknown ||
            !compatible_quantity_unit(trace.quantity, trace.unit)) {
            decision.reason = "物理量或单位未知/不兼容，需要配置导入";
            return decision;
        }
    }
    if (is_generic_text(result.data.source_format)) {
        const auto text = text_view(input.bytes);
        if (!text || !text->starts_with("# GMTools waveform ")) {
            decision.reason = "通用文本布局或采样/单位信息需要确认，进入配置导入";
            return decision;
        }
    }
    decision.direct = true;
    decision.reason = "自动解析可靠，直接导入";
    return decision;
}

} // namespace gmtools::imgui
