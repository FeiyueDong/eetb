#include "ui.hpp"

#include "../core/time_format.hpp"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace mdc::ui {
namespace {
ImVec4 line_color(App &app, Direction direction) {
    const bool dark = app.settings.dark_theme;
    switch (direction) {
        case Direction::EW:
            return dark ? ImVec4(0.42f, 0.66f, 0.98f, 1.0f) : ImVec4(0.16f, 0.40f, 0.74f, 1.0f);
        case Direction::NS:
            return dark ? ImVec4(0.38f, 0.82f, 0.55f, 1.0f) : ImVec4(0.12f, 0.55f, 0.32f, 1.0f);
        case Direction::UD:
            return dark ? ImVec4(0.96f, 0.58f, 0.35f, 1.0f) : ImVec4(0.78f, 0.32f, 0.12f, 1.0f);
        case Direction::Unknown:
            return ImVec4(0.6f, 0.6f, 0.6f, 1.0f);
    }
    return ImVec4(0.6f, 0.6f, 0.6f, 1.0f);
}

const TimeSegment *find_segment(const ChannelData &channel, std::size_t index, std::size_t &local) {
    for (const auto &segment : channel.segments) {
        if (index >= segment.offset && index < segment.offset + segment.count) {
            local = index - segment.offset;
            return &segment;
        }
    }
    return nullptr;
}

int time_offset_decimals(const TimePoint::duration &delta) {
    auto total_ns = delta.count();
    auto fraction = total_ns % 1'000'000'000LL;
    if (fraction < 0) fraction = -fraction;
    int digits = 9;
    while (digits > 0 && fraction % 10 == 0) {
        fraction /= 10;
        --digits;
    }
    return digits;
}

std::string hover_relative_time(const ChannelData &channel, const TimeSegment &segment, double x,
                                const std::optional<TimePoint> &origin) {
    const auto format = choose_time_format(*channel.sample_rate, channel.raw_samples.size());
    if (!format) return format_seconds(x) + " s";
    int decimals = format->decimals;
    if (segment.start) {
        const TimePoint reference = origin ? *origin : TimePoint{};
        decimals = std::max(decimals, time_offset_decimals(*segment.start - reference));
    }
    decimals = std::min(decimals, 12);
    return format_time_value(x, decimals) + " s";
}

std::string invalid_value_name(double value) {
    if (std::isnan(value)) return "NaN";
    return value > 0.0 ? "+Inf" : "-Inf";
}
} // namespace

