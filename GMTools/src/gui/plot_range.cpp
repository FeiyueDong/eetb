#include "plot_range.hpp"

#include <algorithm>
#include <cmath>

namespace gmtools::gui {
namespace {

constexpr double tiny_span_ratio = 1e-4;

double transformed_span(const AxisView& axis) {
    return axis.transform(axis.full_max) - axis.transform(axis.full_min);
}

}  // namespace

void AxisView::set_full(double lower, double upper) {
    if (!std::isfinite(lower) || !std::isfinite(upper) || !(upper > lower)) {
        // Degenerate input still needs a finite, strictly increasing domain:
        // a single value or a constant curve gets a small symmetric window.
        const double centre = std::isfinite(lower) ? lower : (std::isfinite(upper) ? upper : 0.0);
        const double pad = std::max({std::abs(centre), 1.0}) * 1e-3;
        lower = centre - pad;
        upper = centre + pad;
    }
    full_min = lower;
    full_max = upper;
    if (!(min_span > 0.0) || !std::isfinite(min_span))
        min_span = (upper - lower) * tiny_span_ratio;
    min_span = std::min(min_span, upper - lower);
    view_min = lower;
    view_max = upper;
}

void AxisView::reset() {
    view_min = full_min;
    view_max = full_max;
}

bool AxisView::valid() const {
    return std::isfinite(view_min) && std::isfinite(view_max) && view_max > view_min;
}

double AxisView::width() const {
    return view_max - view_min;
}

bool AxisView::contains(double value) const {
    return value >= view_min && value <= view_max;
}

bool AxisView::set_view(double lower, double upper) {
    return apply(lower, upper, 0.5 * (view_min + view_max));
}

bool AxisView::set_logarithmic(bool enabled) {
    if (enabled && !(full_min > 0.0)) {
        // A real zero or negative value cannot be shown on a log axis; refuse
        // the mode instead of substituting a tiny positive placeholder.
        return false;
    }
    logarithmic = enabled;
    reset();
    return true;
}

bool AxisView::zoom(double anchor, double factor) {
    if (!valid() || !std::isfinite(anchor) || !std::isfinite(factor) || factor <= 0.0)
        return false;
    if (logarithmic && !(anchor > 0.0))
        return false;
    const double low = transform(view_min);
    const double high = transform(view_max);
    const double width = high - low;
    const double target = std::clamp(transform(anchor), low, high);
    const double left_fraction = width > 0.0 ? (target - low) / width : 0.5;
    const double new_width = width * factor;
    if (!std::isfinite(new_width))
        return false;
    const double new_low = target - left_fraction * new_width;
    return apply(inverse(new_low), inverse(new_low + new_width), anchor);
}

bool AxisView::pan(double fraction) {
    if (!valid() || !std::isfinite(fraction) || fraction == 0.0)
        return false;
    // Pan by a fraction of the visible span measured in the active axis space,
    // so a decade on a log axis moves by a decade rather than by a fixed
    // number of Hz.
    const double low = transform(view_min);
    const double high = transform(view_max);
    const double shift = (high - low) * fraction;
    if (!std::isfinite(shift))
        return false;
    return apply(inverse(low + shift), inverse(high + shift), 0.5 * (view_min + view_max));
}

double AxisView::transform(double value) const {
    return logarithmic ? std::log10(value) : value;
}

double AxisView::inverse(double value) const {
    return logarithmic ? std::pow(10.0, value) : value;
}

bool AxisView::apply(double lower, double upper, double) {
    if (!std::isfinite(lower) || !std::isfinite(upper) || !(upper > lower))
        return false;
    if (logarithmic && (!(lower > 0.0) || !(upper > 0.0)))
        return false;

    const double full_low = transform(full_min);
    const double full_high = transform(full_max);
    const double full_width = full_high - full_low;
    double low = transform(lower);
    double high = transform(upper);
    double span = high - low;
    const double minimum = logarithmic ? std::max(transformed_span(*this) * tiny_span_ratio, 1e-12) : min_span;
    span = std::clamp(span, std::min(minimum, full_width), full_width);
    if (!std::isfinite(span) || !(span > 0.0))
        return false;
    if (span >= full_width) {
        reset();
        return true;
    }
    // Keep the requested left edge where possible and clamp it so the view
    // never leaves the complete domain.
    low = std::clamp(low, full_low, full_high - span);
    view_min = inverse(low);
    view_max = inverse(low + span);
    return valid();
}

}  // namespace gmtools::gui
