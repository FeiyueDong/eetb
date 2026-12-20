#include "plot_points.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mdc {
namespace {
double time_seconds(const TimePoint &value) {
    return std::chrono::duration<double>(value.time_since_epoch()).count();
}

double segment_base_x(const ChannelData &channel, const TimeSegment &segment, bool time_mode,
                      const std::optional<TimePoint> &origin) {
    if (!time_mode) return static_cast<double>(segment.offset);
    const double fs = *channel.sample_rate;
    if (segment.start) {
        if (origin) return time_seconds(*segment.start) - time_seconds(*origin);
        return time_seconds(*segment.start);
    }
    // 缺少起始时刻时，使用相对文件起点的采样偏移时间，并在界面注明。
    return origin ? static_cast<double>(segment.offset) / fs
                  : static_cast<double>(segment.offset) / fs;
}

double point_x(const ChannelData &channel, const TimeSegment &segment, std::size_t local,
               bool time_mode, const std::optional<TimePoint> &origin) {
    const double base = segment_base_x(channel, segment, time_mode, origin);
    if (!time_mode) return base + static_cast<double>(local);
    return base + static_cast<double>(local) / *channel.sample_rate;
}

std::vector<TimeSegment> effective_segments(const ChannelData &channel) {
    if (!channel.segments.empty()) return channel.segments;
    if (channel.display_samples.empty()) return {};
    return {TimeSegment{std::nullopt, 0, channel.display_samples.size()}};
}

void append_point(PlotSeries &series, double x, double y) {
    series.x.push_back(x);
    series.y.push_back(y);
}

struct Bucket {
    bool has_valid{false};
    bool has_invalid{false};
    std::size_t min_index{};
    std::size_t max_index{};
    double min_value{};
    double max_value{};
};

void flush_line(std::vector<PlotSeries> &result, PlotSeries &line, PlotSeries &markers) {
    if (line.x.empty()) return;
    if (line.x.size() == 1) {
        append_point(markers, line.x.front(), line.y.front());
    } else {
        result.push_back(std::move(line));
    }
    line = PlotSeries{};
}

void append_minmax_points(PlotSeries &series, const ChannelData &channel, const TimeSegment &segment,
                          const Bucket &bucket, bool time_mode,
                          const std::optional<TimePoint> &origin) {
    const auto emit = [&](std::size_t index) {
        append_point(series, point_x(channel, segment, index, time_mode, origin),
                     channel.display_samples[segment.offset + index]);
    };
    if (bucket.min_index == bucket.max_index) {
        emit(bucket.min_index);
    } else if (bucket.min_index < bucket.max_index) {
        emit(bucket.min_index);
        emit(bucket.max_index);
    } else {
        emit(bucket.max_index);
        emit(bucket.min_index);
    }
}

void append_raw_range(std::vector<PlotSeries> &result, const ChannelData &channel,
                      const TimeSegment &segment, std::size_t lo, std::size_t hi, bool time_mode,
                      const std::optional<TimePoint> &origin) {
    PlotSeries line;
    PlotSeries markers;
    markers.markers_only = true;
    line.x.reserve(hi - lo);
    line.y.reserve(hi - lo);
    for (std::size_t i = lo; i < hi; ++i) {
        const double value = channel.display_samples[segment.offset + i];
        if (!std::isfinite(value)) {
            flush_line(result, line, markers);
            continue;
        }
        append_point(line, point_x(channel, segment, i, time_mode, origin), value);
    }
    flush_line(result, line, markers);
    if (!markers.x.empty()) result.push_back(std::move(markers));
}

void append_minmax(std::vector<PlotSeries> &result, const ChannelData &channel,
                   const TimeSegment &segment, std::size_t lo, std::size_t hi, bool time_mode,
                   const std::optional<TimePoint> &origin, double x_min, double x_max,
                   int buckets) {
    std::vector<Bucket> bucket_data(static_cast<std::size_t>(buckets));
    const double left = std::max(x_min, point_x(channel, segment, lo, time_mode, origin));
    const double right = std::min(x_max, point_x(channel, segment, hi - 1, time_mode, origin));
    const double span = right - left;
    if (!(span > 0.0)) {
        append_raw_range(result, channel, segment, lo, hi, time_mode, origin);
        return;
    }

    for (std::size_t i = lo; i < hi; ++i) {
        const double x = point_x(channel, segment, i, time_mode, origin);
        const double y = channel.display_samples[segment.offset + i];
        int index = static_cast<int>(std::floor((x - left) / span * static_cast<double>(buckets)));
        index = std::clamp(index, 0, buckets - 1);
        auto &bucket = bucket_data[static_cast<std::size_t>(index)];
        if (!std::isfinite(y)) {
            bucket.has_invalid = true;
            continue;
        }
        if (!bucket.has_valid) {
            bucket.has_valid = true;
            bucket.min_index = bucket.max_index = i;
            bucket.min_value = bucket.max_value = y;
        } else {
            if (y < bucket.min_value) {
                bucket.min_value = y;
                bucket.min_index = i;
            }
            if (y > bucket.max_value) {
                bucket.max_value = y;
                bucket.max_index = i;
            }
        }
    }

    PlotSeries line;
    PlotSeries markers;
    markers.markers_only = true;
    line.x.reserve(static_cast<std::size_t>(buckets) * 2);
    line.y.reserve(static_cast<std::size_t>(buckets) * 2);
    markers.x.reserve(static_cast<std::size_t>(buckets) * 2);
    markers.y.reserve(static_cast<std::size_t>(buckets) * 2);
    for (const auto &bucket : bucket_data) {
        if (bucket.has_invalid) {
            // 该像素桶混有异常样本：不把桶内有效点与相邻桶连线，只以断开的
            // 标记保留有限极值；局部放大后会回到原始点路径并准确断线。
            flush_line(result, line, markers);
            if (bucket.has_valid) {
                append_minmax_points(markers, channel, segment, bucket, time_mode, origin);
            }
            continue;
        }
        if (!bucket.has_valid) {
            // 空桶仅表示该像素范围没有样本，不额外切断连续线段。
            continue;
        }
        append_minmax_points(line, channel, segment, bucket, time_mode, origin);
    }
    flush_line(result, line, markers);
    if (!markers.x.empty()) result.push_back(std::move(markers));
}
} // namespace

