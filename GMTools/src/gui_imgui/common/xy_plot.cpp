#include "common/xy_plot.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace gmtools::imgui {
namespace {

bool point_visible(double x, double y, const AxisView& axis, bool log_y,
                   bool require_in_x_view, double view_min, double view_max) {
    if (!std::isfinite(x) || !std::isfinite(y))
        return false;
    if (axis.logarithmic && !(x > 0.0))
        return false;
    if (log_y && !(y > 0.0))
        return false;
    if (require_in_x_view && (x < view_min || x > view_max))
        return false;
    return true;
}

void emit_index(PlotSeries& series, const std::vector<double>& x, const std::vector<double>& y,
                std::size_t index) {
    series.x.push_back(x[index]);
    series.y.push_back(y[index]);
}

void emit_raw(PlotSeries& series, const std::vector<double>& x, const std::vector<double>& y,
              std::size_t begin, std::size_t end) {
    for (std::size_t i = begin; i < end; ++i)
        emit_index(series, x, y, i);
}

void emit_capped(PlotSeries& series, const std::vector<double>& x, const std::vector<double>& y,
                 const AxisView& axis, std::size_t begin, std::size_t end, std::size_t quota) {
    const auto length = end - begin;
    if (length <= quota) {
        emit_raw(series, x, y, begin, end);
        return;
    }
    if (quota <= 3) {
        std::vector<std::size_t> chosen;
        if (quota == 1) {
            std::size_t best = begin;
            double magnitude = -1.0;
            for (std::size_t i = begin; i < end; ++i)
                if (std::isfinite(y[i]) && std::abs(y[i]) > magnitude) {
                    magnitude = std::abs(y[i]);
                    best = i;
                }
            chosen.push_back(best);
        } else {
            chosen.push_back(begin);
            chosen.push_back(end - 1);
            if (quota >= 3) {
                std::size_t high = begin, low = begin;
                for (std::size_t i = begin + 1; i < end; ++i) {
                    if (y[i] > y[high])
                        high = i;
                    if (y[i] < y[low])
                        low = i;
                }
                chosen.push_back(high);
                if (quota >= 3)
                    chosen.push_back(low);
            }
            std::sort(chosen.begin(), chosen.end());
            chosen.erase(std::unique(chosen.begin(), chosen.end()), chosen.end());
            if (chosen.size() > quota)
                chosen.resize(quota);
        }
        for (const auto index : chosen)
            emit_index(series, x, y, index);
        return;
    }

    const std::size_t buckets = std::max<std::size_t>(1, quota / 4);
    struct Bucket {
        std::size_t first{};
        std::size_t last{};
        std::size_t minimum{};
        std::size_t maximum{};
        bool used{};
    };
    std::vector<Bucket> collected(buckets);
    const double low = axis.transform(axis.view_min);
    const double high = axis.transform(axis.view_max);
    const double span = high - low;
    for (std::size_t i = begin; i < end; ++i) {
        std::size_t column = 0;
        if (span > 0.0 && std::isfinite(span)) {
            const double position = (axis.transform(std::clamp(x[i], axis.view_min, axis.view_max)) - low) / span;
            column = static_cast<std::size_t>(
                std::clamp(position, 0.0, 1.0) * static_cast<double>(buckets - 1));
        }
        auto& bucket = collected[column];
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
    std::vector<std::size_t> indices;
    indices.reserve(buckets * 4);
    for (const auto& bucket : collected) {
        if (!bucket.used)
            continue;
        std::size_t four[4] = {bucket.first, bucket.minimum, bucket.maximum, bucket.last};
        std::sort(four, four + 4);
        for (const auto index : four)
            if (indices.empty() || indices.back() != index)
                indices.push_back(index);
    }
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    if (indices.size() > quota)
        indices.resize(quota);
    for (const auto index : indices)
        emit_index(series, x, y, index);
}

std::optional<std::pair<double, double>> padded_domain(double minimum, double maximum,
                                                       bool logarithmic) {
    if (!std::isfinite(minimum) || !std::isfinite(maximum))
        return std::nullopt;
    if (!(maximum > minimum)) {
        const double pad = std::max(std::abs(minimum) * 0.05, 1e-9);
        if (logarithmic) {
            minimum = std::max(minimum * 0.9, std::numeric_limits<double>::min());
            maximum = maximum * 1.1;
            if (!(maximum > minimum))
                maximum = minimum * 1.1;
        } else {
            minimum -= pad;
            maximum += pad;
        }
    }
    return std::pair{minimum, maximum};
}

}  // namespace

XySeriesInfo analyze_xy_series(const std::vector<double>& x,
                               const std::vector<double>& y) {
    XySeriesInfo info;
    const auto count = std::min(x.size(), y.size());
    info.count = count;
    if (count == 0)
        return info;

    bool found_x = false, found_x_positive = false;
    bool found_y = false, found_y_positive = false;
    bool all_x_finite = true, strictly_increasing = true;
    double x_min = std::numeric_limits<double>::infinity();
    double x_max = -std::numeric_limits<double>::infinity();
    double x_pos_min = std::numeric_limits<double>::infinity();
    double x_pos_max = -std::numeric_limits<double>::infinity();
    double y_min = std::numeric_limits<double>::infinity();
    double y_max = -std::numeric_limits<double>::infinity();
    double y_pos_min = std::numeric_limits<double>::infinity();
    double y_pos_max = -std::numeric_limits<double>::infinity();
    double last_x = 0.0;
    bool have_last_x = false;
    for (std::size_t i = 0; i < count; ++i) {
        const double xi = x[i];
        const double yi = y[i];
        if (std::isfinite(xi)) {
            found_x = true;
            x_min = std::min(x_min, xi);
            x_max = std::max(x_max, xi);
            if (xi > 0.0) {
                found_x_positive = true;
                x_pos_min = std::min(x_pos_min, xi);
                x_pos_max = std::max(x_pos_max, xi);
            }
            if (have_last_x && !(xi > last_x))
                strictly_increasing = false;
            last_x = xi;
            have_last_x = true;
        } else {
            all_x_finite = false;
            strictly_increasing = false;
        }
        if (std::isfinite(yi)) {
            found_y = true;
            y_min = std::min(y_min, yi);
            y_max = std::max(y_max, yi);
            if (yi > 0.0) {
                found_y_positive = true;
                y_pos_min = std::min(y_pos_min, yi);
                y_pos_max = std::max(y_pos_max, yi);
            }
        }
    }
    info.monotonic_x = all_x_finite && strictly_increasing;
    if (found_x) {
        info.x_domain_linear = padded_domain(x_min, x_max, false);
        if (found_x_positive)
            info.x_domain_log = padded_domain(x_pos_min, x_pos_max, true);
    }
    if (found_y) {
        info.y_domain_linear = std::pair{y_min, y_max};
        if (found_y_positive)
            info.y_domain_log = std::pair{y_pos_min, y_pos_max};
    }
    return info;
}

std::vector<std::size_t> xy_valid_indices(const std::vector<double>& x,
                                          const std::vector<double>& y,
                                          bool log_x, bool log_y) {
    const auto count = std::min(x.size(), y.size());
    std::vector<std::size_t> indices;
    indices.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(x[i]) || !std::isfinite(y[i]))
            continue;
        if (log_x && !(x[i] > 0.0))
            continue;
        if (log_y && !(y[i] > 0.0))
            continue;
        indices.push_back(i);
    }
    return indices;
}

