#include "gmtools/processing.hpp"

#include "gmtools/gmtools.hpp"
#include "processing_detail.hpp"
#include "formats/text_provenance.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace gmtools {
namespace {

using json = nlohmann::json;

std::string operation_name(const ProcessingOperation& operation) {
    return std::visit(
        [](const auto& value) -> std::string {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, CropOptions>)
                return "crop";

            else if constexpr (std::is_same_v<T, DetrendOptions>)
                return "detrend";
            else if constexpr (std::is_same_v<T, ButterworthOptions>)
                return "filter";
            else if constexpr (std::is_same_v<T, IntegrationOptions>)
                return "integrate";
            else if constexpr (std::is_same_v<T, DifferentiationOptions>)
                return "differentiate";
            else if constexpr (std::is_same_v<T, ResampleOptions>)
                return "resample";
        },
        operation);
}

std::string implementation_name(const ProcessingOperation& operation) {
    return std::visit(
        [](const auto& value) -> std::string {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, ButterworthOptions>)
                return "butterworth_bilinear_v1";
            else if constexpr (std::is_same_v<T, ResampleOptions>)
                return "linear_v1";
            else if constexpr (std::is_same_v<T, DetrendOptions>)
                return value.order == 0 ? "constant_mean_v1" : "linear_least_squares_v1";
            else if constexpr (std::is_same_v<T, IntegrationOptions>)
                return "trapezoid_v1";
            else if constexpr (std::is_same_v<T, DifferentiationOptions>)
                return "central_difference_v1";
            else
                return "v1";
        },
        operation);
}

json trace_snapshot(const Trace& trace) {
    json snapshot = json::object();
    snapshot["samples"] = trace.samples.size();
    if (trace.dt_seconds)
        snapshot["dt"] = *trace.dt_seconds;
    snapshot["quantity"] = std::string(name(trace.quantity));
    snapshot["unit"] = std::string(name(trace.unit));
    if (trace.relative_start_seconds) {
        snapshot["relative_start"] = *trace.relative_start_seconds;
        if (trace.attributes.contains("processing.derived_relative_start"))
            snapshot["relative_start_from_samples"] = true;
    }
    if (trace.start_time)
        snapshot["start_utc"] = timestamp(*trace.start_time);
    return snapshot;
}

Diagnostic make_diagnostic(Severity severity, std::string message, std::size_t channel) {
    return {severity, "processing", std::move(message), 0, 0, channel};
}

}  // namespace


std::string_view name(FilterMode mode) {
    switch (mode) {
    case FilterMode::LowPass: return "lowpass";
    case FilterMode::HighPass: return "highpass";
    case FilterMode::BandPass: return "bandpass";
    case FilterMode::BandStop: return "bandstop";
    }
    return "bandpass";
}

std::string_view name(ResampleMethod method) {
    switch (method) {
    case ResampleMethod::LinearV1: return "linear_v1";
    }
    return "linear_v1";
}

std::optional<FilterMode> filter_mode_from_name(std::string_view text) {
    if (text == "lowpass")
        return FilterMode::LowPass;
    if (text == "highpass")
        return FilterMode::HighPass;
    if (text == "bandpass")
        return FilterMode::BandPass;
    if (text == "bandstop")
        return FilterMode::BandStop;
    return std::nullopt;
}

std::optional<ResampleMethod> resample_method_from_name(std::string_view text) {
    if (text == "linear_v1")
        return ResampleMethod::LinearV1;
    return std::nullopt;
}