double plot_x_at(const ChannelData &channel, const TimeSegment &segment, std::size_t local_index,
                 bool time_mode, const std::optional<TimePoint> &origin) {
    return point_x(channel, segment, local_index, time_mode, origin);
}

std::vector<PlotSeries> build_plot_series(const ChannelData &channel, const PlotRequest &request) {
    std::vector<PlotSeries> result;
    if (channel.display_samples.empty()) return result;
    if (request.time_mode && (!channel.sample_rate || *channel.sample_rate <= 0.0)) return result;

    const double x_min = std::min(request.x_min, request.x_max);
    const double x_max = std::max(request.x_min, request.x_max);
    const int buckets = std::clamp(request.pixel_width, 1, 20000);
    const std::size_t max_raw = std::max<std::size_t>(request.max_raw_points, 2);

    for (const auto &segment : effective_segments(channel)) {
        if (segment.count == 0) continue;
        const std::size_t available = channel.display_samples.size();
        if (segment.offset >= available) continue;
        const std::size_t count = std::min(segment.count, available - segment.offset);

        const double base = segment_base_x(channel, segment, request.time_mode, request.origin);
        const double step = request.time_mode ? 1.0 / *channel.sample_rate : 1.0;
        const double seg_end = base + static_cast<double>(count - 1) * step;
        if (seg_end < x_min || base > x_max) continue;

        const double lo_d = std::floor((x_min - base) / step);
        const double hi_d = std::ceil((x_max - base) / step);
        std::size_t lo = lo_d <= 0.0 ? 0 : (lo_d >= static_cast<double>(count) ? count : static_cast<std::size_t>(lo_d));
        std::size_t hi = hi_d < 0.0 ? 0 : (hi_d >= static_cast<double>(count) ? count : static_cast<std::size_t>(hi_d) + 1);
        if (lo > 0) --lo;
        if (hi < count) ++hi;
        if (lo >= hi) continue;

        if (hi - lo <= max_raw || count <= max_raw) {
            append_raw_range(result, channel, segment, lo, hi, request.time_mode, request.origin);
        } else {
            append_minmax(result, channel, segment, lo, hi, request.time_mode, request.origin,
                          x_min, x_max, buckets);
        }
    }
    return result;
}

std::optional<std::size_t> nearest_visible_sample(const ChannelData &channel, double x,
                                                  bool time_mode,
                                                  const std::optional<TimePoint> &origin) {
    if (channel.display_samples.empty()) return std::nullopt;
    if (time_mode && (!channel.sample_rate || *channel.sample_rate <= 0.0)) return std::nullopt;
    const double step = time_mode ? 1.0 / *channel.sample_rate : 1.0;
    std::optional<std::size_t> best;
    double best_distance = std::numeric_limits<double>::infinity();

    for (const auto &segment : effective_segments(channel)) {
        if (segment.count == 0 || segment.offset >= channel.display_samples.size()) continue;
        const std::size_t count = std::min(segment.count, channel.display_samples.size() - segment.offset);
        const double base = segment_base_x(channel, segment, time_mode, origin);
        const double end = base + static_cast<double>(count - 1) * step;
        if (x < base - step * 0.5 || x > end + step * 0.5) continue;
        const double local_d = (x - base) / step;
        long long local = static_cast<long long>(std::llround(local_d));
        if (local < 0) local = 0;
        if (local >= static_cast<long long>(count)) local = static_cast<long long>(count) - 1;
        const double point = base + static_cast<double>(local) * step;
        const double distance = std::abs(x - point);
        if (distance < best_distance) {
            best_distance = distance;
            best = segment.offset + static_cast<std::size_t>(local);
        }
    }
    return best;
}

} // namespace mdc
