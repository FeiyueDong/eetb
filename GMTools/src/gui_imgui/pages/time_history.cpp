#include "pages/pages.hpp"

#include "app.hpp"
#include "common/format.hpp"
#include "common/plot_series.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <implot.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace gmtools::imgui {
namespace {

std::string value_with_unit(const Trace& trace, double value) {
    if (!std::isfinite(value))
        return std::isnan(value) ? "NaN（无效样本）" : (value > 0.0 ? "+Inf（无效样本）" : "-Inf（无效样本）");
    std::string text = displayed_number(value);
    if (trace.unit != Unit::Unknown)
        text += " " + std::string{name(trace.unit)};
    return text;
}

std::string y_axis_label(const Trace& trace) {
    std::string result = quantity_text(trace.quantity);
    if (trace.unit != Unit::Unknown)
        result += " (" + std::string{name(trace.unit)} + ")";
    else
        result += "（单位未知）";
    return result;
}

void draw_disabled_processing_hint() {
    ImGui::BeginDisabled();
    ImGui::Button("信号处理（G03）");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("有序处理流程、处理前后对比与处理后导出将在 G03 阶段接入；\n当前仅显示原始数据，不提供假处理结果。");
}

} // namespace

void draw_time_history_page(App& app) {
    auto& ws = app.workspace;
    const Trace* trace = ws.viewed_trace();
    if (!trace) {
        ImGui::TextDisabled("没有可显示的通道");
        return;
    }
    const std::size_t view_channel = ws.selection.view_channel;
    const std::uint64_t channel_version =
        view_channel < ws.record.channel_versions.size() ? ws.record.channel_versions[view_channel] : 0;
    const bool time_mode = trace_uses_time(*trace);
    auto& plot = ws.plot;

    std::string title = trace_title(*trace, view_channel + 1);
    ImGui::TextColored(accent_color(), "%s", title.c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("原始数据");
    const std::string meta = timing_text(*trace);
    truncated_text("##channel_meta", meta, meta);

    if (ImGui::Button("重置视图"))
        ws.reset_plot_view();
    tooltip_if_hovered("将横轴恢复到当前通道的完整范围，并按当前可见数据重置纵轴。");
    ImGui::SameLine();
    if (ImGui::Button("编辑通道参数…"))
        app.open_channel_dialog();
    ImGui::SameLine();
    if (ImGui::Button("导出波形…"))
        app.open_export_dialog();
    ImGui::SameLine();
    draw_disabled_processing_hint();
    ImGui::Spacing();

    if (trace->samples.empty()) {
        muted_text("该通道没有样本，无法绘制时程。");
        return;
    }

    const float footer_height = ImGui::GetTextLineHeightWithSpacing() + 4.0f;
    const float plot_height = std::max(120.0f, ImGui::GetContentRegionAvail().y - footer_height);
    const std::string x_label = time_mode ? "经过时间 (s)" : "样本编号（从 1 起）";
    const std::string y_label = y_axis_label(*trace);

    const bool apply_y = plot.reset_y;
    if (plot.need_reset)
        ImPlot::SetNextAxisLimits(ImAxis_X1, plot.x_axis.view_min, plot.x_axis.view_max, ImPlotCond_Always);
    if (apply_y) {
        const auto range = visible_finite_range(*trace, time_mode, plot.x_axis);
        if (!range) {
            plot.y_min = -1.0;
            plot.y_max = 1.0;
        } else if (range->second == range->first) {
            const double centre = range->first;
            const double pad = std::max(std::abs(centre) * 0.1, 1e-6);
            plot.y_min = centre - pad;
            plot.y_max = centre + pad;
        } else {
            const double pad = (range->second - range->first) * 0.06;
            plot.y_min = range->first - pad;
            plot.y_max = range->second + pad;
        }
        ImPlot::SetNextAxisLimits(ImAxis_Y1, plot.y_min, plot.y_max, ImPlotCond_Always);
    }

    const ImPlotFlags flags = ImPlotFlags_NoTitle | ImPlotFlags_NoLegend | ImPlotFlags_NoMenus |
                              ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText;
    const ImPlotAxisFlags axis_flags = ImPlotAxisFlags_None;

    bool plot_drawn = false;
    if (ImPlot::BeginPlot("##time_history_plot", ImVec2(-1.0f, plot_height), flags)) {
        plot_drawn = true;
        ImPlot::SetupAxes(x_label.c_str(), y_label.c_str(), axis_flags, axis_flags);
        ImPlot::SetupAxisLinks(ImAxis_X1, &plot.x_axis.view_min, &plot.x_axis.view_max);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, plot.x_axis.full_min, plot.x_axis.full_max);
        ImPlot::SetupAxisLinks(ImAxis_Y1, &plot.y_min, &plot.y_max);
        ImPlot::SetupFinish();

        const ImPlotRect limits = ImPlot::GetPlotLimits(ImAxis_X1, ImAxis_Y1);
        double visible_x_min = limits.X.Min;
        double visible_x_max = limits.X.Max;
        if (!std::isfinite(visible_x_min) || !std::isfinite(visible_x_max) || !(visible_x_max > visible_x_min)) {
            visible_x_min = plot.x_axis.view_min;
            visible_x_max = plot.x_axis.view_max;
        }
        visible_x_min = std::clamp(visible_x_min, plot.x_axis.full_min, plot.x_axis.full_max);
        visible_x_max = std::clamp(visible_x_max, plot.x_axis.full_min, plot.x_axis.full_max);
        if (!(visible_x_max > visible_x_min)) {
            visible_x_min = plot.x_axis.full_min;
            visible_x_max = plot.x_axis.full_max;
        }

        AxisView visible_axis = plot.x_axis;
        visible_axis.view_min = visible_x_min;
        visible_axis.view_max = visible_x_max;
        const int pixel_width = std::max(1, static_cast<int>(ImPlot::GetPlotSize().x));
        auto& cache = plot.cache;
        if (!cache.valid || cache.channel != view_channel || cache.channel_version != channel_version ||
            cache.time_mode != time_mode || cache.width != pixel_width ||
            cache.view_min != visible_x_min || cache.view_max != visible_x_max) {
            cache.valid = true;
            cache.channel = view_channel;
            cache.channel_version = channel_version;
            cache.time_mode = time_mode;
            cache.width = pixel_width;
            cache.view_min = visible_x_min;
            cache.view_max = visible_x_max;
            cache.series = build_display_series(*trace, time_mode, visible_axis, pixel_width);
        }

        const ImVec4 line_color = accent_color();
        ImPlot::PushStyleColor(ImPlotCol_Line, line_color);
        for (const auto& series : cache.series) {
            if (series.x.empty())
                continue;
            const int count = static_cast<int>(
                std::min<std::size_t>(series.x.size(), static_cast<std::size_t>(std::numeric_limits<int>::max())));
            if (count == 1) {
                ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 3.2f, line_color, 1.0f, line_color);
                ImPlot::PlotScatter("##wave_points", series.x.data(), series.y.data(), count);
            } else {
                ImPlot::PlotLine("##wave", series.x.data(), series.y.data(), count);
            }
        }
        ImPlot::PopStyleColor();

        if (cache.series.empty()) {
            const double centre_y = plot.y_min + (plot.y_max - plot.y_min) * 0.5;
            ImPlot::PlotText("当前范围无有效样本", (visible_x_min + visible_x_max) * 0.5, centre_y);
        }

        if (ImPlot::IsPlotHovered()) {
            const ImPlotPoint mouse = ImPlot::GetPlotMousePos();
            if (const auto index = nearest_visible_sample(*trace, time_mode, visible_axis, mouse.x)) {
                const double x = trace_x_at(*trace, *index, time_mode);
                const double y = trace->samples[*index];
                ImPlot::PushStyleColor(ImPlotCol_Line, ImVec4(line_color.x, line_color.y, line_color.z, 0.55f));
                ImPlot::SetNextLineStyle(ImVec4(line_color.x, line_color.y, line_color.z, 0.55f), 1.0f);
                ImPlot::PlotInfLines("##hover_line", &x, 1);
                ImPlot::PopStyleColor();
                if (std::isfinite(y)) {
                    ImPlot::PushStyleColor(ImPlotCol_MarkerFill, line_color);
                    ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 4.0f, line_color, 1.0f,
                                               ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                    ImPlot::PlotScatter("##hover_point", &x, &y, 1);
                    ImPlot::PopStyleColor();
                }
                ImGui::BeginTooltip();
                ImGui::TextColored(accent_color(), "%s", title.c_str());
                ImGui::Separator();
                ImGui::Text("%s：%s", quantity_text(trace->quantity).c_str(),
                            value_with_unit(*trace, y).c_str());
                if (time_mode) {
                    ImGui::Text("经过时间：%s s（从首样本起算）", displayed_number(x).c_str());
                    ImGui::Text("绝对时间：%s", elapsed_to_utc_text(*trace, x).c_str());
                } else {
                    ImGui::TextUnformatted("采样间隔未知：横轴按样本编号显示");
                }
                ImGui::Text("样本编号：%zu（从 1 起）", *index + 1);
                ImGui::EndTooltip();
            }
        }
        ImPlot::EndPlot();
    }

    if (plot_drawn) {
        plot.reset_y = false;
        plot.need_reset = false;
    }

    // ImPlot 的轴约束通常已经限制联动范围；这里统一裁剪一次，防止异常交互
    // 或极小窗口把视图推离当前数据的有效横轴域。
    if (plot_drawn && plot.x_axis.valid()) {
        const double tolerance =
            std::max(1e-12, (plot.x_axis.full_max - plot.x_axis.full_min) * 1e-9);
        if (plot.x_axis.view_min < plot.x_axis.full_min - tolerance ||
            plot.x_axis.view_max > plot.x_axis.full_max + tolerance) {
            plot.x_axis.view_min = std::clamp(plot.x_axis.view_min, plot.x_axis.full_min, plot.x_axis.full_max);
            plot.x_axis.view_max = std::clamp(plot.x_axis.view_max, plot.x_axis.full_min, plot.x_axis.full_max);
            if (!(plot.x_axis.view_max > plot.x_axis.view_min)) {
                plot.x_axis.view_min = plot.x_axis.full_min;
                plot.x_axis.view_max = plot.x_axis.full_max;
            }
            plot.need_reset = true;
            plot.cache.valid = false;
        }
    }

    std::string info = time_mode ? "横轴：经过时间 (s)，从首样本起算"
                                 : "横轴：样本编号（从 1 起），文件未提供采样间隔";
    if (trace->relative_start_seconds)
        info += "；文件相对起点 " + displayed_number(*trace->relative_start_seconds) + " s";
    if (trace->start_time)
        info += "；首样本 UTC " + timestamp(*trace->start_time);
    else
        info += "；未提供绝对起始时间";
    info += "；导出使用全部原始样本";
    truncated_text("##axis_info", info, info);
}

} // namespace gmtools::imgui