void draw_waveform_plot(App &app, Direction direction, float section_height, bool is_bottom) {
    const std::string label(direction_name(direction));
    const std::string section_id = "##section_" + label;
    const ChannelData *channel = nullptr;
    std::size_t matches = 0;
    if (app.data) {
        for (const auto &item : app.data->channels) {
            if (!item.selected || item.direction != direction) continue;
            if (!channel) channel = &item;
            ++matches;
        }
    }

    if (!channel || !app.data) {
        ImGui::BeginChild(section_id.c_str(), ImVec2(0.0f, section_height), true);
        ImGui::TextUnformatted(label.c_str());
        ImGui::TextDisabled("无 %s 方向通道", label.c_str());
        ImGui::EndChild();
        return;
    }

    const auto &data = *app.data;
    const float header_height = ImGui::GetTextLineHeightWithSpacing() + 2.0f;
    ImGui::Text("%s  %s", label.c_str(), channel->source_name.c_str());
    ImGui::SameLine();
    std::string info;
    if (channel->converted) {
        info = "单位: ";
        info += output_unit_name(app.export_settings.unit);
        info += "  样本: " + std::to_string(channel->raw_samples.size());
    } else {
        info = "计数（未换算）  样本: " + std::to_string(channel->raw_samples.size());
    }
    if (!channel->continuous) info += "  时间间断（分段显示）";
    if (!channel->sample_rate) info += "  采样率缺失";
    if (matches > 1) info += "  方向冲突: 同方向有 " + std::to_string(matches) + " 个已选通道";
    ImGui::TextDisabled("%s", info.c_str());

    const float plot_height = std::max(50.0f, section_height - header_height);
    const bool uses_time = app.plot.time_mode && channel->sample_rate &&
                           std::isfinite(*channel->sample_rate) && *channel->sample_rate > 0.0;
    std::size_t order_index = 0;
    for (std::size_t i = 0; i < app.export_settings.order.size(); ++i) {
        if (app.export_settings.order[i] == direction) {
            order_index = i;
            break;
        }
    }
    auto &cache = app.plot.cache[order_index];
    const std::string plot_id = "##plot_" + label;
    const ImPlotFlags flags = ImPlotFlags_NoTitle | ImPlotFlags_NoLegend | ImPlotFlags_NoMenus |
                              ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText;
    if (app.plot.need_reset)
        ImPlot::SetNextAxisLimits(ImAxis_X1, app.plot.x_min, app.plot.x_max, ImPlotCond_Always);
    const SampleValidity &validity = channel->display_validity;
    if (app.plot.reset_y) {
        if (!validity.has_finite) {
            // 全部样本无效或没有样本时仍保留有效横轴，纵轴使用明确的空图范围。
            ImPlot::SetNextAxisLimits(ImAxis_Y1, -1.0, 1.0, ImPlotCond_Always);
        } else if (validity.finite_count() == 1) {
            // 单个有效点需要显式范围才可见，避免自动适配得到退化区间。
            const double center = validity.finite_min;
            const double padding = std::max(std::abs(center) * 0.1, 1e-6);
            ImPlot::SetNextAxisLimits(ImAxis_Y1, center - padding, center + padding,
                                      ImPlotCond_Always);
        } else {
            ImPlot::SetNextAxisToFit(ImAxis_Y1);
        }
    }

    const char *x_label = is_bottom ? (uses_time ? "相对时间 (s)" : "样本索引") : nullptr;
    const char *y_label = nullptr;
    std::string y_storage;
    if (channel->converted) {
        y_storage = "加速度 (";
        y_storage += output_unit_name(app.export_settings.unit);
        y_storage += ")";
        y_label = y_storage.c_str();
    } else {
        y_label = "计数（未换算）";
    }

    if (ImPlot::BeginPlot(plot_id.c_str(), ImVec2(-1.0f, plot_height), flags)) {
        ImPlot::SetupAxes(x_label, y_label, 0, 0);
        ImPlot::SetupAxisLinks(ImAxis_X1, &app.plot.x_min, &app.plot.x_max);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, app.plot.data_x_min, app.plot.data_x_max);
        ImPlot::SetupFinish();

        const ImPlotRect limits = ImPlot::GetPlotLimits(ImAxis_X1, ImAxis_Y1);
        double x_min = limits.X.Min;
        double x_max = limits.X.Max;
        if (!(x_max > x_min)) {
            x_min = app.plot.x_min;
            x_max = app.plot.x_max;
        }
        const int width = std::max(1, static_cast<int>(ImPlot::GetPlotSize().x));
        if (cache.channel != channel || cache.version != channel->version || cache.x_min != x_min ||
            cache.x_max != x_max || cache.width != width || cache.time_mode != uses_time) {
            cache = PlotCache{};
            cache.channel = channel;
            cache.version = channel->version;
            cache.x_min = x_min;
            cache.x_max = x_max;
            cache.width = width;
            cache.time_mode = uses_time;
            PlotRequest request;
            request.x_min = x_min;
            request.x_max = x_max;
            request.time_mode = uses_time;
            request.origin = data.origin;
            request.pixel_width = width;
            request.max_raw_points = 5000;
            cache.series = build_plot_series(*channel, request);
        }

        const ImVec4 color = line_color(app, direction);
        ImPlot::PushStyleColor(ImPlotCol_Line, color);
        for (const auto &series : cache.series) {
            if (series.x.empty()) continue;
            if (series.markers_only || series.x.size() == 1) {
                ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 3.0f, color, 1.0f, color);
                ImPlot::PlotScatter("##wave_points", series.x.data(), series.y.data(),
                                    static_cast<int>(series.x.size()));
            } else {
                ImPlot::PlotLine("##wave", series.x.data(), series.y.data(),
                                 static_cast<int>(series.x.size()));
            }
        }
        ImPlot::PopStyleColor();
        if (!validity.has_finite) {
            const double center_x = (x_min + x_max) * 0.5;
            const double center_y = (limits.Y.Min + limits.Y.Max) * 0.5;
            ImPlot::PlotText("无有效样本", center_x, center_y);
        }

        if (ImPlot::IsPlotHovered()) {
            const ImPlotPoint mouse = ImPlot::GetPlotMousePos();
            const auto index = nearest_visible_sample(*channel, mouse.x, uses_time, data.origin);
            if (index && *index < channel->display_samples.size()) {
                std::size_t local = 0;
                const TimeSegment *segment = find_segment(*channel, *index, local);
                if (segment) {
                    const double x =
                        plot_x_at(*channel, *segment, local, uses_time, data.origin);
                    const double y = channel->display_samples[*index];
                    const bool finite_value = std::isfinite(y);
                    ImPlot::SetNextLineStyle(ImVec4(color.x, color.y, color.z, 0.55f), 1.0f);
                    ImPlot::PlotInfLines("##hoverline", &x, 1);
                    if (finite_value) {
                        ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 4.0f, color, 1.0f,
                                                   ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                        ImPlot::PushStyleColor(ImPlotCol_MarkerFill, color);
                        ImPlot::PlotScatter("##hover", &x, &y, 1);
                        ImPlot::PopStyleColor();
                    }
                    ImGui::BeginTooltip();
                    ImGui::Text("%s · %s", label.c_str(), channel->source_name.c_str());
                    const char *quantity_label =
                        channel->converted
                            ? "加速度"
                            : (channel->sample_kind == SampleKind::Counts ? "原始计数" : "原始数据");
                    if (finite_value) {
                        std::string value_text = format_number(y, 9);
                        if (channel->converted) {
                            value_text += " ";
                            value_text += output_unit_name(app.export_settings.unit);
                        }
                        ImGui::Text("%s：%s", quantity_label, value_text.c_str());
                    } else {
                        ImGui::Text("%s：%s（无效样本）", quantity_label,
                                    invalid_value_name(y).c_str());
                    }
                    if (uses_time) {
                        ImGui::Text("相对时间：%s",
                                    hover_relative_time(*channel, *segment, x, data.origin).c_str());
                        if (segment->start) {
                            const auto offset_ns = static_cast<std::int64_t>(std::llround(
                                static_cast<double>(local) / *channel->sample_rate * 1e9));
                            const auto absolute =
                                *segment->start + std::chrono::nanoseconds{offset_ns};
                            ImGui::Text("绝对时间：%s",
                                        format_time_trimmed(absolute).c_str());
                        } else {
                            ImGui::TextUnformatted("绝对时间：未知");
                        }
                    }
                    ImGui::Text("采样点编号：%zu", *index + 1);
                    ImGui::EndTooltip();
                }
            }
        }
        ImPlot::EndPlot();
        // 内置约束通常已经限制联动范围；这里再统一裁剪一次，防止异常
        // 交互把共享横轴推出有效数据范围。若发生裁剪，下一帧重新应用。
        if (!(app.plot.x_max > app.plot.x_min) || app.plot.x_min < app.plot.data_x_min ||
            app.plot.x_max > app.plot.data_x_max) {
            app.plot.x_min = std::clamp(app.plot.x_min, app.plot.data_x_min, app.plot.data_x_max);
            app.plot.x_max = std::clamp(app.plot.x_max, app.plot.data_x_min, app.plot.data_x_max);
            if (!(app.plot.x_max > app.plot.x_min)) {
                app.plot.x_min = app.plot.data_x_min;
                app.plot.x_max = app.plot.data_x_max;
            }
            app.plot.need_reset = true;
        }
    }
}

} // namespace mdc::ui
