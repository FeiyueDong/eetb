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

}  // namespace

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

}  // namespace gmtools::imgui
