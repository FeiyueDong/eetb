#pragma once

#include "common/axis.hpp"
#include "gmtools/gmtools.hpp"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace gmtools::imgui {

struct PlotSeries {
    // Real sample coordinates only. A series is one contiguous finite run.
    std::vector<double> x;
    std::vector<double> y;
};

// True when the trace provides a usable sampling interval and should be drawn
// against elapsed time from its first sample rather than sample indices.
bool trace_uses_time(const Trace& trace);

double trace_x_at(const Trace& trace, std::size_t index, bool time_mode, double x_offset = 0.0);

// Full horizontal domain covered by the samples (0 .. elapsed span or n-1).
void trace_x_domain(const Trace& trace, bool time_mode, double& lower, double& upper,
                    double x_offset = 0.0);

// Builds the display polylines for the visible range. Small ranges use raw
// samples; large ranges keep the first, last, minimum and maximum real sample
// of every horizontal bucket. Non-finite samples split the line and are never
// replaced by zero. With dense invalid samples the global view caps both the
// number of visible finite runs and total displayed points; zooming in restores
// the raw finite runs. Set `truncated` when the caller wants to know that the
// display was conservatively reduced.
std::vector<PlotSeries> build_display_series(const Trace& trace, bool time_mode,
                                             const AxisView& axis, int pixel_width,
                                             double x_offset = 0.0, bool* truncated = nullptr);

// Index of the visible sample closest to `value`, or nullopt when no sample
// lies in the visible range.
std::optional<std::size_t> nearest_visible_sample(const Trace& trace, bool time_mode,
                                                  const AxisView& axis, double value,
                                                  double x_offset = 0.0);

// Finite minimum and maximum over samples visible in the current x range.
std::optional<std::pair<double, double>> visible_finite_range(const Trace& trace, bool time_mode,
                                                              const AxisView& axis,
                                                              double x_offset = 0.0);

} // namespace gmtools::imgui
