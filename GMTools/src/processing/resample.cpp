#include "processing_detail.hpp"

#include "gmtools/gmtools.hpp"

#include <algorithm>
#include <cmath>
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

    const double duration = static_cast<double>(input.samples.size() - 1) * *input.dt_seconds;
    const double produced = std::floor(duration * options.target_sampling_rate_hz + 1e-9) + 1.0;
    if (!std::isfinite(produced) || produced < 2.0 || produced > static_cast<double>(maximum_samples)) {
        outcome.error = "the resampled channel would exceed the supported length";
        return outcome;
    }
    const std::size_t count = static_cast<std::size_t>(produced);

    Trace working = input;
    json parameters = json::object();
    parameters["method"] = std::string(name(options.method));
    parameters["input_rate_hz"] = old_rate;
    parameters["target_rate_hz"] = options.target_sampling_rate_hz;
    parameters["ratio"] = factor;
    parameters["input_samples"] = input.samples.size();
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
            std::vector<double> samples = working.samples;
            if (!filter_signal(samples, *coefficients, true, stop)) {
                outcome.error = (stop && stop()) ? "cancelled" : "the anti-alias filtered samples are not representable";
                return outcome;
            }
            working.samples = std::move(samples);
            parameters["anti_alias"] = "butterworth";
            parameters["anti_alias_order"] = 4;
            parameters["anti_alias_cutoff_hz"] = cutoff;
            parameters["anti_alias_zero_phase"] = true;
        }
    }

    const double step = 1.0 / (options.target_sampling_rate_hz * *input.dt_seconds);
    const std::size_t source_count = working.samples.size();
    std::vector<double> resampled(count, 0.0);
    for (std::size_t i = 0; i < count; ++i) {
        if (stop && (i % 65536) == 0 && stop()) {
            outcome.error = "cancelled";
            return outcome;
        }
        double position = static_cast<double>(i) * step;
        if (position > static_cast<double>(source_count - 1))
            position = static_cast<double>(source_count - 1);
        const std::size_t lower = static_cast<std::size_t>(std::floor(position));
        const std::size_t upper = std::min(lower + 1, source_count - 1);
        const double fraction = position - static_cast<double>(lower);
        const double value =
            working.samples[lower] + fraction * (working.samples[upper] - working.samples[lower]);
        if (!std::isfinite(value)) {
            outcome.error = "the resampled samples are not representable";
            return outcome;
        }
        resampled[i] = value;
    }

    working.samples = std::move(resampled);
    working.dt_seconds = 1.0 / options.target_sampling_rate_hz;
    outcome.trace = std::move(working);
    parameters["output_rate_hz"] = options.target_sampling_rate_hz;
    outcome.parameters = parameters.dump();
    return outcome;
}

}  // namespace gmtools::detail
