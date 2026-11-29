#pragma once

#include "plot_range.hpp"

#include <QPointF>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace gmtools::gui {

// Builds the display polyline for one curve inside the visible range. The
// result contains real sample coordinates only: when the visible samples
// outnumber the pixel budget the function keeps the first, last, minimum and
// maximum real sample of every horizontal bucket, in original sample order.
// A non-finite y marks a break so the caller can lift the pen.
std::vector<QPointF> display_points(std::span<const double> x, std::span<const double> y, const AxisView& x_axis,
                                    int pixel_width, bool ordered);

// Index of the visible sample closest to `value` (used for the cursor readout),
// or nullopt when no sample is visible.
std::optional<std::size_t> nearest_visible(std::span<const double> x, const AxisView& x_axis, double value);

// True when the abscissae are already sorted; callers check once when binding
// data instead of on every repaint.
bool monotonic_x(std::span<const double> x);

}  // namespace gmtools::gui