ProcessingResult process_trace(const Trace& source, std::size_t source_channel, const ProcessingRecipe& recipe,
                               const std::function<bool()>& stop) {
    ProcessingResult result;
    result.state = ProcessingState::Succeeded;

    if (source.samples.empty()) {
        result.state = ProcessingState::Failed;
        result.diagnostics.push_back(make_diagnostic(Severity::Error, "the channel has no samples", source_channel));
        return result;
    }

    if ((source.dt_seconds && (!std::isfinite(*source.dt_seconds) || *source.dt_seconds <= 0.0)) ||
        (source.relative_start_seconds && !std::isfinite(*source.relative_start_seconds))) {
        result.state = ProcessingState::Failed;
        result.diagnostics.push_back(make_diagnostic(Severity::Error, "invalid source timing", source_channel));
        return result;
    }
    for (std::size_t i = 0; i < source.samples.size(); ++i) {
        if ((i % 4096) == 0 && stop && stop()) {
            result.state = ProcessingState::Cancelled;
            result.diagnostics.push_back(make_diagnostic(Severity::Warning, "processing was cancelled", source_channel));
            return result;
        }
        if (!std::isfinite(source.samples[i])) {
            result.state = ProcessingState::Failed;
            result.diagnostics.push_back(make_diagnostic(Severity::Error, "the channel contains a non-finite sample",
                                                         source_channel));
            return result;
        }
    }

    Trace working = source;
    std::vector<ProcessingStepRecord> records;

    json history;
    try {
        history = detail::recorded_provenance(working);
    } catch (const std::exception& problem) {
        result.state = ProcessingState::Failed;
        result.diagnostics.push_back(make_diagnostic(Severity::Error, problem.what(), source_channel));
        return result;
    }
    const bool has_original_history = working.attributes.contains("history.steps");
    if (!has_original_history) {
        for (const auto* label : {"original_quantity", "original_unit"}) {
            const auto found = working.attributes.find(std::string{"source."} + label);
            if (found != working.attributes.end())
                working.attributes.try_emplace(std::string{"history."} + label, found->second);
        }
    }
    std::vector<json> runs;
    const auto existing_runs = working.attributes.find("history.processing.runs");
    if (existing_runs != working.attributes.end()) {
        const json parsed = json::parse(existing_runs->second, nullptr, false);
        if (!parsed.is_discarded() && parsed.is_array()) {
            for (const json& run : parsed)
                if (run.is_object())
                    runs.push_back(run);
        }
    }
    const std::size_t event_start = history.size();

    // A derived result must not carry live calibration or scaling: those inputs
    // are archived as facts first, so a later export cannot apply them twice.
    {
        const auto attribute_of = [&working](const char* key) {
            const auto found = working.attributes.find(key);
            return found == working.attributes.end() ? std::string{} : found->second;
        };
        const bool has_calibration = working.attributes.contains("calibration.source") ||
                                     working.attributes.contains("calibration.factor") ||
                                     working.attributes.contains("calibration.applied_unit");
        const bool has_scale = working.attributes.contains("text.numeric_factor") ||
                               working.attributes.contains("source.numeric_factor");
        if (has_calibration || has_scale) {
            json archive = json::object();
            archive["type"] = "archive";
            archive["input_quantity"] = name(working.quantity);
            archive["input_unit"] = name(working.unit);
            if (has_calibration) {
                archive["calibration_source"] = attribute_of("calibration.source");
                archive["calibration_factor"] = attribute_of("calibration.factor");
                archive["calibration_unit"] = attribute_of("calibration.applied_unit");
                working.attributes["history.calibration.source"] = attribute_of("calibration.source");
                working.attributes["history.calibration.factor"] = attribute_of("calibration.factor");
                working.attributes["history.calibration.unit"] = attribute_of("calibration.applied_unit");
                working.attributes.erase("calibration.source");
                working.attributes.erase("calibration.factor");
                working.attributes.erase("calibration.applied_unit");
                working.attributes.erase("calibration.note");
            }
            if (has_scale) {
                const std::string factor = working.attributes.contains("text.numeric_factor")
                                               ? attribute_of("text.numeric_factor")
                                               : attribute_of("source.numeric_factor");
                archive["numeric_factor"] = factor;
                working.attributes["history.last_numeric_factor"] = factor;
                working.attributes.erase("text.numeric_factor");
                working.attributes.erase("source.numeric_factor");
            }
            history.push_back(archive);
        }
    }

    // Comparison offsets are computed from the operations themselves; they do
    // not reuse the absolute UTC or relative origin of the source record.
    double offset_seconds = 0.0;
    const bool offset_seconds_known = source.dt_seconds.has_value();
    bool same_grid = true;
    std::size_t offset_samples = 0;
    bool saw_crop = false;
    double resample_shift = 0.0;
    bool saw_resample = false;

    for (std::size_t index = 0; index < recipe.operations.size(); ++index) {
        const ProcessingOperation& operation = recipe.operations[index];
        if (stop && stop()) {
            result.state = ProcessingState::Cancelled;
            result.diagnostics.push_back(make_diagnostic(
                Severity::Warning, "processing was cancelled before step " + std::to_string(index + 1), source_channel));
            return result;
        }
        const json before = trace_snapshot(working);
        const auto before_dt = working.dt_seconds;
        auto outcome = detail::apply_operation(working, operation, stop);
        if (outcome.error == "cancelled") {
            result.state = ProcessingState::Cancelled;
            result.diagnostics.push_back(make_diagnostic(
                Severity::Warning, "processing was cancelled during step " + std::to_string(index + 1), source_channel));
            return result;
        }
        if (!outcome.error.empty()) {
            result.state = ProcessingState::Failed;
            result.diagnostics.push_back(make_diagnostic(
                Severity::Error,
                "step " + std::to_string(index + 1) + " (" + operation_name(operation) + "): " + outcome.error,
                source_channel));
            return result;
        }

        json parameters = json::parse(outcome.parameters);
        working = std::move(outcome.trace);

        if (std::holds_alternative<CropOptions>(operation)) {
            saw_crop = true;
            const auto first = parameters.at("first_sample").get<std::size_t>();
            if (same_grid)
                offset_samples += first - 1;
            if (before_dt)
                offset_seconds += parameters.at("elapsed_offset_seconds").get<double>();
        }
        if (std::holds_alternative<ResampleOptions>(operation)) {
            same_grid = same_grid && before_dt == working.dt_seconds;
            saw_resample = true;
            resample_shift = parameters.at("end_shift_seconds").get<double>();
        }

        json record = json::object();
        record["type"] = "processing";
        record["step_index"] = index + 1;
        record["operation"] = operation_name(operation);
        record["implementation"] = implementation_name(operation);
        record["parameters"] = parameters;
        record["input"] = before;
        record["output"] = trace_snapshot(working);
        records.push_back(ProcessingStepRecord{operation_name(operation), implementation_name(operation),
                                               parameters.dump(), before.dump(), record["output"].dump()});
        history.push_back(std::move(record));
    }

    if (stop && stop()) {
        result.state = ProcessingState::Cancelled;
        result.diagnostics.push_back(make_diagnostic(Severity::Warning, "processing was cancelled", source_channel));
        return result;
    }

    if (!history.empty()) {
        if (event_start < history.size()) {
            json run = json::object();
            run["recipe"] = recipe.name;
            run["steps"] = history.size() - event_start;
            runs.push_back(std::move(run));
        }
        json steps = json::array();
        for (const auto& event : history)
            if (event.value("type", "") == "processing" || event.value("type", "") == "archive")
                steps.push_back(event);
        working.attributes["history.steps"] = history.dump();
        working.attributes["history.processing.steps"] = steps.dump();
        working.attributes["history.processing.runs"] = json(runs).dump();
        working.attributes["history.processing.recipe"] = recipe.name;
    }
    working.attributes["processing.source_channel"] = std::to_string(source_channel);

    ProcessingTrace processed;
    processed.source_channel = source_channel;
    processed.trace = std::move(working);
    processed.steps = std::move(records);
    if (saw_crop && offset_seconds_known)
        processed.elapsed_offset_seconds = offset_seconds;
    if (saw_crop && same_grid) {
        processed.sample_offset = offset_samples;
    } else if (saw_crop && offset_seconds_known) {
        const double position = offset_seconds / *source.dt_seconds;
        const double nearest = std::round(position);
        const double tolerance = 8.0 * std::numeric_limits<double>::epsilon() * std::max(1.0, position);
        if (nearest >= 0.0 && nearest < static_cast<double>(source.samples.size()) &&
            std::abs(position - nearest) <= tolerance)
            processed.sample_offset = static_cast<std::size_t>(nearest);
    }
    if (saw_resample)
        processed.resample_end_shift_seconds = resample_shift;
    result.trace = std::move(processed);
    return result;
}

