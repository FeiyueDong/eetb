#pragma once

#include "gmtools/processing.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gmtools::detail {

struct FilterCoefficients {
    std::vector<double> b;  // numerator, ascending powers of z^-1
    std::vector<double> a;  // denominator, a[0] == 1
};

// Designs a digital Butterworth filter with a bilinear transform (T = 2). The
// returned coefficients are normalised to a[0] == 1 and keep the analog unity
// gain point. Returns nullopt for parameters outside the supported range.
std::optional<FilterCoefficients> design_butterworth(FilterMode mode, int order, double cutoff_hz, double low_hz,
                                                     double high_hz, double sampling_rate_hz);

// Runs the filter forward (causal, zero initial state) or forward-backward with
// odd-reflection padding and a steady-state initial condition. Returns false if
// the coefficients or the result are not finite, or when the caller stopped it.
bool filter_signal(std::vector<double>& samples, const FilterCoefficients& coefficients, bool zero_phase,
                   const std::function<bool()>& stop);

// Length of the odd-reflection padding used by zero-phase filtering.
std::size_t filter_padding_length(const FilterCoefficients& coefficients);

inline Trace trace_with_samples(const Trace& input, std::vector<double> samples) {
    return {input.name, std::move(samples), input.dt_seconds, input.relative_start_seconds,
            input.start_time, input.quantity, input.unit, input.attributes};
}

struct OperationOutcome {
    Trace trace;
    std::string parameters;  // JSON object with the actual parameters
    std::string error;       // "cancelled" marks a cooperative stop
};

OperationOutcome apply_operation(const Trace& trace, const ProcessingOperation& operation,
                                 const std::function<bool()>& stop);

// Linear interpolation onto a new uniform sampling rate; implemented in
// resample.cpp together with the optional anti-alias stage.
OperationOutcome apply_resample(const Trace& trace, const ResampleOptions& options,
                                const std::function<bool()>& stop);

}  // namespace gmtools::detail