std::optional<std::pair<double, double>> xy_x_domain(const std::vector<double>& x,
                                                     bool logarithmic) {
    bool found = false;
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
    for (const double value : x) {
        if (!std::isfinite(value))
            continue;
        if (logarithmic && !(value > 0.0))
            continue;
        minimum = std::min(minimum, value);
        maximum = std::max(maximum, value);
        found = true;
    }
    if (!found || !std::isfinite(minimum) || !std::isfinite(maximum))
        return std::nullopt;
    if (!(maximum > minimum)) {
        const double pad = std::max(std::abs(minimum) * 0.05, 1e-9);
        if (logarithmic) {
            minimum = std::max(minimum * 0.9, std::numeric_limits<double>::min());
            maximum = maximum * 1.1;
            if (!(maximum > minimum))
                maximum = minimum * 1.1;
        } else {
            minimum -= pad;
            maximum += pad;
        }
    }
    return std::pair{minimum, maximum};
}

bool set_xy_axis(AxisView& axis, double lower, double upper, bool logarithmic) {
    if (!std::isfinite(lower) || !std::isfinite(upper))
        return false;
    if (logarithmic && (!(lower > 0.0) || !(upper > 0.0)))
        return false;
    if (!(upper > lower)) {
        if (logarithmic) {
            lower = std::max(lower * 0.9, std::numeric_limits<double>::min());
            upper = upper * 1.1;
            if (!(upper > lower))
                return false;
        } else {
            const double pad = std::max(std::abs(lower) * 0.05, 1e-9);
            lower -= pad;
            upper += pad;
        }
    }
    axis = AxisView{};
    axis.set_full(lower, upper);
    if (logarithmic) {
        if (!axis.set_logarithmic(true))
            return false;
    } else {
        axis.logarithmic = false;
    }
    return true;
}

