#include "workspace/workspace.hpp"

#include "common/format.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace gmtools::imgui {
namespace {

constexpr const char* kDescriptiveAttributes[] = {
    "station.network", "station.code", "station.location", "channel.code",
    "channel.source_id", "source.name", "source.original_name",
};

void sync_descriptive_trace(Trace& target, const Trace& source) {
    target.name = source.name;
    for (const auto* key : kDescriptiveAttributes) {
        const auto found = source.attributes.find(key);
        if (found == source.attributes.end())
            target.attributes.erase(key);
        else
            target.attributes[key] = found->second;
    }
}

std::uint64_t next_version(std::uint64_t value) {
    ++value;
    return value == 0 ? 1 : value;
}

bool has_crop_step(const ProcessingTrace& trace) {
    return std::ranges::any_of(trace.steps, [](const ProcessingStepRecord& step) {
        return step.operation == "crop";
    });
}

bool same_spectrum_options(const SpectrumOptions& left, const SpectrumOptions& right) {
    return left.kind == right.kind && left.window == right.window &&
           left.remove_mean == right.remove_mean && left.welch == right.welch &&
           left.nfft == right.nfft && left.segment_length == right.segment_length &&
           left.overlap_fraction == right.overlap_fraction &&
           left.fft_length == right.fft_length;
}

bool same_response_options(const ResponseSpectrumOptions& left,
                           const ResponseSpectrumOptions& right) {
    return left.damping_ratio == right.damping_ratio &&
           left.period_min_seconds == right.period_min_seconds &&
           left.period_max_seconds == right.period_max_seconds &&
           left.period_step_seconds == right.period_step_seconds;
}

}  // namespace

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

bool ProcessingState::has_result(std::size_t channel) const {
    return result_for(channel) != nullptr;
}

const ProcessingTrace* ProcessingState::result_for(std::size_t channel) const {
    const auto wanted = channel + 1;
    for (const auto& trace : results.traces)
        if (trace.source_channel == wanted)
            return &trace;
    return nullptr;
}

bool AnalysisState::has_results() const {
    for (const auto& slots : spectrum_slots)
        for (const auto& slot : slots)
            if (slot.status == AnalysisSlotStatus::Valid)
                return true;
    for (const auto& slots : response_slots)
        for (const auto& slot : slots)
            if (slot.status == AnalysisSlotStatus::Valid)
                return true;
    for (const auto& slots : ground_motion_slots)
        for (const auto& slot : slots)
            if (slot.status == AnalysisSlotStatus::Valid)
                return true;
    return false;
}

AnalysisSlot<Spectrum, SpectrumOptions>& AnalysisState::spectrum_slot(std::size_t channel,
                                                                     AnalysisSource source) {
    return spectrum_slots.at(channel).at(index(source));
}

const AnalysisSlot<Spectrum, SpectrumOptions>& AnalysisState::spectrum_slot(
    std::size_t channel, AnalysisSource source) const {
    return spectrum_slots.at(channel).at(index(source));
}

AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>& AnalysisState::response_slot(
    std::size_t channel, AnalysisSource source) {
    return response_slots.at(channel).at(index(source));
}

const AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>& AnalysisState::response_slot(
    std::size_t channel, AnalysisSource source) const {
    return response_slots.at(channel).at(index(source));
}

GroundMotionSlot& AnalysisState::ground_motion_slot(std::size_t channel, AnalysisSource source) {
    return ground_motion_slots.at(channel).at(index(source));
}

const GroundMotionSlot& AnalysisState::ground_motion_slot(std::size_t channel,
                                                          AnalysisSource source) const {
    return ground_motion_slots.at(channel).at(index(source));
}

void AnalysisState::reset_for_channels(std::size_t count) {
    spectrum_slots.clear();
    response_slots.clear();
    ground_motion_slots.clear();
    spectrum_slots.resize(count);
    response_slots.resize(count);
    ground_motion_slots.resize(count);
}

void AnalysisState::invalidate_all() {
    invalidate_spectrum_results();
    invalidate_response_results();
    invalidate_ground_motion_results();
}

void AnalysisState::invalidate_channel(std::size_t channel) {
    invalidate_channel_source(channel, AnalysisSource::Original);
    invalidate_channel_source(channel, AnalysisSource::Processed);
}