FileProcessingResult process_file(const FileData& data, const ProcessingRequest& request) {
    FileProcessingResult result;
    if (request.channels.empty()) {
        result.state = ProcessingState::Failed;
        result.diagnostics.push_back(make_diagnostic(Severity::Error, "select at least one channel to process", 0));
        return result;
    }
    if (data.traces.empty()) {
        result.state = ProcessingState::Failed;
        result.diagnostics.push_back(make_diagnostic(Severity::Error, "the file has no channels", 0));
        return result;
    }

    std::vector<std::size_t> checked;
    for (const std::size_t channel : request.channels) {
        if (channel < 1 || channel > data.traces.size()) {
            result.state = ProcessingState::Failed;
            result.diagnostics.push_back(make_diagnostic(
                Severity::Error, "channel " + std::to_string(channel) + " is outside the file", 0));
            return result;
        }
        if (std::find(checked.begin(), checked.end(), channel) != checked.end()) {
            result.state = ProcessingState::Failed;
            result.diagnostics.push_back(make_diagnostic(
                Severity::Error, "channel " + std::to_string(channel) + " is repeated", 0));
            return result;
        }
        checked.push_back(channel);
    }

    std::sort(checked.begin(), checked.end());
    result.channels = std::move(checked);
    std::vector<ProcessingTrace> traces;
    traces.reserve(result.channels.size());
    for (const std::size_t channel : result.channels) {
        if (request.stop && request.stop()) {
            result.state = ProcessingState::Cancelled;
            result.diagnostics.push_back(make_diagnostic(
                Severity::Warning, "processing stopped before channel " + std::to_string(channel), 0));
            result.traces.clear();
            return result;
        }
        ProcessingResult single = process_trace(data.traces[channel - 1], channel, request.recipe, request.stop);
        for (const Diagnostic& diagnostic : single.diagnostics)
            result.diagnostics.push_back(diagnostic);
        if (single.state == ProcessingState::Failed) {
            result.state = ProcessingState::Failed;
            result.traces.clear();
            return result;
        }
        if (single.state == ProcessingState::Cancelled) {
            result.state = ProcessingState::Cancelled;
            result.traces.clear();
            return result;
        }
        traces.push_back(std::move(*single.trace));
    }

    if (request.include_file_data) {
        result.data.emplace();
        result.data->source_format = data.source_format;
        result.data->attributes = data.attributes;
        result.data->traces.reserve(traces.size());
        for (const ProcessingTrace& trace : traces)
            result.data->traces.push_back(trace.trace);
    }
    if (request.stop && request.stop()) {
        result.state = ProcessingState::Cancelled;
        result.data.reset();
        result.diagnostics.push_back(make_diagnostic(Severity::Warning, "processing was cancelled", 0));
        return result;
    }
    result.traces = std::move(traces);
    result.state = ProcessingState::Succeeded;
    return result;
}

}  // namespace gmtools
