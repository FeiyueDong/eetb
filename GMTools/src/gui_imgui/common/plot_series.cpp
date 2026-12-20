#include "common/plot_series.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace gmtools::imgui {
namespace {

std::size_t lower_index(const Trace& trace, bool time_mode, double value, double x_offset) {
    std::size_t low = 0;
    std::size_t high = trace.samples.size();
    while (low < high) {
        const auto mid = low + (high - low) / 2;
        if (trace_x_at(trace, mid, time_mode, x_offset) < value)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}

std::size_t upper_index(const Trace& trace, bool time_mode, double value, double x_offset) {
    std::size_t low = 0;
    std::size_t high = trace.samples.size();
    while (low < high) {
        const auto mid = low + (high - low) / 2;
        if (trace_x_at(trace, mid, time_mode, x_offset) <= value)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}

void emit_index(PlotSeries& series, const Trace& trace, std::size_t index, bool time_mode,
                double x_offset) {
    series.x.push_back(trace_x_at(trace, index, time_mode, x_offset));
    series.y.push_back(trace.samples[index]);
}

std::size_t extreme_index(const Trace& trace, std::size_t begin, std::size_t end) {
    std::size_t best = begin;
    double magnitude = -1.0;
    for (std::size_t i = begin; i < end; ++i) {
        if (!std::isfinite(trace.samples[i]))
            continue;
        const double current = std::abs(trace.samples[i]);
        if (current > magnitude) {
            magnitude = current;
            best = i;
        }
    }
    return best;
}

void emit_raw_run(PlotSeries& series, const Trace& trace, bool time_mode, double x_offset,
                  std::size_t begin, std::size_t end) {
    series.x.reserve(series.x.size() + end - begin);
    series.y.reserve(series.y.size() + end - begin);
    for (std::size_t i = begin; i < end; ++i)
        emit_index(series, trace, i, time_mode, x_offset);
}

// Emits at most `quota` real samples from one finite run. Long runs are split
// into at most quota/4 horizontal buckets; each bucket keeps first, last,
// minimum and maximum samples. No non-finite value is ever emitted and the
// original x coordinates are preserved.
bool emit_capped_run(PlotSeries& series, const Trace& trace, bool time_mode, const AxisView& axis,
                     double x_offset, std::size_t begin, std::size_t end, std::size_t quota) {
    if (!(end > begin) || quota == 0)
        return false;
    const auto length = end - begin;
    if (length <= quota) {
        emit_raw_run(series, trace, time_mode, x_offset, begin, end);
        return false;
    }
    if (quota <= 3) {
        std::vector<std::size_t> chosen;
        if (quota == 1) {
            chosen.push_back(extreme_index(trace, begin, end));
        } else {
            chosen.push_back(begin);
            chosen.push_back(end - 1);
            if (quota >= 3)
                chosen.push_back(extreme_index(trace, begin, end));
            std::sort(chosen.begin(), chosen.end());
            chosen.erase(std::unique(chosen.begin(), chosen.end()), chosen.end());
        }
        for (const auto index : chosen)
            emit_index(series, trace, index, time_mode, x_offset);
        return true;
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
    const double start = axis.transform(trace_x_at(trace, begin, time_mode, x_offset));
    const double finish = axis.transform(trace_x_at(trace, end - 1, time_mode, x_offset));
    const double span = finish - start;
    for (std::size_t i = begin; i < end; ++i) {
        std::size_t column = 0;
        if (span > 0.0 && std::isfinite(span)) {
            const double position = (axis.transform(trace_x_at(trace, i, time_mode, x_offset)) - start) / span;
            column = static_cast<std::size_t>(
                std::clamp(position, 0.0, 1.0) * static_cast<double>(buckets - 1));
        }
        auto& bucket = collected[column];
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
        emit_index(series, trace, index, time_mode, x_offset);
    return true;
}

std::vector<std::pair<std::size_t, std::size_t>> finite_runs(const Trace& trace, std::size_t begin,
                                                             std::size_t end) {
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    std::size_t cursor = begin;
    while (cursor < end) {
        while (cursor < end && !std::isfinite(trace.samples[cursor]))
            ++cursor;
        if (cursor >= end)
            break;
        const auto run_begin = cursor;
        while (cursor < end && std::isfinite(trace.samples[cursor]))
            ++cursor;
        runs.emplace_back(run_begin, cursor);
    }
    return runs;
}

}  // namespace

bool trace_uses_time(const Trace& trace) {
    return trace.dt_seconds && std::isfinite(*trace.dt_seconds) && *trace.dt_seconds > 0.0;
}

double trace_x_at(const Trace& trace, std::size_t index, bool time_mode, double x_offset) {
    if (time_mode && trace.dt_seconds)
        return x_offset + static_cast<double>(index) * *trace.dt_seconds;
    // Samples without a usable sampling interval are drawn against their
    // user-facing 1-based sample number.
    return x_offset + static_cast<double>(index) + 1.0;
}

void trace_x_domain(const Trace& trace, bool time_mode, double& lower, double& upper,
                    double x_offset) {
    lower = x_offset + (time_mode ? 0.0 : 1.0);
    if (trace.samples.empty()) {
        upper = lower + 1.0;
        return;
    }
    upper = trace_x_at(trace, trace.samples.size() - 1, time_mode, x_offset);
    if (!std::isfinite(upper))
        upper = lower + 1.0;
    // 单点记录保留退化区间，由 AxisView::set_full 在其中心生成安全窗口。
}

std::vector<PlotSeries> build_display_series(const Trace& trace, bool time_mode,
                                             const AxisView& axis, int pixel_width, double x_offset,
                                             bool* truncated) {
    if (truncated)
        *truncated = false;
    std::vector<PlotSeries> result;
    if (trace.samples.empty() || !axis.valid())
        return result;
    std::size_t begin = lower_index(trace, time_mode, axis.view_min, x_offset);
    std::size_t end = upper_index(trace, time_mode, axis.view_max, x_offset);
    if (begin > 0)
        --begin;
    if (end < trace.samples.size())
        ++end;
    if (!(end > begin))
        return result;

    const auto runs = finite_runs(trace, begin, end);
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
        // Keep global extremes, endpoints and evenly spread finite runs; the
        // remaining runs are omitted only in this broad view and return when
        // the user zooms into a smaller range.
        std::size_t max_run = 0;
        std::size_t min_run = 0;
        double maximum = -std::numeric_limits<double>::infinity();
        double minimum = std::numeric_limits<double>::infinity();
        for (std::size_t r = 0; r < runs.size(); ++r) {
            for (std::size_t i = runs[r].first; i < runs[r].second; ++i) {
                const double value = trace.samples[i];
                if (value > maximum) {
                    maximum = value;
                    max_run = r;
                }
                if (value < minimum) {
                    minimum = value;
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

    std::vector<std::size_t> lengths;
    lengths.reserve(selected.size());
    std::size_t total_samples = 0;
    for (const auto run_index : selected) {
        const auto length = runs[run_index].second - runs[run_index].first;
        lengths.push_back(length);
        total_samples += length;
    }

    if (total_samples <= point_budget) {
        for (std::size_t i = 0; i < selected.size(); ++i) {
            PlotSeries series;
            const auto [run_begin, run_end] = runs[selected[i]];
            emit_raw_run(series, trace, time_mode, x_offset, run_begin, run_end);
            result.push_back(std::move(series));
        }
        return result;
    }

    // Allocate a bounded point quota to each selected run. Each quota is at
    // least 4 (or the run length when shorter); the sum never exceeds the
    // global point budget because segment_budget <= point_budget / 4.
    std::vector<std::size_t> quotas(selected.size());
    std::size_t allocated = 0;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        const double share = static_cast<double>(point_budget) *
                             static_cast<double>(lengths[i]) / static_cast<double>(total_samples);
        const std::size_t proportional = static_cast<std::size_t>(std::floor(share));
        quotas[i] = std::min(lengths[i], std::max<std::size_t>(4, proportional));
        allocated += quotas[i];
    }
    while (allocated > point_budget) {
        std::size_t best = 0;
        std::size_t best_quota = 0;
        for (std::size_t i = 0; i < quotas.size(); ++i) {
            if (quotas[i] > 4 && quotas[i] > best_quota) {
                best_quota = quotas[i];
                best = i;
            }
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
        const auto [run_begin, run_end] = runs[selected[i]];
        emit_capped_run(series, trace, time_mode, axis, x_offset, run_begin, run_end, quotas[i]);
        if (!series.x.empty())
            result.push_back(std::move(series));
    }
    return result;
}

std::optional<std::size_t> nearest_visible_sample(const Trace& trace, bool time_mode,
                                                  const AxisView& axis, double value,
                                                  double x_offset) {
    if (trace.samples.empty() || !std::isfinite(value) || !axis.valid())
        return {};
    const auto lower = lower_index(trace, time_mode, axis.view_min, x_offset);
    const auto upper = upper_index(trace, time_mode, axis.view_max, x_offset);
    if (!(upper > lower))
        return {};
    // First visible sample with x >= value.
    const auto candidate = lower_index(trace, time_mode, value, x_offset);
    if (candidate >= upper)
        return upper - 1;
    std::size_t best = std::max(candidate, lower);
    if (best > lower) {
        const auto previous = best - 1;
        if (std::abs(trace_x_at(trace, previous, time_mode, x_offset) - value) <
            std::abs(trace_x_at(trace, best, time_mode, x_offset) - value))
            best = previous;
    }
    return best;
}

std::optional<std::pair<double, double>> visible_finite_range(const Trace& trace, bool time_mode,
                                                              const AxisView& axis, double x_offset) {
    if (trace.samples.empty() || !axis.valid())
        return {};
    const auto begin = lower_index(trace, time_mode, axis.view_min, x_offset);
    const auto end = upper_index(trace, time_mode, axis.view_max, x_offset);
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

}  // namespace gmtools::imgui