void AnalysisState::invalidate_channel_source(std::size_t channel, AnalysisSource source) {
    if (channel >= spectrum_slots.size())
        return;
    const auto source_index = index(source);
    spectrum_slots[channel][source_index] = AnalysisSlot<Spectrum, SpectrumOptions>{};
    response_slots[channel][source_index] =
        AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
    ground_motion_slots[channel][source_index] = GroundMotionSlot{};
}

void AnalysisState::invalidate_source_all(AnalysisSource source) {
    const auto source_index = index(source);
    for (auto& slots : spectrum_slots)
        slots[source_index] = AnalysisSlot<Spectrum, SpectrumOptions>{};
    for (auto& slots : response_slots)
        slots[source_index] = AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
    for (auto& slots : ground_motion_slots)
        slots[source_index] = GroundMotionSlot{};
}

void AnalysisState::invalidate_spectrum_results() {
    for (auto& slots : spectrum_slots)
        for (auto& slot : slots)
            slot = AnalysisSlot<Spectrum, SpectrumOptions>{};
}

void AnalysisState::invalidate_response_results() {
    for (auto& slots : response_slots)
        for (auto& slot : slots)
            slot = AnalysisSlot<ResponseSpectrum, ResponseSpectrumOptions>{};
}

void AnalysisState::invalidate_ground_motion_results() {
    for (auto& slots : ground_motion_slots)
        for (auto& slot : slots)
            slot = GroundMotionSlot{};
}

void AnalysisState::invalidate_ground_motion_source(AnalysisSource source) {
    const auto source_index = index(source);
    for (auto& slots : ground_motion_slots)
        slots[source_index] = GroundMotionSlot{};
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
    // 新记录/重新解析：清除旧数据及全部旧结果，但不把已配置的处理配方当作旧结果丢弃。
    // 配方是否立即重新执行由自动更新设置和调度器决定。
    ProcessingRecipe preserved_recipe = std::move(processing.recipe);
    const auto preserved_recipe_version = processing.recipe_version;
    const bool preserved_auto_update = processing.auto_update;

    record.source_path = std::move(path);
    record.input = std::move(input);
    record.read_options = std::move(options);
    record.record = std::move(result);
    record.import_method = std::move(import_method);
    record.generation = next_version(record.generation);
    record.version = next_version(record.version);
    const auto count = record.channel_count();
    record.channel_versions.assign(count, 1);
    record.unexported_edits.assign(count, false);

    selection.processing_selected.assign(count, true);
    selection.view_channel = 0;
    selection.analysis_object = AnalysisObject::Original;

    processing = ProcessingState{};
    processing.recipe = std::move(preserved_recipe);
    processing.recipe_version = preserved_recipe_version;
    processing.auto_update = preserved_auto_update;
    processing.channel_result_versions.assign(count, 0);
    processing.result_source_versions.assign(count, 0);

    analysis = AnalysisState{};
    analysis.reset_for_channels(count);
    // 沿用旧 Qt 可见默认：单边幅值谱、矩形窗、不去均值；PSD 在页面切换时
    // 再应用 Hann + 去均值 + Welch 分段默认。反应谱默认 Sa、0–5 s、0.02 s。
    analysis.spectrum_options.kind = SpectrumKind::Amplitude;
    analysis.spectrum_options.window = WindowType::Rectangular;
    analysis.spectrum_options.welch = false;
    analysis.spectrum_options.remove_mean = false;
    analysis.response_options = ResponseSpectrumOptions{};
    analysis.response_component = ResponseSpectrumComponent::Sa;
    analysis.integration_scheme = IntegrationScheme::None;

    plot = PlotState{};
    reset_plot_view();
}

