#pragma once

#include "data.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace mdc {

struct PlotSeries {
    std::vector<double> x;
    std::vector<double> y;
};

struct PlotRequest {
    double x_min{0.0};
    double x_max{1.0};
    bool time_mode{true};
    std::optional<TimePoint> origin;
    int pixel_width{800};
    std::size_t max_raw_points{5000};
};

// 计算某时段内某个局部样本对应的横轴值。
double plot_x_at(const ChannelData &channel, const TimeSegment &segment, std::size_t local_index,
                 bool time_mode, const std::optional<TimePoint> &origin);

// 根据可见区间生成绘图点：可见点数较少时直接返回原始点，否则按像素列做
// Min-Max 显示降采样；每个时间段单独返回，不跨间断连线。
std::vector<PlotSeries> build_plot_series(const ChannelData &channel, const PlotRequest &request);

// 查找横轴位置对应的实际样本（供悬停显示使用），返回全局样本索引。
std::optional<std::size_t> nearest_visible_sample(const ChannelData &channel, double x,
                                                  bool time_mode,
                                                  const std::optional<TimePoint> &origin);

} // namespace mdc
