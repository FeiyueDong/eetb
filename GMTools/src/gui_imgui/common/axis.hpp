#pragma once

namespace gmtools::imgui {

// Axis range model shared by the time-history plot and the later analysis
// pages. Wheel zoom, drag pan and programmatic changes go through AxisView so
// the same limits and the same safe handling of degenerate ranges apply.
class AxisView {
public:
    double full_min{0.0};
    double full_max{1.0};
    double view_min{0.0};
    double view_max{1.0};
    double min_span{0.0};
    bool logarithmic{false};

    // Replaces the complete domain and resets the view to it.
    void set_full(double lower, double upper);
    void reset();

    bool valid() const;
    double width() const;
    bool contains(double value) const;

    // Both return false when the candidate cannot be represented, leaving the
    // previous view untouched.
    bool set_view(double lower, double upper);
    bool set_logarithmic(bool enabled);

    // Multiplies the visible span by `factor` (below one zooms in) around
    // `anchor`, which must lie inside the complete domain.
    bool zoom(double anchor, double factor);
    // Shifts the view by `fraction` of its current span.
    bool pan(double fraction);

    double transform(double value) const;
    double inverse(double value) const;

private:
    bool apply(double lower, double upper, double anchor);
};

} // namespace gmtools::imgui
