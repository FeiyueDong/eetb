#include "gmtools/processing.hpp"

#include "gmtools/gmtools.hpp"
#include "processing_detail.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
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
            else if constexpr (std::is_same_v<T, RemoveMeanOptions>)
                return "remove_mean";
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

std::string trace_snapshot(const Trace& trace) {
    json snapshot = json::object();
    snapshot["samples"] = trace.samples.size();
    if (trace.dt_seconds)
        snapshot["dt"] = *trace.dt_seconds;
    snapshot["quantity"] = std::string(name(trace.quantity));
    snapshot["unit"] = std::string(name(trace.unit));
    return snapshot.dump();
}

Diagnostic make_diagnostic(Severity severity, std::string message, std::size_t channel) {
    return {severity, "processing", std::move(message), 0, 0, static_cast<int>(channel)};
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

    Trace working = source;
    std::vector<json> history;
    std::vector<ProcessingStepRecord> records;
    for (std::size_t index = 0; index < recipe.operations.size(); ++index) {
        const ProcessingOperation& operation = recipe.operations[index];
        if (stop && stop()) {
            result.state = ProcessingState::Cancelled;
            result.diagnostics.push_back(make_diagnostic(
                Severity::Warning, "processing was cancelled before step " + std::to_string(index + 1), source_channel));
            return result;
        }
        const std::string before = trace_snapshot(working);
        const detail::OperationOutcome outcome = detail::apply_operation(working, operation, stop);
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

        working = outcome.trace;
        json record = json::object();
        record["operation"] = operation_name(operation);
        record["implementation"] = implementation_name(operation);
        record["parameters"] = json::parse(outcome.parameters);
        record["input"] = json::parse(before);
        record["output"] = json::parse(trace_snapshot(working));
        history.push_back(record);
        records.push_back(ProcessingStepRecord{operation_name(operation), implementation_name(operation),
                                               std::move(record["parameters"].dump()), before,
                                               std::move(record["output"].dump())});
    }

    if (!history.empty()) {
        working.attributes["history.processing.recipe"] = recipe.name;
        working.attributes["history.processing.steps"] = json(history).dump();
    }
    working.attributes["processing.source_channel"] = std::to_string(source_channel);

    ProcessingTrace processed;
    processed.source_channel = source_channel;
    processed.trace = std::move(working);
    processed.steps = std::move(records);
    if (processed.trace.relative_start_seconds && source.dt_seconds && *source.dt_seconds > 0.0) {
        processed.elapsed_offset_seconds =
            *processed.trace.relative_start_seconds - source.relative_start_seconds.value_or(0.0);
        if (std::isfinite(*processed.elapsed_offset_seconds) && *processed.elapsed_offset_seconds > 0.0)
            processed.sample_offset = static_cast<std::size_t>(
                std::llround(*processed.elapsed_offset_seconds / *source.dt_seconds));
        else
            processed.elapsed_offset_seconds.reset();
    }
    // The end-of-record shift is only meaningful when a resample step changed the
    // sampling grid; a crop shortens the record but keeps the original interval.
    if (source.dt_seconds && processed.trace.dt_seconds &&
        std::abs(*processed.trace.dt_seconds - *source.dt_seconds) >
            1e-12 * std::max(std::abs(*source.dt_seconds), 1e-12)) {
        const double before = source.sample_span().value_or(0.0);
        const double after = processed.trace.sample_span().value_or(0.0);
        if (std::isfinite(before) && std::isfinite(after))
            processed.resample_end_shift_seconds = after - before;
    }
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

    result.channels = request.channels;
    for (const std::size_t channel : request.channels) {
        if (request.stop && request.stop()) {
            result.state = ProcessingState::Cancelled;
            result.diagnostics.push_back(make_diagnostic(
                Severity::Warning, "processing stopped before channel " + std::to_string(channel), 0));
            return result;
        }
        ProcessingResult single = process_trace(data.traces[channel - 1], channel, request.recipe, request.stop);
        for (const Diagnostic& diagnostic : single.diagnostics)
            result.diagnostics.push_back(diagnostic);
        if (single.state == ProcessingState::Failed) {
            result.state = ProcessingState::Failed;
            return result;
        }
        if (single.state == ProcessingState::Cancelled) {
            result.state = ProcessingState::Cancelled;
            return result;
        }
        result.traces.push_back(std::move(*single.trace));
    }

    FileData processed;
    processed.source_format = data.source_format;
    processed.attributes = data.attributes;
    processed.traces.reserve(result.traces.size());
    for (const ProcessingTrace& trace : result.traces)
        processed.traces.push_back(trace.trace);
    result.data = std::move(processed);
    result.state = ProcessingState::Succeeded;
    return result;
}

}  // namespace gmtools
