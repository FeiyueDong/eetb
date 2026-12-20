#include "common/plot_series.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace gmtools::imgui {
namespace {

std::size_t lower_index(const Trace& trace, bool time_mode, double value) {
    std::size_t low = 0;
    std::size_t high = trace.samples.size();
    while (low < high) {
        const auto mid = low + (high - low) / 2;
        if (trace_x_at(trace, mid, time_mode) < value)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}

std::size_t upper_index(const Trace& trace, bool time_mode, double value) {
    std::size_t low = 0;
    std::size_t high = trace.samples.size();
    while (low < high) {
        const auto mid = low + (high - low) / 2;
        if (trace_x_at(trace, mid, time_mode) <= value)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}

void emit_index(PlotSeries& series, const Trace& trace, std::size_t index, bool time_mode) {
    series.x.push_back(trace_x_at(trace, index, time_mode));
    series.y.push_back(trace.samples[index]);
}

void emit_reduced_run(PlotSeries& series, const Trace& trace, bool time_mode,
                      std::size_t begin, std::size_t end, const AxisView& axis, int pixel_width) {
    const double low = axis.transform(axis.view_min);
    const double high = axis.transform(axis.view_max);
    const double span = high - low;
    const int columns = std::max(pixel_width, 1);
    if (!(span > 0.0)) {
        std::size_t chosen = begin;
        for (std::size_t i = begin; i < end; ++i) {
            if (!std::isfinite(trace.samples[i]))
                continue;
            chosen = i;
            break;
        }
        if (chosen < end)
            emit_index(series, trace, chosen, time_mode);
        return;
    }
    struct Bucket {
        std::size_t first{};
        std::size_t last{};
        std::size_t minimum{};
        std::size_t maximum{};
        bool used{};
    };
    std::vector<Bucket> buckets(static_cast<std::size_t>(columns));
    for (std::size_t i = begin; i < end; ++i) {
        const double position = (axis.transform(trace_x_at(trace, i, time_mode)) - low) / span;
        const auto column = static_cast<std::size_t>(
            std::clamp(position, 0.0, 1.0) * static_cast<double>(columns - 1));
        auto& bucket = buckets[column];
        if (!bucket.used) {
            bucket = Bucket{i, i, i, i, true};
            continue;
        }
        bucket.last = i;
        if (trace.samples[i] < trace.samples[bucket.minimum])
            bucket.minimum = i;
        if (trace.samples[i] > trace.samples[bucket.maximum])
            bucket.maximum = i;
    }
    std::vector<std::size_t> indices;
    indices.reserve(buckets.size() * 4);
    for (const auto& bucket : buckets) {
        if (!bucket.used)
            continue;
        std::size_t four[4] = {bucket.first, bucket.minimum, bucket.maximum, bucket.last};
        std::sort(four, four + 4);
        for (const auto index : four)
            if (indices.empty() || indices.back() != index)
                indices.push_back(index);
    }
    // A run spanning multiple columns must be emitted in sample order.
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
    for (const auto index : indices)
        emit_index(series, trace, index, time_mode);
}

} // namespace

bool trace_uses_time(const Trace& trace) {
    return trace.dt_seconds && std::isfinite(*trace.dt_seconds) && *trace.dt_seconds > 0.0;
}

double trace_x_at(const Trace& trace, std::size_t index, bool time_mode) {
    if (time_mode && trace.dt_seconds)
        return static_cast<double>(index) * *trace.dt_seconds;
    // Samples without a usable sampling interval are drawn against their
    // user-facing 1-based sample number.
    return static_cast<double>(index) + 1.0;
}

void trace_x_domain(const Trace& trace, bool time_mode, double& lower, double& upper) {
    lower = time_mode ? 0.0 : 1.0;
    if (trace.samples.empty()) {
        upper = 1.0;
        return;
    }
    upper = trace_x_at(trace, trace.samples.size() - 1, time_mode);
    if (!std::isfinite(upper))
        upper = lower + 1.0;
    // 单点记录保留退化区间，由 AxisView::set_full 在其中心生成安全窗口；
    // 这里不再人为扩展，避免把唯一可见样本放到坐标边界。
}

std::vector<PlotSeries> build_display_series(const Trace& trace, bool time_mode,
                                             const AxisView& axis, int pixel_width) {
    std::vector<PlotSeries> result;
    if (trace.samples.empty() || !axis.valid())
        return result;
    std::size_t begin = lower_index(trace, time_mode, axis.view_min);
    std::size_t end = upper_index(trace, time_mode, axis.view_max);
    if (begin > 0)
        --begin;
    if (end < trace.samples.size())
        ++end;
    if (!(end > begin))
        return result;
    const std::size_t visible = end - begin;
    const std::size_t budget = static_cast<std::size_t>(std::max(pixel_width, 1)) * 2;

    std::size_t cursor = begin;
    while (cursor < end) {
        while (cursor < end && !std::isfinite(trace.samples[cursor]))
            ++cursor;
        if (cursor >= end)
            break;
        const std::size_t run_begin = cursor;
        while (cursor < end && std::isfinite(trace.samples[cursor]))
            ++cursor;
        const std::size_t run_end = cursor;
        if (run_end - run_begin > budget && visible > budget) {
            PlotSeries series;
            emit_reduced_run(series, trace, time_mode, run_begin, run_end, axis, pixel_width);
            if (!series.x.empty())
                result.push_back(std::move(series));
        } else {
            PlotSeries series;
            series.x.reserve(run_end - run_begin);
            series.y.reserve(run_end - run_begin);
            for (std::size_t i = run_begin; i < run_end; ++i)
                emit_index(series, trace, i, time_mode);
            if (!series.x.empty())
                result.push_back(std::move(series));
        }
    }
    return result;
}

std::optional<std::size_t> nearest_visible_sample(const Trace& trace, bool time_mode,
                                                  const AxisView& axis, double value) {
    if (trace.samples.empty() || !std::isfinite(value) || !axis.valid())
        return {};
    const auto lower = lower_index(trace, time_mode, axis.view_min);
    const auto upper = upper_index(trace, time_mode, axis.view_max);
    if (!(upper > lower))
        return {};
    // First visible sample with x >= value.
    const auto candidate = lower_index(trace, time_mode, value);
    if (candidate >= upper)
        return upper - 1;
    std::size_t best = std::max(candidate, lower);
    if (best > lower) {
        const auto previous = best - 1;
        if (std::abs(trace_x_at(trace, previous, time_mode) - value) <
            std::abs(trace_x_at(trace, best, time_mode) - value))
            best = previous;
    }
    return best;
}

std::optional<std::pair<double, double>> visible_finite_range(const Trace& trace, bool time_mode,
                                                              const AxisView& axis) {
    if (trace.samples.empty() || !axis.valid())
        return {};
    const auto begin = lower_index(trace, time_mode, axis.view_min);
    const auto end = upper_index(trace, time_mode, axis.view_max);
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
    for (std::size_t i = begin; i < end; ++i) {
        const auto value = trace.samples[i];
        if (!std::isfinite(value))
            continue;
        minimum = std::min(minimum, value);
        maximum = std::max(maximum, value);
    }
    if (!std::isfinite(minimum) || !std::isfinite(maximum))
        return {};
    return std::pair{minimum, maximum};
}

} // namespace gmtools::imgui
