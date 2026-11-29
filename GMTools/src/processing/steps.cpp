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

bool finite_value(double value) { return std::isfinite(value); }

std::string fail(std::string message) { return message; }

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

OperationOutcome apply_crop(const Trace& input, const CropOptions& options) {
    const std::size_t count = input.samples.size();
    if (count == 0)
        return fail_outcome("the channel has no samples");
    const double dt = input.dt_seconds.value_or(0.0);
    const bool by_time = options.start_seconds || options.end_seconds;
    if (by_time && !(dt > 0.0))
        return fail_outcome("cropping by time needs a sampling interval");

    std::size_t first = 1;
    std::size_t last = count;
    if (options.first_sample)
        first = *options.first_sample;
    else if (options.start_seconds)
        first = static_cast<std::size_t>(std::ceil(*options.start_seconds / dt)) + 1;
    if (options.last_sample)
        last = *options.last_sample;
    else if (options.end_seconds)
        last = static_cast<std::size_t>(std::floor(*options.end_seconds / dt)) + 1;

    if (first < 1 || last < first || last > count)
        return fail_outcome("the crop range " + std::to_string(first) + ".." + std::to_string(last) +
                            " is outside the channel (" + std::to_string(count) + " samples)");

    Trace out = input;
    out.samples.assign(input.samples.begin() + static_cast<std::ptrdiff_t>(first - 1),
                       input.samples.begin() + static_cast<std::ptrdiff_t>(last));
    if (dt > 0.0) {
        const double offset = static_cast<double>(first - 1) * dt;
        if (out.relative_start_seconds)
            out.relative_start_seconds = *out.relative_start_seconds + offset;
        else
            out.relative_start_seconds = offset;
        if (out.start_time)
            out.start_time = *out.start_time + std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                  std::chrono::duration<double>(offset));
    }
    json parameters = json::object();
    parameters["first_sample"] = first;
    parameters["last_sample"] = last;
    return success(std::move(out), parameters);
}

OperationOutcome apply_remove_mean(const Trace& input) {
    if (input.samples.empty())
        return fail_outcome("the channel has no samples");
    long double sum = 0.0L;
    for (const double value : input.samples) {
        if (!finite_value(value))
            return fail_outcome("the channel contains a non-finite sample");
        sum += static_cast<long double>(value);
    }
    const double mean = static_cast<double>(sum / static_cast<long double>(input.samples.size()));
    if (!finite_value(mean))
        return fail_outcome("the mean is not representable");
    Trace out = input;
    for (double& value : out.samples) {
        value -= mean;
        if (!finite_value(value))
            return fail_outcome("the demeaned samples are not representable");
    }
    json parameters = json::object();
    parameters["mean"] = mean;
    return success(std::move(out), parameters);
}

OperationOutcome apply_detrend(const Trace& input, const DetrendOptions& options) {
    if (input.samples.empty())
        return fail_outcome("the channel has no samples");
    if (options.order != 0 && options.order != 1)
        return fail_outcome("detrending supports a constant (0) or linear (1) model");
    if (options.order == 0)
        return apply_remove_mean(input);

    const std::size_t count = input.samples.size();
    if (count < 2)
        return fail_outcome("linear detrending needs at least two samples");
    const double dt = input.dt_seconds.value_or(1.0);
    const double centre = 0.5 * static_cast<double>(count - 1) * dt;
    long double mean_t = 0.0L;
    long double mean_x = 0.0L;
    for (std::size_t i = 0; i < count; ++i) {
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
    if (!input.dt_seconds || !(*input.dt_seconds > 0.0))
        return fail_outcome("filtering needs a sampling interval");
    const double sampling_rate = 1.0 / *input.dt_seconds;
    const std::optional<FilterCoefficients> coefficients =
        design_butterworth(options.mode, options.order, options.low_hz, options.high_hz, sampling_rate);
    if (!coefficients)
        return fail_outcome("the filter parameters are outside the supported range for this sampling rate");
    std::vector<double> samples = input.samples;
    if (!filter_signal(samples, *coefficients, options.zero_phase, stop)) {
        if (stop && stop())
            return fail_outcome("cancelled");
        return fail_outcome("the filtered samples are not representable");
    }
    Trace out = input;
    out.samples = std::move(samples);
    json parameters = json::object();
    parameters["mode"] = std::string(name(options.mode));
    parameters["order"] = options.order;
    if (options.mode == FilterMode::LowPass || options.mode == FilterMode::BandPass)
        parameters["low_hz"] = options.low_hz;
    if (options.mode == FilterMode::HighPass || options.mode == FilterMode::BandPass)
        parameters["high_hz"] = options.high_hz;
    if (options.mode == FilterMode::HighPass)
        parameters["cutoff_hz"] = options.high_hz;
    if (options.mode == FilterMode::LowPass)
        parameters["cutoff_hz"] = options.low_hz;
    parameters["zero_phase"] = options.zero_phase;
    parameters["sampling_rate_hz"] = sampling_rate;
    return success(std::move(out), parameters);
}

OperationOutcome apply_integrate(const Trace& input, const IntegrationOptions& options) {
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
        values[i] = values[i - 1] + 0.5 * dt * (samples[i - 1] + samples[i]);
        if (!finite_value(values[i]))
            return fail_outcome("the integrated samples are not representable");
    }

    Trace out = input;
    out.samples = std::move(values);
    out.quantity = quantity;
    out.unit = unit;
    json parameters = json::object();
    parameters["initial_value"] = options.initial_value;
    parameters["input_unit"] = trace_units(input);
    parameters["output_unit"] = trace_units(out);
    return success(std::move(out), parameters);
}

OperationOutcome apply_differentiate(const Trace& input) {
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
        samples[i] = input.samples[i] * *factor;
        if (!finite_value(samples[i]))
            return fail_outcome("the channel contains a non-finite sample");
    }

    const double dt = *input.dt_seconds;
    std::vector<double> values(count, 0.0);
    values[0] = (samples[1] - samples[0]) / dt;
    values[count - 1] = (samples[count - 1] - samples[count - 2]) / dt;
    for (std::size_t i = 1; i + 1 < count; ++i)
        values[i] = (samples[i + 1] - samples[i - 1]) / (2.0 * dt);
    for (const double value : values)
        if (!finite_value(value))
            return fail_outcome("the differentiated samples are not representable");

    Trace out = input;
    out.samples = std::move(values);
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
            else if constexpr (std::is_same_v<T, RemoveMeanOptions>)
                return apply_remove_mean(input);
            else if constexpr (std::is_same_v<T, DetrendOptions>)
                return apply_detrend(input, value);
            else if constexpr (std::is_same_v<T, ButterworthOptions>)
                return apply_butterworth(input, value, stop);
            else if constexpr (std::is_same_v<T, IntegrationOptions>)
                return apply_integrate(input, value);
            else if constexpr (std::is_same_v<T, DifferentiationOptions>)
                return apply_differentiate(input);
            else if constexpr (std::is_same_v<T, ResampleOptions>)
                return apply_resample(input, value, stop);
        },
        operation);
}

}  // namespace gmtools::detail
