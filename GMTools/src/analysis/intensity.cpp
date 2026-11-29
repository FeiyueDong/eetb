#include "gmtools/analysis.hpp"

#include "core/detail.hpp"

#include <algorithm>
#include <cmath>

namespace gmtools {
namespace {

constexpr double gravity = 9.80665;

std::vector<double> trapezoid(const std::vector<double>& values, double dt) {
    std::vector<double> integral(values.size(), 0.0);
    for (std::size_t i = 1; i < values.size(); ++i)
        integral[i] = integral[i - 1] + 0.5 * dt * (values[i - 1] + values[i]);
    return integral;
}

// Least-squares line through (i*dt, values[i]) subtracted from the series. Both
// the mean and the slope are removed, matching the usual baseline correction.
void remove_linear_trend(std::vector<double>& values, double dt) {
    const auto n = static_cast<long double>(values.size());
    if (values.size() < 2)
        return;
    long double sum_t = 0.0L, sum_v = 0.0L, sum_tt = 0.0L, sum_tv = 0.0L;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const long double t = static_cast<long double>(i) * dt;
        const long double v = values[i];
        sum_t += t;
        sum_v += v;
        sum_tt += t * t;
        sum_tv += t * v;
    }
    const long double denominator = n * sum_tt - sum_t * sum_t;
    if (denominator == 0.0L) {
        const long double mean = sum_v / n;
        for (double& v : values)
            v = static_cast<double>(static_cast<long double>(v) - mean);
        return;
    }
    const long double slope = (n * sum_tv - sum_t * sum_v) / denominator;
    const long double intercept = (sum_v - slope * sum_t) / n;
    for (std::size_t i = 0; i < values.size(); ++i) {
        const long double t = static_cast<long double>(i) * dt;
        values[i] = static_cast<double>(static_cast<long double>(values[i]) - (intercept + slope * t));
    }
}

// Time at which the cumulative energy first reaches `target` (0..total),
// interpolated linearly inside the bracket. Returns nullopt when the energy is
// flat there and no meaningful bracket exists.
std::optional<double> crossing_time(const std::vector<double>& energy, double target, double dt) {
    if (target <= 0.0)
        return 0.0;
    for (std::size_t i = 1; i < energy.size(); ++i) {
        if (energy[i] < target)
            continue;
        const double lower = energy[i - 1];
        const double upper = energy[i];
        const double fraction = upper > lower ? (target - lower) / (upper - lower) : 0.0;
        return (static_cast<double>(i - 1) + std::clamp(fraction, 0.0, 1.0)) * dt;
    }
    return std::nullopt;
}

}  // namespace