std::vector<PlotSeries> build_xy_display_series(const std::vector<double>& x,
                                                const std::vector<double>& y,
                                                const AxisView& x_axis, bool log_y,
                                                int pixel_width, bool* truncated) {
    if (truncated)
        *truncated = false;
    std::vector<PlotSeries> result;
    const auto count = std::min(x.size(), y.size());
    if (count == 0 || !x_axis.valid())
        return result;

    std::vector<std::pair<std::size_t, std::size_t>> runs;
    std::size_t cursor = 0;
    while (cursor < count) {
        while (cursor < count &&
               !point_visible(x[cursor], y[cursor], x_axis, log_y, true, x_axis.view_min,
                              x_axis.view_max))
            ++cursor;
        if (cursor >= count)
            break;
        const auto begin = cursor;
        while (cursor < count &&
               point_visible(x[cursor], y[cursor], x_axis, log_y, true, x_axis.view_min,
                             x_axis.view_max))
            ++cursor;
        runs.emplace_back(begin, cursor);
    }
    if (runs.empty())
        return result;

    const std::size_t width = static_cast<std::size_t>(std::max(pixel_width, 1));
    const std::size_t point_budget = std::max<std::size_t>(64, width * 4);
    const std::size_t segment_budget = std::max<std::size_t>(8, width / 2);
    std::vector<std::size_t> selected;
    if (runs.size() <= segment_budget) {
        selected.resize(runs.size());
        for (std::size_t i = 0; i < runs.size(); ++i)
            selected[i] = i;
    } else {
        if (truncated)
            *truncated = true;
        std::size_t max_run = 0, min_run = 0;
        double maximum = -std::numeric_limits<double>::infinity();
        double minimum = std::numeric_limits<double>::infinity();
        for (std::size_t r = 0; r < runs.size(); ++r) {
            for (std::size_t i = runs[r].first; i < runs[r].second; ++i) {
                if (y[i] > maximum) {
                    maximum = y[i];
                    max_run = r;
                }
                if (y[i] < minimum) {
                    minimum = y[i];
                    min_run = r;
                }
            }
        }
        auto add = [&selected](std::size_t index) {
            if (std::ranges::find(selected, index) == selected.end())
                selected.push_back(index);
        };
        add(0);
        add(runs.size() - 1);
        add(max_run);
        add(min_run);
        for (std::size_t k = 0; k < segment_budget && selected.size() < segment_budget; ++k) {
            const auto index = static_cast<std::size_t>(
                static_cast<long double>(k) * static_cast<long double>(runs.size() - 1) /
                static_cast<long double>(segment_budget - 1));
            add(index);
        }
        std::sort(selected.begin(), selected.end());
        if (selected.size() > segment_budget)
            selected.resize(segment_budget);
    }

    std::size_t total = 0;
    std::vector<std::size_t> lengths;
    lengths.reserve(selected.size());
    for (const auto run_index : selected) {
        const auto length = runs[run_index].second - runs[run_index].first;
        lengths.push_back(length);
        total += length;
    }
    if (total <= point_budget) {
        for (const auto run_index : selected) {
            PlotSeries series;
            const auto [begin, end] = runs[run_index];
            emit_raw(series, x, y, begin, end);
            result.push_back(std::move(series));
        }
        return result;
    }

    std::vector<std::size_t> quotas(selected.size());
    std::size_t allocated = 0;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        const double share = static_cast<double>(point_budget) *
                             static_cast<double>(lengths[i]) / static_cast<double>(total);
        quotas[i] = std::min(lengths[i], std::max<std::size_t>(4, static_cast<std::size_t>(std::floor(share))));
        allocated += quotas[i];
    }
    while (allocated > point_budget) {
        std::size_t best = 0, best_quota = 0;
        for (std::size_t i = 0; i < quotas.size(); ++i)
            if (quotas[i] > 4 && quotas[i] > best_quota) {
                best_quota = quotas[i];
                best = i;
            }
        if (best_quota == 0)
            break;
        --quotas[best];
        --allocated;
    }
    if (truncated)
        *truncated = true;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        PlotSeries series;
        const auto [begin, end] = runs[selected[i]];
        emit_capped(series, x, y, x_axis, begin, end, quotas[i]);
        if (!series.x.empty())
            result.push_back(std::move(series));
    }
    return result;
}