void Workspace::mark_channel_edited(std::size_t channel, bool semantic) {
    if (!record.record || channel >= record.record->data.traces.size())
        return;
    if (record.unexported_edits.size() != record.record->data.traces.size())
        record.unexported_edits.resize(record.record->data.traces.size(), false);
    record.unexported_edits[channel] = true;
    if (semantic) {
        record.version = next_version(record.version);
        if (channel < record.channel_versions.size())
            record.channel_versions[channel] = next_version(record.channel_versions[channel]);
        processing.last_run = ProcessRunInfo{};
        invalidate_processing_channel(channel);
        analysis.invalidate_channel(channel);
        plot.cache.valid = false;
        plot.reset_y = true;
        plot.processed.cache.valid = false;
        plot.processed.reset_y = true;
        plot.compare_original.cache.valid = false;
        plot.compare_original.reset_y = true;
        plot.compare_processed.cache.valid = false;
        plot.compare_processed.reset_y = true;
    } else {
        // 描述性修改不重算数值，只同步到处理后结果的展示/导出元数据。
        sync_descriptive_metadata(channel);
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
    plot.processed = TimePlotView{};
    plot.compare_original = TimePlotView{};
    plot.compare_processed = TimePlotView{};
    plot.compare_linked = false;
    plot.compare_overlay = false;
    const auto* trace = viewed_trace();
    if (!trace) {
        plot.initialized = false;
        return;
    }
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

void Workspace::mark_recipe_changed() {
    processing.recipe_version = next_version(processing.recipe_version);
    const auto count = record.channel_count();
    if (processing.channel_result_versions.size() != count)
        processing.channel_result_versions.resize(count, 0);
    for (auto& version : processing.channel_result_versions)
        version = next_version(version);
    processing.result_source_versions.assign(count, 0);
    processing.results = FileProcessingResult{};
    processing.results_recipe = ProcessingRecipe{};
    processing.results_recipe_version = 0;
    processing.results_generation = 0;
    processing.result_version = next_version(processing.result_version);
    processing.last_run = ProcessRunInfo{};
    analysis.invalidate_source_all(AnalysisSource::Processed);
    plot.processed.cache.valid = false;
    plot.processed.reset_y = true;
    plot.compare_processed.cache.valid = false;
    plot.compare_processed.reset_y = true;
}

void Workspace::invalidate_processing_channel(std::size_t channel) {
    auto& results = processing.results;
    const auto wanted = channel + 1;
    const auto found = std::ranges::find(results.channels, wanted);
    if (found == results.channels.end())
        return;
    const auto index = static_cast<std::size_t>(found - results.channels.begin());
    if (index < results.traces.size())
        results.traces.erase(results.traces.begin() + static_cast<std::ptrdiff_t>(index));
    results.channels.erase(found);
    results.diagnostics.erase(
        std::remove_if(results.diagnostics.begin(), results.diagnostics.end(),
                       [wanted](const Diagnostic& diagnostic) {
                           return diagnostic.channel == wanted;
                       }),
        results.diagnostics.end());
    if (results.channels.empty() || results.traces.empty()) {
        results = FileProcessingResult{};
        processing.results_recipe = ProcessingRecipe{};
        processing.results_recipe_version = 0;
        processing.results_generation = 0;
    }
    if (processing.channel_result_versions.size() <= channel)
        processing.channel_result_versions.resize(channel + 1, 0);
    if (processing.result_source_versions.size() <= channel)
        processing.result_source_versions.resize(channel + 1, 0);
    processing.result_source_versions[channel] = 0;
    processing.channel_result_versions[channel] =
        next_version(processing.channel_result_versions[channel]);
    processing.result_version = next_version(processing.result_version);
    analysis.invalidate_channel_source(channel, AnalysisSource::Processed);
    plot.processed.cache.valid = false;
    plot.processed.reset_y = true;
    plot.compare_processed.cache.valid = false;
    plot.compare_processed.reset_y = true;
}

bool Workspace::publish_processing_result(const FileProcessingResult& result,
                                          const ProcessingRecipe& recipe,
                                          std::uint64_t recipe_version,
                                          const std::vector<std::uint64_t>& channel_versions,
                                          std::uint64_t generation) {
    if (!record.record || generation != record.generation ||
        recipe_version != processing.recipe_version ||
        result.state != gmtools::ProcessingState::Succeeded || result.channels.empty() ||
        result.channels.size() != result.traces.size())
        return false;
    for (std::size_t i = 0; i < result.channels.size(); ++i) {
        const auto channel = result.channels[i];
        if (channel == 0 || channel > record.channel_count() ||
            result.traces[i].source_channel != channel ||
            channel > channel_versions.size() ||
            channel_versions[channel - 1] != record.channel_versions[channel - 1])
            return false;
    }

    auto& aggregate = processing.results;
    if (processing.results_recipe_version != 0 &&
        processing.results_recipe_version != recipe_version) {
        aggregate = FileProcessingResult{};
        processing.results_recipe = ProcessingRecipe{};
        processing.results_recipe_version = 0;
    }

    // 仅更新本次请求的通道；其他仍与当前源数据和配方一致的结果继续保留。
    for (std::size_t i = 0; i < result.channels.size(); ++i) {
        const auto channel = result.channels[i];
        auto found = std::lower_bound(aggregate.channels.begin(), aggregate.channels.end(), channel);
        const auto position = static_cast<std::size_t>(found - aggregate.channels.begin());
        if (found != aggregate.channels.end() && *found == channel) {
            aggregate.traces[position] = result.traces[i];
        } else {
            aggregate.channels.insert(found, channel);
            aggregate.traces.insert(aggregate.traces.begin() + static_cast<std::ptrdiff_t>(position),
                                    result.traces[i]);
        }
    }
    aggregate.diagnostics.erase(
        std::remove_if(aggregate.diagnostics.begin(), aggregate.diagnostics.end(),
                       [&](const Diagnostic& diagnostic) {
                           if (diagnostic.channel == 0)
                               return true;
                           return std::ranges::find(result.channels, diagnostic.channel) !=
                                  result.channels.end();
                       }),
        aggregate.diagnostics.end());
    aggregate.diagnostics.insert(aggregate.diagnostics.end(), result.diagnostics.begin(),
                                 result.diagnostics.end());
    aggregate.state = gmtools::ProcessingState::Succeeded;
    processing.results_recipe = recipe;
    processing.results_recipe_version = recipe_version;
    processing.results_generation = generation;
    if (processing.channel_result_versions.size() < record.channel_count())
        processing.channel_result_versions.resize(record.channel_count(), 0);
    if (processing.result_source_versions.size() < record.channel_count())
        processing.result_source_versions.resize(record.channel_count(), 0);
    for (const auto channel : result.channels) {
        processing.channel_result_versions[channel - 1] =
            next_version(processing.channel_result_versions[channel - 1]);
        processing.result_source_versions[channel - 1] = channel_versions[channel - 1];
        analysis.invalidate_channel_source(channel - 1, AnalysisSource::Processed);
    }
    processing.result_version = next_version(processing.result_version);
    processing.last_run.state = gmtools::ProcessingState::Succeeded;
    processing.last_run.diagnostics = result.diagnostics;
    processing.last_run.channels = result.channels;
    processing.last_run.recipe_version = recipe_version;
    processing.last_run.attempted = true;
    plot.processed.cache.valid = false;
    plot.processed.reset_y = true;
    plot.compare_processed.cache.valid = false;
    plot.compare_processed.reset_y = true;
    return true;
}

void Workspace::record_processing_failure(gmtools::ProcessingState state, const Diagnostics& diagnostics,
                                          const std::vector<std::size_t>& channels,
                                          std::uint64_t recipe_version) {
    processing.last_run.state = state;
    processing.last_run.diagnostics = diagnostics;
    processing.last_run.channels = channels;
    processing.last_run.recipe_version = recipe_version;
    processing.last_run.attempted = true;
}

void Workspace::sync_descriptive_metadata(std::size_t channel) {
    auto* result = const_cast<ProcessingTrace*>(processing.result_for(channel));
    if (!result)
        return;
    if (const auto* source = trace_at(channel))
        sync_descriptive_trace(result->trace, *source);
}

bool Workspace::processing_result_valid(std::size_t channel) const {
    if (!record.record || channel >= record.channel_count() ||
        channel >= record.channel_versions.size() ||
        channel >= processing.result_source_versions.size())
        return false;
    return processing.results_recipe_version == processing.recipe_version &&
           processing.results_generation == record.generation &&
           processing.result_source_versions[channel] == record.channel_versions[channel] &&
           processing.has_result(channel);
}

const Trace* Workspace::displayed_trace(AnalysisSource source) const {
    if (source == AnalysisSource::Original)
        return viewed_trace();
    if (!processing_result_valid(selection.view_channel))
        return nullptr;
    const auto* result = processing.result_for(selection.view_channel);
    return result ? &result->trace : nullptr;
}

std::optional<double> Workspace::processed_time_offset(std::size_t channel) const {
    if (!processed_alignment_known(channel))
        return std::nullopt;
    const auto* original = trace_at(channel);
    const auto* result = processing.result_for(channel);
    if (!original || !result)
        return std::nullopt;
    if (result->elapsed_offset_seconds)
        return result->elapsed_offset_seconds;
    if (result->sample_offset && original->dt_seconds)
        return static_cast<double>(*result->sample_offset) * *original->dt_seconds;
    if (result->trace.relative_start_seconds)
        return *result->trace.relative_start_seconds -
               original->relative_start_seconds.value_or(0.0);
    return 0.0;
}

bool Workspace::processed_alignment_known(std::size_t channel) const {
    const auto* original = trace_at(channel);
    const auto* result = processing.result_for(channel);
    if (!original || !result || !trace_uses_time(*original) || !trace_uses_time(result->trace))
        return false;
    if (!has_crop_step(*result))
        return true;
    if (result->elapsed_offset_seconds)
        return true;
    if (result->sample_offset)
        return true;
    return result->trace.relative_start_seconds.has_value();
}

AnalysisSlotStatus Workspace::spectrum_slot_status(std::size_t channel,
                                                   AnalysisSource source) const {
    if (channel >= analysis.spectrum_slots.size())
        return AnalysisSlotStatus::Empty;
    const auto& slot = analysis.spectrum_slot(channel, source);
    const auto slot_source = AnalysisState::index(source);
    if (slot_source == 0 && source != AnalysisSource::Original)
        return AnalysisSlotStatus::Empty;
    if (slot.status == AnalysisSlotStatus::Empty)
        return AnalysisSlotStatus::Empty;
    if (channel >= record.channel_versions.size() ||
        slot.channel_version != record.channel_versions[channel])
        return AnalysisSlotStatus::Empty;
    if (source == AnalysisSource::Processed) {
        if (!processing_result_valid(channel) ||
            slot.recipe_version != processing.recipe_version ||
            slot.result_version != processed_result_version(channel))
            return AnalysisSlotStatus::Empty;
    }
    if (!same_spectrum_options(slot.options, analysis.spectrum_options))
        return AnalysisSlotStatus::Empty;
    return slot.status;
}

AnalysisSlotStatus Workspace::response_slot_status(std::size_t channel,
                                                   AnalysisSource source) const {
    if (channel >= analysis.response_slots.size())
        return AnalysisSlotStatus::Empty;
    const auto& slot = analysis.response_slot(channel, source);
    if (slot.status == AnalysisSlotStatus::Empty)
        return AnalysisSlotStatus::Empty;
    if (channel >= record.channel_versions.size() ||
        slot.channel_version != record.channel_versions[channel])
        return AnalysisSlotStatus::Empty;
    if (source == AnalysisSource::Processed) {
        if (!processing_result_valid(channel) ||
            slot.recipe_version != processing.recipe_version ||
            slot.result_version != processed_result_version(channel))
            return AnalysisSlotStatus::Empty;
    }
    if (!same_response_options(slot.options, analysis.response_options))
        return AnalysisSlotStatus::Empty;
    return slot.status;
}

AnalysisSlotStatus Workspace::ground_motion_slot_status(std::size_t channel,
                                                        AnalysisSource source) const {
    if (channel >= analysis.ground_motion_slots.size())
        return AnalysisSlotStatus::Empty;
    const auto& slot = analysis.ground_motion_slot(channel, source);
    if (slot.status == AnalysisSlotStatus::Empty)
        return AnalysisSlotStatus::Empty;
    if (channel >= record.channel_versions.size() ||
        slot.channel_version != record.channel_versions[channel])
        return AnalysisSlotStatus::Empty;
    if (source == AnalysisSource::Processed) {
        if (!processing_result_valid(channel) ||
            slot.recipe_version != processing.recipe_version ||
            slot.result_version != processed_result_version(channel))
            return AnalysisSlotStatus::Empty;
    }
    if (slot.integration != analysis.integration_scheme)
        return AnalysisSlotStatus::Empty;
    return slot.status;
}

std::uint64_t Workspace::processed_result_version(std::size_t channel) const {
    return channel < processing.channel_result_versions.size()
               ? processing.channel_result_versions[channel]
               : 0;
}

void Workspace::set_analysis_object(AnalysisObject object) {
    selection.analysis_object = object;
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

}  // namespace gmtools::imgui