IntensityMeasures calculate_intensity(const Trace& trace, const IntensityOptions& options,
                                      Diagnostics& diagnostics) {
    IntensityMeasures result;
    result.source_unit = trace.unit;
    result.scheme = options.integration;
    if (trace.samples.empty()) {
        detail::error(diagnostics, trace.name, "an empty trace has no intensity measures");
        return result;
    }
    for (std::size_t i = 0; i < trace.samples.size(); ++i) {
        if (!std::isfinite(trace.samples[i])) {
            detail::error(diagnostics, trace.name,
                          "sample " + std::to_string(i + 1) + " is not finite; intensity measures need finite samples");
            return result;
        }
    }

    Unit si_unit = Unit::Unknown;
    switch (trace.quantity) {
    case Quantity::Acceleration:
        si_unit = Unit::Mps2;
        break;
    case Quantity::Velocity:
        si_unit = Unit::Mps;
        break;
    case Quantity::Displacement:
        si_unit = Unit::M;
        break;
    default:
        detail::warn(diagnostics, trace.name,
                     "intensity measures need acceleration, velocity or displacement samples; the channel quantity is " +
                         std::string{name(trace.quantity)});
        return result;
    }
    const auto factor = unit_factor(trace.unit, si_unit);
    if (!factor || !(*factor > 0.0) || !std::isfinite(*factor)) {
        detail::error(diagnostics, trace.name,
                      "intensity measures need a known engineering unit; the channel unit is " +
                          std::string{name(trace.unit)});
        return result;
    }

    const bool has_time = trace.dt_seconds && std::isfinite(*trace.dt_seconds) && *trace.dt_seconds > 0.0;
    const double dt = has_time ? *trace.dt_seconds : 0.0;
    const bool can_integrate = has_time && trace.samples.size() >= 2;

    std::vector<double> data(trace.samples.size());
    for (std::size_t i = 0; i < data.size(); ++i)
        data[i] = trace.samples[i] * *factor;

    auto peak_of = [](const std::vector<double>& values, double& peak, std::size_t& index) {
        peak = 0.0;
        index = 0;
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double magnitude = std::abs(values[i]);
            if (magnitude > peak) {
                peak = magnitude;
                index = i;
            }
        }
    };

    if (trace.quantity == Quantity::Acceleration) {
        peak_of(data, result.pga.emplace(0.0), result.peak_index.emplace(0));
        if (has_time)
            result.peak_time_seconds = static_cast<double>(*result.peak_index) * dt;

        if (can_integrate) {
            std::vector<double> absolute(data.size());
            std::vector<double> squared(data.size());
            for (std::size_t i = 0; i < data.size(); ++i) {
                absolute[i] = std::abs(data[i]);
                squared[i] = data[i] * data[i];
            }
            const auto energy = trapezoid(squared, dt);
            const double total_energy = energy.back();
            result.cav = trapezoid(absolute, dt).back();
            result.arias_intensity =
                total_energy > 0.0 ? 3.14159265358979323846 / (2.0 * gravity) * total_energy : 0.0;
            result.cumulative_energy.resize(energy.size());
            if (total_energy > 0.0) {
                for (std::size_t i = 0; i < energy.size(); ++i)
                    result.cumulative_energy[i] = energy[i] / total_energy;
                const auto start_5 = crossing_time(energy, 0.05 * total_energy, dt);
                const auto start_75 = crossing_time(energy, 0.75 * total_energy, dt);
                const auto end_75 = crossing_time(energy, 0.95 * total_energy, dt);
                if (start_5 && end_75)
                    result.significant_duration_5_95 = *end_75 - *start_5;
                if (start_5 && start_75)
                    result.significant_duration_5_75 = *start_75 - *start_5;
            } else {
                detail::warn(diagnostics, trace.name,
                             "the record has zero acceleration energy; significant durations are unavailable");
            }
        }

        if (options.integration != IntegrationScheme::None) {
            if (!can_integrate) {
                detail::warn(diagnostics, trace.name,
                             "integration needs a positive sampling interval and at least two samples; peaks are "
                             "reported without integration");
            } else {
                result.velocity_time = trapezoid(data, dt);
                if (options.integration == IntegrationScheme::TrapezoidDetrend)
                    remove_linear_trend(result.velocity_time, dt);
                result.displacement_time = trapezoid(result.velocity_time, dt);
                if (options.integration == IntegrationScheme::TrapezoidDetrend)
                    remove_linear_trend(result.displacement_time, dt);
                double value = 0.0;
                std::size_t index = 0;
                peak_of(result.velocity_time, value, index);
                result.pgv = value;
                result.pgv_estimated = true;
                peak_of(result.displacement_time, value, index);
                result.pgd = value;
                result.pgd_estimated = true;
                result.integrated = true;
            }
        }
    } else if (trace.quantity == Quantity::Velocity) {
        peak_of(data, result.pgv.emplace(0.0), result.peak_index.emplace(0));
        if (has_time)
            result.peak_time_seconds = static_cast<double>(*result.peak_index) * dt;
        if (options.integration != IntegrationScheme::None) {
            if (!can_integrate) {
                detail::warn(diagnostics, trace.name,
                             "integration needs a positive sampling interval and at least two samples; peaks are "
                             "reported without integration");
            } else {
                result.displacement_time = trapezoid(data, dt);
                if (options.integration == IntegrationScheme::TrapezoidDetrend)
                    remove_linear_trend(result.displacement_time, dt);
                double value = 0.0;
                std::size_t index = 0;
                peak_of(result.displacement_time, value, index);
                result.pgd = value;
                result.pgd_estimated = true;
                result.integrated = true;
            }
        }
    } else {
        peak_of(data, result.pgd.emplace(0.0), result.peak_index.emplace(0));
        if (has_time)
            result.peak_time_seconds = static_cast<double>(*result.peak_index) * dt;
        if (options.integration != IntegrationScheme::None)
            detail::warn(diagnostics, trace.name,
                         "displacement records are not integrated further; the scheme was ignored");
    }

    // Every published measure has to be a finite number; an overflow in the
    // integration or detrend step must fail the calculation instead of leaking a
    // NaN into JSON as if it were a valid result.
    const auto finite_optional = [](const std::optional<double>& value) {
        return !value || std::isfinite(*value);
    };
    if (!finite_optional(result.pga) || !finite_optional(result.pgv) || !finite_optional(result.pgd) ||
        !finite_optional(result.cav) || !finite_optional(result.arias_intensity) ||
        !finite_optional(result.significant_duration_5_75) ||
        !finite_optional(result.significant_duration_5_95)) {
        detail::error(diagnostics, trace.name, "the intensity measures are not representable for this record");
        return IntensityMeasures{};
    }

    result.available = result.pga || result.pgv || result.pgd;
    return result;
}

}  // namespace gmtools
