#pragma once

#include "gmtools/gmtools.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gmtools {

// One step of a processing recipe. Parameters are expanded to their actual
// values when the step runs, so a recorded history does not depend on the
// default values that happened to be compiled into one build.
//
// Crop: exactly one of the sample pair or the time pair. Sample indices are
// 1-based and inclusive; times are seconds relative to the first sample of the
// step input and use the same closed interval.
struct CropOptions {
    std::optional<std::size_t> first_sample;
    std::optional<std::size_t> last_sample;
    std::optional<double> start_seconds;
    std::optional<double> end_seconds;
};

// 0 removes the mean, and 1 removes a linear trend.
struct DetrendOptions {
    int order{1};
};

enum class FilterMode { LowPass, HighPass, BandPass, BandStop };

struct ButterworthOptions {
    FilterMode mode{FilterMode::BandPass};
    int order{2};            // Butterworth prototype order, 1..4
    // Low-pass and high-pass filters use the single cutoff below. Band-pass and
    // band-stop filters use the two edges; the unused field is ignored.
    double cutoff_hz{0.0};
    double low_hz{0.1};
    double high_hz{20.0};
    bool zero_phase{true};
};

// Trapezoidal integration of one physical step. `initial_value` is expressed in
// the SI unit of the output quantity (m/s for acceleration input, m for
// velocity input).
struct IntegrationOptions {
    double initial_value{0.0};
};

// Same-length central difference with one-sided differences at both ends.
struct DifferentiationOptions {};

enum class ResampleMethod { LinearV1 };

struct ResampleOptions {
    double target_sampling_rate_hz{};
    ResampleMethod method{ResampleMethod::LinearV1};
};

using ProcessingOperation = std::variant<CropOptions, DetrendOptions, ButterworthOptions,
                                         IntegrationOptions, DifferentiationOptions, ResampleOptions>;

struct ProcessingRecipe {
    std::string name;
    std::vector<ProcessingOperation> operations;
};

// Result of one executed step. The two JSON strings are compact objects built by
// the core: parameters contains the expanded actual values, input/output the
// trace summary before and after the step.
struct ProcessingStepRecord {
    std::string operation;
    std::string implementation;
    std::string parameters_json;
    std::string input_json;
    std::string output_json;
};

enum class ProcessingState { Succeeded, Failed, Cancelled };

struct ProcessingTrace {
    std::size_t source_channel{};  // 1-based index in the input FileData
    Trace trace;
    std::vector<ProcessingStepRecord> steps;
    // Time offset from the first sample of the processing baseline, accumulated
    // across crops. Only known when dt is known.
    std::optional<double> elapsed_offset_seconds;
    // Offset on the source sample grid, when the processed start maps to it.
    std::optional<std::size_t> sample_offset;
    // Actual end-of-record time shift reported by a resample step.
    std::optional<double> resample_end_shift_seconds;
};

struct ProcessingResult {
    ProcessingState state{ProcessingState::Failed};
    std::optional<ProcessingTrace> trace;
    Diagnostics diagnostics;
};

struct ProcessingRequest {
    ProcessingRecipe recipe;
    std::vector<std::size_t> channels;  // explicit 1-based source indices; empty is an error
    std::function<bool()> stop;
    // Callers consuming traces directly can omit the extra FileData copy.
    bool include_file_data{true};
};

struct FileProcessingResult {
    ProcessingState state{ProcessingState::Failed};
    std::optional<FileData> data;  // selected traces in source order, if requested and successful
    std::vector<std::size_t> channels;
    std::vector<ProcessingTrace> traces;
    Diagnostics diagnostics;
};

// Options and preview types for exporting processed traces together with
// their processing history, report and recipe. Waveform channels are 1-based
// positions in FileProcessingResult::traces (the core mapping), not source
// channel numbers.
struct ProcessingExportOptions {
    std::optional<ExportOptions> waveform;
    std::optional<std::filesystem::path> recipe_path;
    std::optional<std::filesystem::path> report_path;
    bool overwrite{};
    bool history_sidecar{};
};

struct ProcessingExportPlan {
    // All planned targets in publication order (waveforms, sidecars, report,
    // recipe). Existence/overwrite authorization is checked by the caller.
    std::vector<std::filesystem::path> targets;
    std::vector<std::filesystem::path> waveform_targets;
    std::vector<std::filesystem::path> history_targets;
    std::optional<std::filesystem::path> report_target;
    std::optional<std::filesystem::path> recipe_target;
    Diagnostics diagnostics;
};

struct RecipeResult {
    ProcessingRecipe recipe;
    Diagnostics diagnostics;
};

// Runs an ordered recipe on one trace. The input trace is never modified; on
// failure or cancellation the result has no trace at all.
ProcessingResult process_trace(const Trace& trace, std::size_t source_channel, const ProcessingRecipe& recipe,
                               const std::function<bool()>& stop = {});

// Runs the recipe on the selected channels from one immutable snapshot. Either
// every selected channel succeeds or nothing is published.
FileProcessingResult process_file(const FileData& data, const ProcessingRequest& request);

// Strict JSON recipe (kind "gmtools-processing-recipe", schema_version 1).
RecipeResult decode_processing_recipe(std::string_view text);
std::string encode_processing_recipe(const ProcessingRecipe& recipe);
RecipeResult load_processing_recipe(const std::filesystem::path& path);
Diagnostics save_processing_recipe(const std::filesystem::path& path, const ProcessingRecipe& recipe,
                                   bool overwrite = false, const std::filesystem::path& protected_input = {});

// Result export shared by the CLI and GUI. A successful processing result and
// at least one trace are required; source_data is only used for diagnostics and
// is never treated as a fallback for processed samples.
ExportResult export_processing_result(const FileProcessingResult& result, const ProcessingRecipe& recipe,
                                      const FileData& source_data, const std::filesystem::path& source,
                                      const ProcessingExportOptions& options,
                                      std::span<const std::filesystem::path> additional_inputs = {});

// Pure planning counterpart of export_processing_result: uses the same target
// names and channel mapping without writing or inspecting existing targets.
ProcessingExportPlan plan_processing_export(const FileProcessingResult& result,
                                            const ProcessingRecipe& recipe,
                                            const FileData& source_data,
                                            const std::filesystem::path& source,
                                            const ProcessingExportOptions& options,
                                            std::span<const std::filesystem::path> additional_inputs = {});

std::string_view name(FilterMode mode);
std::string_view name(ResampleMethod method);
std::optional<FilterMode> filter_mode_from_name(std::string_view value);
std::optional<ResampleMethod> resample_method_from_name(std::string_view value);

}  // namespace gmtools