std::optional<std::pair<double, double>> visible_xy_y_range(
    const std::vector<double>& x, const std::vector<double>& y, const AxisView& x_axis,
    bool log_y) {
    const auto count = std::min(x.size(), y.size());
    if (count == 0 || !x_axis.valid())
        return std::nullopt;
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < count; ++i) {
        if (!point_visible(x[i], y[i], x_axis, log_y, true, x_axis.view_min, x_axis.view_max))
            continue;
        minimum = std::min(minimum, y[i]);
        maximum = std::max(maximum, y[i]);
    }
    if (!std::isfinite(minimum) || !std::isfinite(maximum))
        return std::nullopt;
    return std::pair{minimum, maximum};
}

std::optional<std::size_t> nearest_xy_sample(const std::vector<double>& x,
                                             const std::vector<double>& y,
                                             const AxisView& x_axis, bool log_y,
                                             double value) {
    const auto count = std::min(x.size(), y.size());
    if (count == 0 || !x_axis.valid() || !std::isfinite(value))
        return std::nullopt;
    std::optional<std::size_t> best;
    double best_distance = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < count; ++i) {
        if (!point_visible(x[i], y[i], x_axis, log_y, true, x_axis.view_min, x_axis.view_max))
            continue;
        const double distance = std::abs(x[i] - value);
        if (distance < best_distance) {
            best_distance = distance;
            best = i;
        }
    }
    return best;
}

std::vector<PlotSeries> build_xy_display_series_cached(
    const std::vector<double>& x, const std::vector<double>& y, const AxisView& x_axis,
    bool log_y, int pixel_width, const XySeriesInfo& info,
    const std::vector<std::size_t>& valid_indices, bool* truncated) {
    (void)log_y;
    if (truncated)
        *truncated = false;
    std::vector<PlotSeries> result;
    const auto count = std::min(x.size(), y.size());
    if (count == 0 || !x_axis.valid())
        return result;

    // Reconstruct the same contiguous visible runs from valid indices. The
    // monotonic path finds the visible index interval with binary searches;
    // non-monotonic data keeps the safe indexed fallback.
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    const auto append_index = [&](std::size_t index) {
        if (!runs.empty() && runs.back().second == index)
            runs.back().second = index + 1;
        else
            runs.emplace_back(index, index + 1);
    };
    if (info.monotonic_x && info.count == count) {
        const auto first = std::lower_bound(
            valid_indices.begin(), valid_indices.end(), x_axis.view_min,
            [&](std::size_t index, double value) { return x[index] < value; });
        const auto last = std::upper_bound(
            first, valid_indices.end(), x_axis.view_max,
            [&](double value, std::size_t index) { return value < x[index]; });
        for (auto it = first; it != last; ++it)
            append_index(*it);
    } else {
        for (const auto index : valid_indices) {
            if (index < count && x[index] >= x_axis.view_min && x[index] <= x_axis.view_max)
                append_index(index);
        }
    }
    if (runs.empty())
        return result;

    const std::size_t width = static_cast<std::size_t>(std::max(pixel_width, 1));
    const std::size_t point_budget = std::max<std::size_t>(64, width * 4);
    const std::size_t segment_budget = std::max<std::size_t>(8, width / 2);
    std::vector<std::size_t> selected;
    if (runs.size() <= segment_budget) {
        selected.resize(runs.size());
        for (std::size_t i = 0; i < runs.size(); ++i)
            selected[i] = i;
    } else {
        if (truncated)
            *truncated = true;
        std::size_t max_run = 0, min_run = 0;
        double maximum = -std::numeric_limits<double>::infinity();
        double minimum = std::numeric_limits<double>::infinity();
        for (std::size_t r = 0; r < runs.size(); ++r) {
            for (std::size_t i = runs[r].first; i < runs[r].second; ++i) {
                if (y[i] > maximum) {
                    maximum = y[i];
                    max_run = r;
                }
                if (y[i] < minimum) {
                    minimum = y[i];
                    min_run = r;
                }
            }
        }
        auto add = [&selected](std::size_t index) {
            if (std::ranges::find(selected, index) == selected.end())
                selected.push_back(index);
        };
        add(0);
        add(runs.size() - 1);
        add(max_run);
        add(min_run);
        for (std::size_t k = 0; k < segment_budget && selected.size() < segment_budget; ++k) {
            const auto index = static_cast<std::size_t>(
                static_cast<long double>(k) * static_cast<long double>(runs.size() - 1) /
                static_cast<long double>(segment_budget - 1));
            add(index);
        }
        std::sort(selected.begin(), selected.end());
        if (selected.size() > segment_budget)
            selected.resize(segment_budget);
    }

    std::size_t total = 0;
    std::vector<std::size_t> lengths;
    lengths.reserve(selected.size());
    for (const auto run_index : selected) {
        const auto length = runs[run_index].second - runs[run_index].first;
        lengths.push_back(length);
        total += length;
    }
    if (total <= point_budget) {
        for (const auto run_index : selected) {
            PlotSeries series;
            const auto [begin, end] = runs[run_index];
            emit_raw(series, x, y, begin, end);
            result.push_back(std::move(series));
        }
        return result;
    }

    std::vector<std::size_t> quotas(selected.size());
    std::size_t allocated = 0;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        const double share = static_cast<double>(point_budget) *
                             static_cast<double>(lengths[i]) / static_cast<double>(total);
        quotas[i] = std::min(
            lengths[i], std::max<std::size_t>(4, static_cast<std::size_t>(std::floor(share))));
        allocated += quotas[i];
    }
    while (allocated > point_budget) {
        std::size_t best = 0, best_quota = 0;
        for (std::size_t i = 0; i < quotas.size(); ++i)
            if (quotas[i] > 4 && quotas[i] > best_quota) {
                best_quota = quotas[i];
                best = i;
            }
        if (best_quota == 0)
            break;
        --quotas[best];
        --allocated;
    }
    if (truncated)
        *truncated = true;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        PlotSeries series;
        const auto [begin, end] = runs[selected[i]];
        emit_capped(series, x, y, x_axis, begin, end, quotas[i]);
        if (!series.x.empty())
            result.push_back(std::move(series));
    }
    return result;
}

