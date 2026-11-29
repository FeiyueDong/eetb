#include "plot_points.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace gmtools::gui {
namespace {

bool ascending(std::span<const double> values) {
    if (values.size() < 2)
        return true;
    for (std::size_t i = 1; i < values.size(); ++i)
        if (!(values[i] >= values[i - 1]))
            return false;
    return true;
}

}  // namespace

std::vector<QPointF> display_points(std::span<const double> x, std::span<const double> y, const AxisView& axis,
                                    int pixel_width, bool ordered) {
    std::vector<QPointF> result;
    if (x.empty() || x.size() != y.size() || !axis.valid())
        return result;
    std::size_t begin = 0;
    std::size_t end = x.size();
    if (ordered) {
        const auto lower = std::lower_bound(x.begin(), x.end(), axis.view_min);
        const auto upper = std::upper_bound(x.begin(), x.end(), axis.view_max);
        begin = static_cast<std::size_t>(lower - x.begin());
        end = static_cast<std::size_t>(upper - x.begin());
        if (begin > 0)
            --begin;                      // one point to the left keeps the line joined
        if (end < x.size())
            ++end;
    }
    const std::size_t visible = end > begin ? end - begin : 0;
    const std::size_t budget = static_cast<std::size_t>(std::max(pixel_width, 1)) * 2;
    if (visible <= budget) {
        result.reserve(visible);
        for (std::size_t i = begin; i < end; ++i)
            result.emplace_back(x[i], std::isfinite(y[i]) ? y[i] : std::numeric_limits<double>::quiet_NaN());
        return result;
    }

    const double low = axis.transform(axis.view_min);
    const double high = axis.transform(axis.view_max);
    const double span = high - low;
    const int columns = std::max(pixel_width, 1);
    if (!(span > 0.0)) {
        result.emplace_back(x[begin], y[begin]);
        return result;
    }

    struct Bucket {
        std::size_t first{};
        std::size_t last{};
        std::size_t minimum{};
        std::size_t maximum{};
        bool used{};
    };
    std::vector<Bucket> buckets(static_cast<std::size_t>(columns), Bucket{});
    for (std::size_t i = begin; i < end; ++i) {
        if (!std::isfinite(y[i]))
            continue;
        const double position = (axis.transform(x[i]) - low) / span;
        const auto column = static_cast<std::size_t>(std::clamp(position, 0.0, 1.0) * (columns - 1));
        Bucket& bucket = buckets[column];
        if (!bucket.used) {
            bucket = Bucket{i, i, i, i, true};
            continue;
        }
        bucket.last = i;
        if (y[i] < y[bucket.minimum])
            bucket.minimum = i;
        if (y[i] > y[bucket.maximum])
            bucket.maximum = i;
    }

    // Emit the preserved extremes in original sample order, which keeps peaks
    // at their true time instead of at a bucket boundary.
    std::vector<std::size_t> indices;
    indices.reserve(buckets.size() * 4);
    for (const Bucket& bucket : buckets) {
        if (!bucket.used)
            continue;
        std::size_t four[4] = {bucket.first, bucket.minimum, bucket.maximum, bucket.last};
        std::sort(four, four + 4);
        for (const std::size_t index : four)
            if (indices.empty() || indices.back() != index)
                indices.push_back(index);
    }
    result.reserve(indices.size());
    for (const std::size_t index : indices)
        result.emplace_back(x[index], y[index]);
    return result;
}

std::optional<std::size_t> nearest_visible(std::span<const double> x, const AxisView& axis, double value) {
    if (x.empty() || !std::isfinite(value))
        return std::nullopt;
    const auto lower = std::lower_bound(x.begin(), x.end(), axis.view_min);
    if (lower == x.end())
        return std::nullopt;
    const auto upper = std::upper_bound(x.begin(), x.end(), axis.view_max);
    if (lower == upper)
        return std::nullopt;
    const auto first = static_cast<std::size_t>(lower - x.begin());
    const auto last = static_cast<std::size_t>(upper - x.begin());
    // A sorted series only needs the bracketing samples: one comparison in the
    // active axis space replaces a scan of the whole visible window.
    const auto candidate = std::lower_bound(lower, upper, value);
    std::size_t best = first;
    if (candidate != upper) {
        best = static_cast<std::size_t>(candidate - x.begin());
        if (candidate != lower) {
            const auto previous = static_cast<std::size_t>(candidate - x.begin()) - 1;
            if (std::abs(axis.transform(x[previous]) - axis.transform(value)) <
                std::abs(axis.transform(x[best]) - axis.transform(value)))
                best = previous;
        }
    } else {
        best = last - 1;
    }
    return best;
}

bool monotonic_x(std::span<const double> x) {
    return ascending(x);
}

}  // namespace gmtools::gui
