#pragma once

#include "common/axis.hpp"
#include "common/plot_series.hpp"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace gmtools::imgui {

// Domain of finite x coordinates (positive only for a logarithmic axis).
std::optional<std::pair<double, double>> xy_x_domain(const std::vector<double>& x,
                                                     bool logarithmic);

bool set_xy_axis(AxisView& axis, double lower, double upper, bool logarithmic);

// Builds display polylines for explicit XY data. Non-finite samples, non-positive
// values required by a log axis and samples outside the visible x range break the
// polyline; nothing is interpolated or replaced by zero. Long runs are reduced
// with first/min/max/last samples per transformed-x screen bucket.
std::vector<PlotSeries> build_xy_display_series(const std::vector<double>& x,
                                                const std::vector<double>& y,
                                                const AxisView& x_axis, bool log_y,
                                                int pixel_width, bool* truncated = nullptr);

std::optional<std::pair<double, double>> visible_xy_y_range(
    const std::vector<double>& x, const std::vector<double>& y, const AxisView& x_axis,
    bool log_y);

// Nearest visible valid sample based on the complete result, not the display
// reduction. Returns the source index.
std::optional<std::size_t> nearest_xy_sample(const std::vector<double>& x,
                                             const std::vector<double>& y,
                                             const AxisView& x_axis, bool log_y,
                                             double value);

}  // namespace gmtools::imgui
