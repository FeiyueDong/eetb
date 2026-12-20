#include "processing_detail.hpp"

#include "gmtools/gmtools.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace gmtools::detail {
namespace {

using json = nlohmann::json;

bool finite_value(double value) { return std::isfinite(value); }

OperationOutcome fail_outcome(std::string message) {
    OperationOutcome outcome;
    outcome.error = std::move(message);
    return outcome;
}

OperationOutcome success(Trace trace, json parameters) {
    OperationOutcome outcome;
    outcome.trace = std::move(trace);
    outcome.parameters = parameters.dump();
    return outcome;
}

std::string trace_units(const Trace& trace) { return std::string(name(trace.unit)); }

double snap_fraction(double value) {
    // Rounds a floating-point index to an integer when it is within a small
    // multiple of the machine epsilon, so 0.5 s at dt = 0.01 s lands exactly on
    // sample 51 instead of 52 because of a 1e-17 rounding error.
    const double nearest = std::round(value);
    const double tolerance = 8.0 * std::numeric_limits<double>::epsilon() *
                             std::max(1.0, std::abs(value));
    return std::abs(value - nearest) <= tolerance ? nearest : value;
}

OperationOutcome apply_crop(const Trace& input, const CropOptions& options) {
    const std::size_t count = input.samples.size();
    if (count == 0)
        return fail_outcome("the channel has no samples");

    const bool has_samples = options.first_sample.has_value() || options.last_sample.has_value();
    const bool has_time = options.start_seconds.has_value() || options.end_seconds.has_value();
    if (has_samples == has_time)
        return fail_outcome("cropping needs either a sample range or a time range, not both");
    if (has_samples && !(options.first_sample && options.last_sample))
        return fail_outcome("a sample crop needs both a first and a last sample");
    if (has_time && !(options.start_seconds && options.end_seconds))
        return fail_outcome("a time crop needs both a start and an end time");

    std::size_t first = 1;
    std::size_t last = count;
    json parameters = json::object();
    if (has_samples) {
        if (*options.first_sample < 1)
            return fail_outcome("the first sample must be 1 or greater");
        if (*options.last_sample < *options.first_sample)
            return fail_outcome("the last sample must not precede the first sample");
        if (*options.last_sample > count)
            return fail_outcome("the crop range " + std::to_string(*options.first_sample) + ".." +
                                std::to_string(*options.last_sample) + " is outside the channel (" +
                                std::to_string(count) + " samples)");
        first = *options.first_sample;
        last = *options.last_sample;
        parameters["mode"] = "samples";
    } else {
        const std::optional<double> dt = input.dt_seconds;
        if (!dt || !(*dt > 0.0) || !std::isfinite(*dt))
            return fail_outcome("cropping by time needs a sampling interval");
        const double start = *options.start_seconds;
        const double end = *options.end_seconds;
        if (!std::isfinite(start) || !std::isfinite(end) || start < 0.0 || end < 0.0)
            return fail_outcome("crop times must be finite and non-negative");
        if (end < start)
            return fail_outcome("the end time must not precede the start time");
        const double start_position = snap_fraction(start / *dt);
        const double end_position = snap_fraction(end / *dt);
        if (!std::isfinite(start_position) || !std::isfinite(end_position) ||
            end_position > static_cast<double>(count - 1))
            return fail_outcome("the crop range is outside the channel (" + std::to_string(count) + " samples)");
        const double first_index = std::ceil(start_position);
        const double last_index = std::floor(end_position);
        if (last_index < first_index)
            return fail_outcome("the crop range contains no samples");
        first = static_cast<std::size_t>(first_index) + 1;
        last = static_cast<std::size_t>(last_index) + 1;
        parameters["mode"] = "time";
        parameters["start_seconds"] = start;
        parameters["end_seconds"] = end;
        parameters["sampling_interval"] = *dt;
    }
    if (first > last || last > count)
        return fail_outcome("the crop range " + std::to_string(first) + ".." + std::to_string(last) +
                            " is outside the channel (" + std::to_string(count) + " samples)");

    Trace out = trace_with_samples(input, {input.samples.begin() + static_cast<std::ptrdiff_t>(first - 1),
                                          input.samples.begin() + static_cast<std::ptrdiff_t>(last)});
    if (input.dt_seconds && *input.dt_seconds > 0.0) {
        const double offset = static_cast<double>(first - 1) * *input.dt_seconds;
        const double relative = input.relative_start_seconds.value_or(0.0) + offset;
        if (!std::isfinite(relative))
            return fail_outcome("the cropped relative origin is outside the supported time range");
        out.relative_start_seconds = relative;
        if (out.start_time) {
            using Nanoseconds = std::chrono::nanoseconds;
            using Rep = Nanoseconds::rep;
            const long double ticks = std::round(static_cast<long double>(offset) * 1'000'000'000.0L);
            const Rep start = out.start_time->time_since_epoch().count();
            const auto upper_bound = std::ldexp(1.0L, std::numeric_limits<Rep>::digits);
            if (!(ticks >= 0.0L && ticks < upper_bound))
                return fail_outcome("the crop offset exceeds the supported nanosecond range");
            const Rep delta = static_cast<Rep>(ticks);
            if (start > std::numeric_limits<Rep>::max() - delta)
                return fail_outcome("the cropped UTC start exceeds the supported nanosecond range");
            out.start_time = TimePoint{Nanoseconds{start + delta}};
        }
        if (!input.relative_start_seconds)
            out.attributes["processing.derived_relative_start"] = "true";
        parameters["elapsed_offset_seconds"] = offset;
    } else if (first > 1) {
        // A sample index alone cannot locate the new first sample in time.
        out.start_time.reset();
        out.relative_start_seconds.reset();
        out.attributes.erase("source.start_time");
        out.attributes.erase("source.relative_start");
        out.attributes.erase("processing.derived_relative_start");
    }
    parameters["first_sample"] = first;
    parameters["last_sample"] = last;
    parameters["samples"] = out.samples.size();
    return success(std::move(out), parameters);
}

bool cancelled_at(std::size_t index, const std::function<bool()>& stop) {
    return (index % 4096) == 0 && stop && stop();
}

OperationOutcome apply_remove_mean(const Trace& input, const std::function<bool()>& stop) {
    if (input.samples.empty())
        return fail_outcome("the channel has no samples");
    long double sum = 0.0L;
    for (std::size_t i = 0; i < input.samples.size(); ++i) {
        if (cancelled_at(i, stop))
            return fail_outcome("cancelled");
        const double value = input.samples[i];
        if (!finite_value(value))
            return fail_outcome("the channel contains a non-finite sample");
        sum += static_cast<long double>(value);
    }
    const double mean = static_cast<double>(sum / static_cast<long double>(input.samples.size()));
    if (!finite_value(mean))
        return fail_outcome("the mean is not representable");
    Trace out = input;
    for (std::size_t i = 0; i < out.samples.size(); ++i) {
        if (cancelled_at(i, stop))
            return fail_outcome("cancelled");
        out.samples[i] -= mean;
        if (!finite_value(out.samples[i]))
            return fail_outcome("the demeaned samples are not representable");
    }
    json parameters = json::object();
    parameters["order"] = 0;
    parameters["mean"] = mean;
    return success(std::move(out), parameters);
}

OperationOutcome apply_detrend(const Trace& input, const DetrendOptions& options,
                                const std::function<bool()>& stop) {
    if (input.samples.empty())
        return fail_outcome("the channel has no samples");
    if (options.order != 0 && options.order != 1)
        return fail_outcome("detrending supports a constant (0) or linear (1) model");
    if (options.order == 0)
        return apply_remove_mean(input, stop);

    const std::size_t count = input.samples.size();
    if (count < 2)
        return fail_outcome("linear detrending needs at least two samples");
    // Centered indices give the same fit on an evenly sampled grid.
    const double dt = input.dt_seconds.value_or(1.0);
    const double centre = 0.5 * static_cast<double>(count - 1) * dt;
    long double mean_t = 0.0L;
    long double mean_x = 0.0L;
    for (std::size_t i = 0; i < count; ++i) {
        if (cancelled_at(i, stop))
            return fail_outcome("cancelled");
        const double value = input.samples[i];
        if (!finite_value(value))
            return fail_outcome("the channel contains a non-finite sample");
        mean_t += static_cast<long double>(static_cast<double>(i) * dt - centre);
        mean_x += static_cast<long double>(value);
    }
    mean_t /= static_cast<long double>(count);
    mean_x /= static_cast<long double>(count);
    long double covariance = 0.0L;
    long double variance = 0.0L;
    for (std::size_t i = 0; i < count; ++i) {
        if (cancelled_at(i, stop))
            return fail_outcome("cancelled");
        const long double t = static_cast<long double>(static_cast<double>(i) * dt - centre) - mean_t;
        covariance += t * (static_cast<long double>(input.samples[i]) - mean_x);
        variance += t * t;
    }
    if (!(variance > 0.0L) || !finite_value(static_cast<double>(variance)))
        return fail_outcome("the time coordinates do not define a linear trend");
    const double slope = static_cast<double>(covariance / variance);
    const double intercept = static_cast<double>(mean_x) - slope * static_cast<double>(mean_t);
    if (!finite_value(slope) || !finite_value(intercept))
        return fail_outcome("the trend coefficients are not representable");

    Trace out = input;
    for (std::size_t i = 0; i < count; ++i) {
        if (cancelled_at(i, stop))
            return fail_outcome("cancelled");
        const double model = intercept + slope * (static_cast<double>(i) * dt - centre);
        out.samples[i] = input.samples[i] - model;
        if (!finite_value(out.samples[i]))
            return fail_outcome("the detrended samples are not representable");
    }
    json parameters = json::object();
    parameters["order"] = 1;
    parameters["slope_per_second"] = slope;
    parameters["intercept"] = intercept;
    return success(std::move(out), parameters);
}

OperationOutcome apply_butterworth(const Trace& input, const ButterworthOptions& options,
                                   const std::function<bool()>& stop) {
    if (!input.dt_seconds || !(*input.dt_seconds > 0.0) || !std::isfinite(*input.dt_seconds))
        return fail_outcome("filtering needs a sampling interval");
    if (options.order < 1 || options.order > 4)
        return fail_outcome("the filter order must be between 1 and 4");
    const double sampling_rate = 1.0 / *input.dt_seconds;
    const double nyquist = 0.5 * sampling_rate;
    const bool band = options.mode == FilterMode::BandPass || options.mode == FilterMode::BandStop;
    if (!band) {
        if (!std::isfinite(options.cutoff_hz) || !(options.cutoff_hz > 0.0))
            return fail_outcome("the cutoff frequency must be finite and positive");
        if (!(options.cutoff_hz < nyquist))
            return fail_outcome("the cutoff frequency must stay below the Nyquist frequency (" +
                                std::to_string(nyquist) + " Hz)");
    } else {
        if (!std::isfinite(options.low_hz) || !std::isfinite(options.high_hz) ||
            !(options.low_hz > 0.0) || !(options.high_hz > 0.0))
            return fail_outcome("the band limits must be finite and positive");
        if (!(options.low_hz < options.high_hz))
            return fail_outcome("the lower band limit must stay below the upper limit");
        if (!(options.high_hz < nyquist))
            return fail_outcome("the band limits must stay below the Nyquist frequency (" +
                                std::to_string(nyquist) + " Hz)");
    }
    const std::optional<FilterCoefficients> coefficients =
        design_butterworth(options.mode, options.order, options.cutoff_hz, options.low_hz, options.high_hz,
                           sampling_rate);
    if (!coefficients)
        return fail_outcome("the filter parameters are outside the supported range for this sampling rate");
    std::vector<double> samples = input.samples;
    if (!filter_signal(samples, *coefficients, options.zero_phase, stop)) {
        if (stop && stop())
            return fail_outcome("cancelled");
        return fail_outcome("the filter state or filtered samples are not representable for these parameters");
    }
    Trace out = trace_with_samples(input, std::move(samples));
    json parameters = json::object();
    parameters["mode"] = std::string(name(options.mode));
    parameters["order"] = options.order;
    if (band) {
        parameters["low_hz"] = options.low_hz;
        parameters["high_hz"] = options.high_hz;
    } else {
        parameters["cutoff_hz"] = options.cutoff_hz;
    }
    parameters["zero_phase"] = options.zero_phase;
    parameters["sampling_rate_hz"] = sampling_rate;
    parameters["padding_samples"] = static_cast<std::size_t>(filter_padding_length(*coefficients));
    return success(std::move(out), parameters);
}

OperationOutcome apply_integrate(const Trace& input, const IntegrationOptions& options,
                                  const std::function<bool()>& stop) {
    const std::size_t count = input.samples.size();
    if (count < 2)
        return fail_outcome("integration needs at least two samples");
    if (!input.dt_seconds || !(*input.dt_seconds > 0.0))
        return fail_outcome("integration needs a sampling interval");
    if (!finite_value(options.initial_value))
        return fail_outcome("the initial value is not representable");

    Quantity quantity = Quantity::Unknown;
    Unit unit = Unit::Unknown;
    std::vector<double> samples = input.samples;
    switch (input.quantity) {
        case Quantity::Acceleration: {
            const std::optional<double> factor = unit_factor(input.unit, Unit::Mps2);
            if (!factor || !(*factor > 0.0))
                return fail_outcome("integration needs a unit convertible to SI");
            for (double& value : samples)
                value *= *factor;
            quantity = Quantity::Velocity;
            unit = Unit::Mps;
            break;
        }
        case Quantity::Velocity: {
            const std::optional<double> factor = unit_factor(input.unit, Unit::Mps);
            if (!factor || !(*factor > 0.0))
                return fail_outcome("integration needs a unit convertible to SI");
            for (double& value : samples)
                value *= *factor;
            quantity = Quantity::Displacement;
            unit = Unit::M;
            break;
        }
        case Quantity::Unknown:
            return fail_outcome("integration needs acceleration or velocity with a known engineering unit");
        case Quantity::Displacement:
            return fail_outcome("displacement cannot be integrated further");
        case Quantity::Counts:
            return fail_outcome("counts cannot be integrated without a physical quantity");
    }

    const double dt = *input.dt_seconds;
    std::vector<double> values(count, 0.0);
    values[0] = options.initial_value;
    for (std::size_t i = 1; i < count; ++i) {
        if (cancelled_at(i, stop))
            return fail_outcome("cancelled");
        values[i] = values[i - 1] + 0.5 * dt * (samples[i - 1] + samples[i]);
        if (!finite_value(values[i]))
            return fail_outcome("the integrated samples are not representable");
    }

    Trace out = trace_with_samples(input, std::move(values));
    out.quantity = quantity;
    out.unit = unit;
    json parameters = json::object();
    parameters["initial_value"] = options.initial_value;
    parameters["input_unit"] = trace_units(input);
    parameters["output_unit"] = trace_units(out);
    return success(std::move(out), parameters);
}

OperationOutcome apply_differentiate(const Trace& input, const std::function<bool()>& stop) {
    const std::size_t count = input.samples.size();
    if (count < 2)
        return fail_outcome("differentiation needs at least two samples");
    if (!input.dt_seconds || !(*input.dt_seconds > 0.0))
        return fail_outcome("differentiation needs a sampling interval");

    Quantity quantity = Quantity::Unknown;
    Unit unit = Unit::Unknown;
    Unit source_unit = Unit::Unknown;
    if (input.quantity == Quantity::Velocity) {
        quantity = Quantity::Acceleration;
        unit = Unit::Mps2;
        source_unit = Unit::Mps;
    } else if (input.quantity == Quantity::Displacement) {
        quantity = Quantity::Velocity;
        unit = Unit::Mps;
        source_unit = Unit::M;
    } else if (input.quantity == Quantity::Counts) {
        return fail_outcome("counts cannot be differentiated into a physical quantity");
    } else if (input.quantity == Quantity::Acceleration) {
        return fail_outcome("acceleration cannot be differentiated into a supported quantity");
    } else {
        return fail_outcome("differentiation needs velocity or displacement with a known engineering unit");
    }

    const std::optional<double> factor = unit_factor(input.unit, source_unit);
    if (!factor || !(*factor > 0.0))
        return fail_outcome("differentiation needs a unit convertible to SI");
    std::vector<double> samples(count, 0.0);
    for (std::size_t i = 0; i < count; ++i) {
        if (cancelled_at(i, stop))
            return fail_outcome("cancelled");
        samples[i] = input.samples[i] * *factor;
        if (!finite_value(samples[i]))
            return fail_outcome("the channel contains a non-finite sample");
    }

    const double dt = *input.dt_seconds;
    std::vector<double> values(count, 0.0);
    values[0] = (samples[1] - samples[0]) / dt;
    values[count - 1] = (samples[count - 1] - samples[count - 2]) / dt;
    for (std::size_t i = 1; i + 1 < count; ++i) {
        if (cancelled_at(i, stop))
            return fail_outcome("cancelled");
        values[i] = (samples[i + 1] - samples[i - 1]) / (2.0 * dt);
    }
    for (const double value : values)
        if (!finite_value(value))
            return fail_outcome("the differentiated samples are not representable");

    Trace out = trace_with_samples(input, std::move(values));
    out.quantity = quantity;
    out.unit = unit;
    json parameters = json::object();
    parameters["method"] = "central_difference";
    parameters["input_unit"] = trace_units(input);
    parameters["output_unit"] = trace_units(out);
    return success(std::move(out), parameters);
}

}  // namespace

OperationOutcome apply_operation(const Trace& input, const ProcessingOperation& operation,
                                 const std::function<bool()>& stop) {
    return std::visit(
        [&](const auto& value) -> OperationOutcome {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, CropOptions>)
                return apply_crop(input, value);
            else if constexpr (std::is_same_v<T, DetrendOptions>)
                return apply_detrend(input, value, stop);
            else if constexpr (std::is_same_v<T, ButterworthOptions>)
                return apply_butterworth(input, value, stop);
            else if constexpr (std::is_same_v<T, IntegrationOptions>)
                return apply_integrate(input, value, stop);
            else if constexpr (std::is_same_v<T, DifferentiationOptions>)
                return apply_differentiate(input, stop);
            else if constexpr (std::is_same_v<T, ResampleOptions>)
                return apply_resample(input, value, stop);
        },
        operation);
}

}  // namespace gmtools::detail
