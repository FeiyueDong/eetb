#include "processing_detail.hpp"

#include "gmtools/gmtools.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace gmtools::detail {
namespace {

using json = nlohmann::json;

constexpr double maximum_ratio = 8.0;
constexpr double minimum_ratio = 1.0 / 8.0;
constexpr std::size_t maximum_samples = 10000000;

}  // namespace

OperationOutcome apply_resample(const Trace& input, const ResampleOptions& options,
                                const std::function<bool()>& stop) {
    OperationOutcome outcome;
    if (input.samples.size() < 2)
        outcome.error = "resampling needs at least two samples";
    else if (!input.dt_seconds || !(*input.dt_seconds > 0.0))
        outcome.error = "resampling needs a sampling interval";
    else if (!std::isfinite(options.target_sampling_rate_hz) || !(options.target_sampling_rate_hz > 0.0))
        outcome.error = "the target sampling rate must be a positive number";
    if (!outcome.error.empty())
        return outcome;

    const double old_rate = 1.0 / *input.dt_seconds;
    const double factor = options.target_sampling_rate_hz / old_rate;
    if (!std::isfinite(factor) || factor > maximum_ratio || factor < minimum_ratio) {
        outcome.error = "the target sampling rate is outside the supported ratio (1/8 to 8 times the input)";
        return outcome;
    }

    json parameters = {{"method", name(options.method)}, {"input_rate_hz", old_rate},
                       {"target_rate_hz", options.target_sampling_rate_hz},
                       {"input_samples", input.samples.size()}};
    constexpr double grid_tolerance = 8.0 * std::numeric_limits<double>::epsilon();
    if (std::abs(factor - 1.0) <= grid_tolerance) {
        parameters["ratio"] = 1.0;
        parameters["output_samples"] = input.samples.size();
        parameters["output_rate_hz"] = old_rate;
        parameters["end_shift_seconds"] = 0.0;
        outcome.trace = input;
        outcome.parameters = parameters.dump();
        return outcome;
    }

    const double duration = static_cast<double>(input.samples.size() - 1) * *input.dt_seconds;
    const double last = duration * options.target_sampling_rate_hz;
    const double nearest = std::round(last);
    const double tolerance = grid_tolerance * std::max(1.0, std::abs(last));
    const double produced = std::floor(std::abs(last - nearest) <= tolerance ? nearest : last) + 1.0;
    if (!std::isfinite(produced) || produced < 2.0 || produced > static_cast<double>(maximum_samples)) {
        outcome.error = "the resampled channel would exceed the supported length";
        return outcome;
    }
    const std::size_t count = static_cast<std::size_t>(produced);

    std::vector<double> filtered;
    parameters["ratio"] = factor;
    parameters["output_samples"] = count;
    if (factor < 1.0) {
        double cutoff = 0.8 * 0.5 * options.target_sampling_rate_hz;
        if (cutoff < 0.5 * old_rate) {
            const std::optional<FilterCoefficients> coefficients =
                design_butterworth(FilterMode::LowPass, 4, cutoff, 0.0, 0.0, old_rate);
            if (!coefficients) {
                outcome.error = "the anti-alias filter is not representable for these rates";
                return outcome;
            }
            filtered = input.samples;
            if (!filter_signal(filtered, *coefficients, true, stop)) {
                outcome.error = (stop && stop()) ? "cancelled" : "the anti-alias filtered samples are not representable";
                return outcome;
            }
            parameters["anti_alias"] = "butterworth";
            parameters["anti_alias_order"] = 4;
            parameters["anti_alias_cutoff_hz"] = cutoff;
            parameters["anti_alias_zero_phase"] = true;
        }
    }

    const double interval = 1.0 / options.target_sampling_rate_hz;
    const double step = interval / *input.dt_seconds;
    const auto& samples = filtered.empty() ? input.samples : filtered;
    const std::size_t source_count = samples.size();
    std::vector<double> resampled(count, 0.0);
    for (std::size_t i = 0; i < count; ++i) {
        if (stop && (i % 65536) == 0 && stop()) {
            outcome.error = "cancelled";
            return outcome;
        }
        double position = static_cast<double>(i) * step;
        const double nearest_position = std::round(position);
        if (std::abs(position - nearest_position) <= grid_tolerance * std::max(1.0, position))
            position = nearest_position;
        if (position > static_cast<double>(source_count - 1)) {
            outcome.error = "the target grid would extend beyond the input record";
            return outcome;
        }
        const std::size_t lower = static_cast<std::size_t>(std::floor(position));
        const std::size_t upper = std::min(lower + 1, source_count - 1);
        const double fraction = position - static_cast<double>(lower);
        const double value = fraction == 0.0 ? samples[lower] : std::lerp(samples[lower], samples[upper], fraction);
        if (!std::isfinite(value)) {
            outcome.error = "the resampled samples are not representable";
            return outcome;
        }
        resampled[i] = value;
    }

    const double end_shift = static_cast<double>(count - 1) * interval - duration;
    if (!std::isfinite(end_shift)) {
        outcome.error = "the resampled time span is not representable";
        return outcome;
    }
    parameters["end_shift_seconds"] = end_shift;
    parameters["output_rate_hz"] = 1.0 / interval;
    outcome.trace = trace_with_samples(input, std::move(resampled));
    outcome.trace.dt_seconds = interval;
    outcome.parameters = parameters.dump();
    return outcome;
}

}  // namespace gmtools::detail