std::optional<std::pair<double, double>> visible_xy_y_range_cached(
    const std::vector<double>& x, const std::vector<double>& y, const AxisView& x_axis,
    bool log_y, const XySeriesInfo& info, const std::vector<std::size_t>& valid_indices) {
    (void)log_y;
    const auto count = std::min(x.size(), y.size());
    if (count == 0 || !x_axis.valid() || valid_indices.empty())
        return std::nullopt;
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
    const auto include = [&](std::size_t index) {
        if (index >= count)
            return;
        minimum = std::min(minimum, y[index]);
        maximum = std::max(maximum, y[index]);
    };
    if (info.monotonic_x && info.count == count) {
        const auto first = std::lower_bound(
            valid_indices.begin(), valid_indices.end(), x_axis.view_min,
            [&](std::size_t index, double value) { return x[index] < value; });
        const auto last = std::upper_bound(
            first, valid_indices.end(), x_axis.view_max,
            [&](double value, std::size_t index) { return value < x[index]; });
        for (auto it = first; it != last; ++it)
            include(*it);
    } else {
        for (const auto index : valid_indices) {
            if (index < count && x[index] >= x_axis.view_min && x[index] <= x_axis.view_max)
                include(index);
        }
    }
    if (!std::isfinite(minimum) || !std::isfinite(maximum))
        return std::nullopt;
    return std::pair{minimum, maximum};
}

std::optional<std::size_t> nearest_xy_sample_cached(
    const std::vector<double>& x, const std::vector<double>& y, const AxisView& x_axis,
    bool log_y, double value, const XySeriesInfo& info,
    const std::vector<std::size_t>& valid_indices) {
    (void)log_y;
    const auto count = std::min(x.size(), y.size());
    if (count == 0 || !x_axis.valid() || !std::isfinite(value) || valid_indices.empty())
        return std::nullopt;
    if (info.monotonic_x && info.count == count) {
        const auto first = std::lower_bound(
            valid_indices.begin(), valid_indices.end(), x_axis.view_min,
            [&](std::size_t index, double bound) { return x[index] < bound; });
        const auto last = std::upper_bound(
            first, valid_indices.end(), x_axis.view_max,
            [&](double bound, std::size_t index) { return bound < x[index]; });
        if (first == last)
            return std::nullopt;
        const auto position = std::lower_bound(
            first, last, value,
            [&](std::size_t index, double target) { return x[index] < target; });
        if (position == first)
            return *first;
        if (position == last)
            return *std::prev(last);
        const auto left = std::prev(position);
        const double left_distance = value - x[*left];
        const double right_distance = x[*position] - value;
        // Keep the original tie rule: among equidistant valid samples the
        // lower source index wins.
        return left_distance <= right_distance ? *left : *position;
    }
    std::optional<std::size_t> best;
    double best_distance = std::numeric_limits<double>::infinity();
    for (const auto index : valid_indices) {
        if (index >= count || x[index] < x_axis.view_min || x[index] > x_axis.view_max)
            continue;
        const double distance = std::abs(x[index] - value);
        if (distance < best_distance) {
            best_distance = distance;
            best = index;
        }
    }
    return best;
}

}  // namespace gmtools::imgui
