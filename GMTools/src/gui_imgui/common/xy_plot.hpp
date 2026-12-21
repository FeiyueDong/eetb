#pragma once

#include "common/axis.hpp"
#include "common/plot_series.hpp"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace gmtools::imgui {

// Data-identity-scoped statistics for one explicit XY series. The GUI computes
// this once per result/version and reuses it across frames; the free functions
// below also remain available for callers that do not need caching.
struct XySeriesInfo {
    std::size_t count{0};
    bool monotonic_x{false};
    std::optional<std::pair<double, double>> x_domain_linear;
    std::optional<std::pair<double, double>> x_domain_log;
    std::optional<std::pair<double, double>> y_domain_linear;
    std::optional<std::pair<double, double>> y_domain_log;
};

XySeriesInfo analyze_xy_series(const std::vector<double>& x,
                               const std::vector<double>& y);

// Indices of finite points that are valid for the requested axis modes.
// Sorted by source index, so contiguous runs preserve line breaks.
std::vector<std::size_t> xy_valid_indices(const std::vector<double>& x,
                                          const std::vector<double>& y,
                                          bool log_x, bool log_y);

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

std::vector<PlotSeries> build_xy_display_series_cached(
    const std::vector<double>& x, const std::vector<double>& y, const AxisView& x_axis,
    bool log_y, int pixel_width, const XySeriesInfo& info,
    const std::vector<std::size_t>& valid_indices, bool* truncated = nullptr);

std::optional<std::pair<double, double>> visible_xy_y_range(
    const std::vector<double>& x, const std::vector<double>& y, const AxisView& x_axis,
    bool log_y);

std::optional<std::pair<double, double>> visible_xy_y_range_cached(
    const std::vector<double>& x, const std::vector<double>& y, const AxisView& x_axis,
    bool log_y, const XySeriesInfo& info,
    const std::vector<std::size_t>& valid_indices);

// Nearest visible valid sample based on the complete result, not the display
// reduction. Returns the source index.
std::optional<std::size_t> nearest_xy_sample(const std::vector<double>& x,
                                             const std::vector<double>& y,
                                             const AxisView& x_axis, bool log_y,
                                             double value);

std::optional<std::size_t> nearest_xy_sample_cached(
    const std::vector<double>& x, const std::vector<double>& y, const AxisView& x_axis,
    bool log_y, double value, const XySeriesInfo& info,
    const std::vector<std::size_t>& valid_indices);

}  // namespace gmtools::imgui
