#include "processing_detail.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

namespace gmtools::detail {
namespace {

using Complex = std::complex<double>;
constexpr double pi = 3.14159265358979323846;

std::vector<Complex> multiply(const std::vector<Complex>& left, const std::vector<Complex>& right) {
    std::vector<Complex> result(left.size() + right.size() - 1, Complex{});
    for (std::size_t i = 0; i < left.size(); ++i)
        for (std::size_t j = 0; j < right.size(); ++j)
            result[i + j] += left[i] * right[j];
    return result;
}

std::vector<Complex> from_roots(const std::vector<Complex>& roots) {
    std::vector<Complex> polynomial{Complex{1.0}};
    for (const Complex root : roots)
        polynomial = multiply(polynomial, {-root, Complex{1.0}});
    return polynomial;
}

std::vector<double> real_part(const std::vector<Complex>& values) {
    std::vector<double> result(values.size());
    for (std::size_t i = 0; i < values.size(); ++i)
        result[i] = values[i].real();
    return result;
}

std::vector<double> binomial_row(int degree, double sign) {
    std::vector<double> row(static_cast<std::size_t>(degree) + 1, 0.0);
    double coefficient = 1.0;
    for (int k = 0; k <= degree; ++k) {
        row[static_cast<std::size_t>(k)] = coefficient;
        coefficient = coefficient * static_cast<double>(degree - k) / static_cast<double>(k + 1);
    }
    if (sign < 0.0) {
        for (int k = 1; k <= degree; k += 2)
            row[static_cast<std::size_t>(k)] = -row[static_cast<std::size_t>(k)];
    }
    return row;
}

// s = (1 - w) / (1 + w) with w = z^-1, so one s^i term becomes
// (1-w)^i (1+w)^(degree-i) after multiplying numerator and denominator by
// (1+w)^degree. The returned vectors are ascending in w.
void bilinear(const std::vector<double>& numerator, const std::vector<double>& denominator,
              std::vector<double>& b, std::vector<double>& a) {
    const int degree = static_cast<int>(denominator.size()) - 1;
    b.assign(denominator.size(), 0.0);
    a.assign(denominator.size(), 0.0);
    for (std::size_t i = 0; i < numerator.size(); ++i) {
        std::vector<double> expansion = binomial_row(static_cast<int>(i), -1.0);
        const std::vector<double> other = binomial_row(degree - static_cast<int>(i), 1.0);
        // Convolution of (1-w)^i and (1+w)^(degree-i).
        std::vector<double> combined(i + other.size(), 0.0);
        for (std::size_t k = 0; k < expansion.size(); ++k)
            for (std::size_t j = 0; j < other.size(); ++j)
                combined[k + j] += expansion[k] * other[j];
        for (std::size_t k = 0; k < combined.size() && k < b.size(); ++k)
            b[k] += numerator[i] * combined[k];
    }
    for (std::size_t i = 0; i < denominator.size(); ++i) {
        std::vector<double> expansion = binomial_row(static_cast<int>(i), -1.0);
        const std::vector<double> other = binomial_row(degree - static_cast<int>(i), 1.0);
        std::vector<double> combined(i + other.size(), 0.0);
        for (std::size_t k = 0; k < expansion.size(); ++k)
            for (std::size_t j = 0; j < other.size(); ++j)
                combined[k + j] += expansion[k] * other[j];
        for (std::size_t k = 0; k < combined.size() && k < a.size(); ++k)
            a[k] += denominator[i] * combined[k];
    }
}

bool solve_linear(std::vector<std::vector<double>> matrix, std::vector<double> rhs, std::vector<double>& solution) {
    const std::size_t n = rhs.size();
    for (std::size_t column = 0; column < n; ++column) {
        std::size_t pivot = column;
        for (std::size_t row = column + 1; row < n; ++row)
            if (std::abs(matrix[row][column]) > std::abs(matrix[pivot][column]))
                pivot = row;
        if (!(std::abs(matrix[pivot][column]) > 1e-300) || !std::isfinite(matrix[pivot][column]))
            return false;
        std::swap(matrix[column], matrix[pivot]);
        std::swap(rhs[column], rhs[pivot]);
        for (std::size_t row = column + 1; row < n; ++row) {
            const double factor = matrix[row][column] / matrix[column][column];
            if (!std::isfinite(factor))
                return false;
            for (std::size_t k = column; k < n; ++k)
                matrix[row][k] -= factor * matrix[column][k];
            rhs[row] -= factor * rhs[column];
        }
    }
    solution.assign(n, 0.0);
    for (std::size_t index = n; index-- > 0;) {
        double value = rhs[index];
        for (std::size_t k = index + 1; k < n; ++k)
            value -= matrix[index][k] * solution[k];
        if (!(std::abs(matrix[index][index]) > 0.0))
            return false;
        solution[index] = value / matrix[index][index];
        if (!std::isfinite(solution[index]))
            return false;
    }
    return true;
}

// Steady-state state vector for a constant unit input (SciPy's lfilter_zi), so
// the padded forward pass starts without a step transient.
std::vector<double> initial_state(const std::vector<double>& b, const std::vector<double>& a) {
    // Steady state of the transposed direct form II structure for a unit
    // constant input: y0 = sum(b)/sum(a), then solve the triangular system
    // s[k] = b[k+1] - a[k+1]*y0 + s[k+1] from the last delay upwards.
    const std::size_t order = std::max(b.size(), a.size()) - 1;
    if (order == 0)
        return {};
    auto coefficient = [](const std::vector<double>& values, std::size_t index) {
        return index < values.size() ? values[index] : 0.0;
    };
    double numerator_sum = 0.0;
    for (std::size_t k = 0; k <= order; ++k)
        numerator_sum += coefficient(b, k);
    double denominator_sum = 0.0;
    for (std::size_t k = 0; k <= order; ++k)
        denominator_sum += coefficient(a, k);
    if (!(std::abs(denominator_sum) > 0.0) || !std::isfinite(denominator_sum) || !std::isfinite(numerator_sum))
        return {};
    const double steady = numerator_sum / denominator_sum;
    std::vector<double> state(order, 0.0);
    double next = 0.0;
    for (std::size_t k = order; k-- > 0;) {
        state[k] = coefficient(b, k + 1) - coefficient(a, k + 1) * steady + next;
        if (!std::isfinite(state[k]))
            return {};
        next = state[k];
    }
    return state;
}

bool run_filter(const std::vector<double>& b, const std::vector<double>& a, const std::vector<double>& input,
                std::vector<double>& output, std::vector<double>& state, const std::function<bool()>& stop) {
    const std::size_t order = std::max(b.size(), a.size()) - 1;
    auto coefficient = [](const std::vector<double>& values, std::size_t index) {
        return index < values.size() ? values[index] : 0.0;
    };
    output.resize(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (stop && (i % 4096) == 0 && stop())
            return false;
        const double sample = input[i];
        double value = coefficient(b, 0) * sample;
        if (order > 0)
            value += state[0];
        for (std::size_t k = 0; k + 1 < order; ++k)
            state[k] = coefficient(b, k + 1) * sample - coefficient(a, k + 1) * value + state[k + 1];
        if (order > 0)
            state[order - 1] = coefficient(b, order) * sample - coefficient(a, order) * value;
        if (!std::isfinite(value))
            return false;
        output[i] = value;
    }
    return true;
}

std::vector<double> odd_reflection_pad(const std::vector<double>& samples, std::size_t padding) {
    const std::size_t n = samples.size();
    std::vector<double> padded(n + 2 * padding, 0.0);
    for (std::size_t i = 0; i < padding; ++i)
        padded[i] = 2.0 * samples[0] - samples[padding - i];
    std::copy(samples.begin(), samples.end(), padded.begin() + static_cast<std::ptrdiff_t>(padding));
    for (std::size_t i = 0; i < padding; ++i)
        padded[padding + n + i] = 2.0 * samples[n - 1] - samples[n - 2 - i];
    return padded;
}

}  // namespace

std::size_t filter_padding_length(const FilterCoefficients& coefficients) {
    return 3 * std::max(coefficients.a.size(), coefficients.b.size());
}

std::optional<FilterCoefficients> design_butterworth(FilterMode mode, int order, double low_hz, double high_hz,
                                                     double sampling_rate_hz) {
    const double low = low_hz > 0.0 ? low_hz : high_hz;
    const double high = high_hz > 0.0 ? high_hz : low_hz;
    if (order < 1 || order > 4 || !std::isfinite(sampling_rate_hz) || !(sampling_rate_hz > 0.0))
        return std::nullopt;
    const double nyquist = 0.5 * sampling_rate_hz;
    const bool band = mode == FilterMode::BandPass || mode == FilterMode::BandStop;
    if (!band) {
        const double cutoff = mode == FilterMode::LowPass ? low : high;
        if (!std::isfinite(cutoff) || !(cutoff > 0.0) || !(cutoff < nyquist))
            return std::nullopt;
    } else {
        if (!std::isfinite(low) || !std::isfinite(high) || !(low > 0.0) || !(low < nyquist) ||
            !(high > 0.0) || !(high < nyquist) || !(low < high))
            return std::nullopt;
    }

    std::vector<Complex> poles;
    poles.reserve(static_cast<std::size_t>(order) * (band ? 2u : 1u));
    for (int k = 0; k < order; ++k) {
        const double angle = pi * (2.0 * static_cast<double>(k) + static_cast<double>(order) + 1.0) /
                             (2.0 * static_cast<double>(order));
        poles.emplace_back(std::cos(angle), std::sin(angle));
    }

    std::vector<Complex> analog_poles;
    std::vector<Complex> analog_zeros;
    double gain = 1.0;
    if (mode == FilterMode::LowPass) {
        const double omega = std::tan(pi * low / sampling_rate_hz);
        gain = std::pow(omega, order);
        for (const Complex pole : poles)
            analog_poles.push_back(omega * pole);
    } else if (mode == FilterMode::HighPass) {
        const double omega = std::tan(pi * high / sampling_rate_hz);
        for (const Complex pole : poles)
            analog_poles.push_back(omega / pole);
        for (int k = 0; k < order; ++k)
            analog_zeros.emplace_back(0.0, 0.0);
    } else {
        const double omega_low = std::tan(pi * low / sampling_rate_hz);
        const double omega_high = std::tan(pi * high / sampling_rate_hz);
        const double bandwidth = omega_high - omega_low;
        const double centre = std::sqrt(omega_low * omega_high);
        if (!(bandwidth > 0.0) || !(centre > 0.0))
            return std::nullopt;
        if (mode == FilterMode::BandPass) {
            gain = std::pow(bandwidth, order);
            for (int k = 0; k < order; ++k)
                analog_zeros.emplace_back(0.0, 0.0);
            for (const Complex pole : poles) {
                const Complex linear = bandwidth * pole;
                const Complex discriminant = std::sqrt(linear * linear - 4.0 * centre * centre);
                analog_poles.push_back(0.5 * (linear + discriminant));
                analog_poles.push_back(0.5 * (linear - discriminant));
            }
        } else {
            for (int k = 0; k < order; ++k) {
                analog_zeros.emplace_back(0.0, centre);
                analog_zeros.emplace_back(0.0, -centre);
            }
            for (const Complex pole : poles) {
                const Complex linear = bandwidth / pole;
                const Complex discriminant = std::sqrt(linear * linear - 4.0 * centre * centre);
                analog_poles.push_back(0.5 * (linear + discriminant));
                analog_poles.push_back(0.5 * (linear - discriminant));
            }
        }
    }

    std::vector<double> numerator = real_part(from_roots(analog_zeros));
    std::vector<double> denominator = real_part(from_roots(analog_poles));
    if (numerator.empty())
        numerator = {1.0};
    for (double& value : numerator)
        value *= gain;
    if (denominator.empty())
        return std::nullopt;
    for (const double value : numerator)
        if (!std::isfinite(value))
            return std::nullopt;
    for (const double value : denominator)
        if (!std::isfinite(value))
            return std::nullopt;

    FilterCoefficients coefficients;
    bilinear(numerator, denominator, coefficients.b, coefficients.a);
    const double leading = coefficients.a.empty() ? 0.0 : coefficients.a[0];
    if (!(std::abs(leading) > 0.0) || !std::isfinite(leading))
        return std::nullopt;
    for (double& value : coefficients.b) {
        value /= leading;
        if (!std::isfinite(value))
            return std::nullopt;
    }
    for (double& value : coefficients.a) {
        value /= leading;
        if (!std::isfinite(value))
            return std::nullopt;
    }
    coefficients.a[0] = 1.0;
    return coefficients;
}

bool filter_signal(std::vector<double>& samples, const FilterCoefficients& coefficients, bool zero_phase,
                   const std::function<bool()>& stop) {
    if (samples.empty())
        return true;
    std::vector<double> b = coefficients.b;
    std::vector<double> a = coefficients.a;
    const double leading = a.empty() ? 0.0 : a[0];
    if (!(std::abs(leading) > 0.0))
        return false;
    for (double& value : b)
        value /= leading;
    for (double& value : a)
        value /= leading;
    a[0] = 1.0;

    if (!zero_phase) {
        std::vector<double> output;
        std::vector<double> state(std::max(b.size(), a.size()) - 1, 0.0);
        if (!run_filter(b, a, samples, output, state, stop))
            return false;
        samples = std::move(output);
        return true;
    }

    const std::size_t padding = filter_padding_length(coefficients);
    if (samples.size() <= padding)
        return false;
    const std::vector<double> state = initial_state(b, a);
    if (!state.empty() && !std::isfinite(state[0]))
        return false;

    std::vector<double> forward;
    std::vector<double> padded = odd_reflection_pad(samples, padding);
    std::vector<double> forward_state = state;
    for (double& value : forward_state)
        value *= padded.front();
    if (!run_filter(b, a, padded, forward, forward_state, stop))
        return false;

    std::reverse(forward.begin(), forward.end());
    std::vector<double> backward;
    std::vector<double> backward_state = state;
    for (double& value : backward_state)
        value *= forward.front();
    if (!run_filter(b, a, forward, backward, backward_state, stop))
        return false;
    std::reverse(backward.begin(), backward.end());

    samples.assign(backward.begin() + static_cast<std::ptrdiff_t>(padding),
                   backward.begin() + static_cast<std::ptrdiff_t>(padding + samples.size()));
    for (const double value : samples)
        if (!std::isfinite(value))
            return false;
    return true;
}

}  // namespace gmtools::detail
