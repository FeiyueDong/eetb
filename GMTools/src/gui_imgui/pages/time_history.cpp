#include "pages/pages.hpp"

#include "app.hpp"
#include "common/chart_capture_ui.hpp"
#include "common/chart_keys.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/plot_series.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <implot.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace gmtools::imgui {
namespace {

ImVec4 processed_color() { return ImVec4(0.92f, 0.47f, 0.16f, 1.0f); }

std::string value_with_unit(const Trace& trace, double value) {
    if (!std::isfinite(value))
        return std::isnan(value) ? tr("NaN（无效样本）")
                                 : (value > 0.0 ? tr("+Inf（无效样本）") : tr("-Inf（无效样本）"));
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
        result += tr("（单位未知）");
    return result;
}

std::string processed_missing_reason(const Workspace& workspace, std::size_t channel) {
    const auto& processing = workspace.processing;
    if (processing.recipe.operations.empty())
        return tr("处理配方为空：没有处理步骤，不产生处理后结果。");
    if (channel < workspace.selection.processing_selected.size() &&
        !workspace.selection.processing_selected[channel])
        return tr("当前通道未勾选处理。");
    if (processing.results_recipe_version != processing.recipe_version)
        return tr("配方或源数据已经修改，当前通道尚无与当前配方一致的有效结果。");
    if (processing.last_run.attempted &&
        processing.last_run.recipe_version == processing.recipe_version) {
        if (processing.last_run.state == gmtools::ProcessingState::Cancelled)
            return tr("最近一次处理已取消，未发布部分结果。");
        if (processing.last_run.state == gmtools::ProcessingState::Failed)
            return tr("最近一次处理失败，未发布部分结果；请查看时程分析页的诊断。");
    }
    return tr("当前通道尚未执行处理或结果已失效。");
}

struct TracePlotSpec {
    const Trace* trace{nullptr};
    bool time_mode{true};
    double x_offset{0.0};
    std::size_t channel{0};
    std::uint64_t channel_version{0};
    std::uint64_t result_version{0};
    const char* curve_id{"time_original"};
    const char* legend_label{tr("原始数据")};
    const char* source_name{tr("原始数据")};
    ImVec4 color{0.25f, 0.55f, 0.90f, 1.0f};
    const char* x_label{tr("经过时间 (s)")};
    bool show_legend{false};
};

struct PlotDomain {
    double lower{0.0};
    double upper{1.0};
};

PlotDomain domain_of(const Trace& trace, bool time_mode, double x_offset) {
    PlotDomain domain;
    trace_x_domain(trace, time_mode, domain.lower, domain.upper, x_offset);
    return domain;
}

bool domain_contains(const PlotDomain& domain, double value) {
    const double tolerance = std::max(1e-12, (domain.upper - domain.lower) * 1e-9);
    return value >= domain.lower - tolerance && value <= domain.upper + tolerance;
}

// PlotState 的原始视图沿用第一阶段字段；统一成引用包装供通用时程绘制使用。
struct PlotViewRef {
    AxisView& x_axis;
    double& y_min;
    double& y_max;
    bool& reset_y;
    bool& need_reset;
    bool& initialized;
    std::size_t& channel;
    std::uint64_t& channel_version;
    bool& time_mode;
    PlotCache& cache;
};

PlotViewRef as_view(PlotState& plot) {
    return {plot.x_axis, plot.y_min, plot.y_max, plot.reset_y, plot.need_reset,
            plot.initialized, plot.channel, plot.channel_version, plot.time_mode, plot.cache};
}

PlotViewRef as_view(TimePlotView& view) {
    return {view.x_axis, view.y_min, view.y_max, view.reset_y, view.need_reset,
            view.initialized, view.channel, view.channel_version, view.time_mode, view.cache};
}

void init_time_view(TimePlotView& view, const TracePlotSpec& spec, const PlotDomain& domain) {
    view = TimePlotView{};
    view.initialized = true;
    view.channel = spec.channel;
    view.channel_version = spec.channel_version;
    view.result_version = spec.result_version;
    view.time_mode = spec.time_mode;
    view.x_offset = spec.x_offset;
    view.x_axis.set_full(domain.lower, domain.upper);
}

bool time_view_matches(const TimePlotView& view, const TracePlotSpec& spec,
                       const PlotDomain& domain) {
    return view.initialized && view.channel == spec.channel &&
           view.channel_version == spec.channel_version &&
           view.result_version == spec.result_version && view.time_mode == spec.time_mode &&
           view.x_offset == spec.x_offset && view.x_axis.full_min == domain.lower &&
           view.x_axis.full_max == domain.upper;
}

void sync_time_view(TimePlotView& view, const TracePlotSpec& spec, const PlotDomain& domain) {
    if (!time_view_matches(view, spec, domain))
        init_time_view(view, spec, domain);
}

void soft_reset_view(PlotViewRef view, AxisView& axis) {
    axis.reset();
    view.reset_y = true;
    view.need_reset = true;
    view.cache.valid = false;
}

void refresh_series_cache(PlotViewRef view, const TracePlotSpec& spec,
                          const AxisView& visible_axis, int pixel_width) {
    auto& cache = view.cache;
    if (!cache.valid || cache.channel != spec.channel ||
        cache.channel_version != spec.channel_version ||
        cache.result_version != spec.result_version || cache.time_mode != spec.time_mode ||
        cache.width != pixel_width || cache.view_min != visible_axis.view_min ||
        cache.view_max != visible_axis.view_max) {
        cache.valid = true;
        cache.channel = spec.channel;
        cache.channel_version = spec.channel_version;
        cache.result_version = spec.result_version;
        cache.time_mode = spec.time_mode;
        cache.width = pixel_width;
        cache.view_min = visible_axis.view_min;
        cache.view_max = visible_axis.view_max;
        cache.truncated = false;
        cache.series = build_display_series(*spec.trace, spec.time_mode, visible_axis,
                                            pixel_width, spec.x_offset, &cache.truncated);
    }
}

void plot_cached_series(const PlotViewRef& view, const TracePlotSpec& spec, bool show_legend,
                        const char* plot_label) {
    const bool use_legend = show_legend && plot_label != nullptr;
    bool first_label = true;
    for (const auto& series : view.cache.series) {
        if (series.x.empty())
            continue;
        const int count = static_cast<int>(
            std::min<std::size_t>(series.x.size(), static_cast<std::size_t>(std::numeric_limits<int>::max())));
        const std::string label =
            use_legend && first_label ? std::string{plot_label}
                                      : std::string{"##curve_"} + spec.curve_id;
        if (count == 1) {
            ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 3.2f, spec.color, 1.0f, spec.color);
            ImPlot::PlotScatter(label.c_str(), series.x.data(), series.y.data(), count);
        } else {
            ImPlot::PlotLine(label.c_str(), series.x.data(), series.y.data(), count);
        }
        first_label = false;
    }
}

void draw_hover_marker_and_tooltip(const TracePlotSpec& spec, const AxisView& visible_axis,
                                   double mouse_x) {
    if (!spec.trace)
        return;
    const auto index = nearest_visible_sample(*spec.trace, spec.time_mode, visible_axis,
                                              mouse_x, spec.x_offset);
    if (!index)
        return;
    const double x = trace_x_at(*spec.trace, *index, spec.time_mode, spec.x_offset);
    const double y = spec.trace->samples[*index];
    ImPlot::PushStyleColor(ImPlotCol_Line,
                           ImVec4(spec.color.x, spec.color.y, spec.color.z, 0.55f));
    ImPlot::SetNextLineStyle(ImVec4(spec.color.x, spec.color.y, spec.color.z, 0.55f), 1.0f);
    ImPlot::PlotInfLines("##hover_line", &x, 1);
    ImPlot::PopStyleColor();
    if (std::isfinite(y)) {
        ImPlot::PushStyleColor(ImPlotCol_MarkerFill, spec.color);
        ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 4.0f, spec.color, 1.0f,
                                   ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        ImPlot::PlotScatter("##hover_point", &x, &y, 1);
        ImPlot::PopStyleColor();
    }
    ImGui::BeginTooltip();
    ImGui::TextColored(spec.color, "%s", spec.source_name);
    ImGui::Separator();
    ImGui::Text(tr("%s：%s"), quantity_text(spec.trace->quantity).c_str(),
                value_with_unit(*spec.trace, y).c_str());
    if (spec.time_mode) {
        const double local_time = x - spec.x_offset;
        if (spec.x_offset != 0.0) {
            ImGui::Text(tr("记录时间轴：%s s（从原始首样本起）"), displayed_number(x).c_str());
            ImGui::Text(tr("处理后经过时间：%s s（从处理后首样本起）"),
                        displayed_number(local_time).c_str());
        } else {
            ImGui::Text(tr("经过时间：%s s（从首样本起）"), displayed_number(x).c_str());
        }
        ImGui::Text(tr("绝对时间：%s"), elapsed_to_utc_text(*spec.trace, local_time).c_str());
    } else {
        ImGui::TextUnformatted(tr("采样间隔未知：横轴按样本编号显示"));
    }
    ImGui::Text(tr("样本编号：%zu（从 1 起）"), *index + 1);
    ImGui::EndTooltip();
}

bool draw_trace_plot(App& app, const TracePlotSpec& spec, PlotViewRef view, AxisView& axis,
                     float height, const char* plot_id, bool show_legend) {
    if (!spec.trace || spec.trace->samples.empty())
        return false;
    const Trace& trace = *spec.trace;
    const AxisView axis_before = axis;
    if (view.need_reset) {
        ImPlot::SetNextAxisLimits(ImAxis_X1, axis.view_min, axis.view_max, ImPlotCond_Always);
    }
    if (view.reset_y) {
        const auto range = visible_finite_range(trace, spec.time_mode, axis_before, spec.x_offset);
        if (!range) {
            view.y_min = -1.0;
            view.y_max = 1.0;
        } else if (range->second == range->first) {
            const double centre = range->first;
            const double pad = std::max(std::abs(centre) * 0.1, 1e-6);
            view.y_min = centre - pad;
            view.y_max = centre + pad;
        } else {
            const double pad = (range->second - range->first) * 0.06;
            view.y_min = range->first - pad;
            view.y_max = range->second + pad;
        }
        ImPlot::SetNextAxisLimits(ImAxis_Y1, view.y_min, view.y_max, ImPlotCond_Always);
    }

    const ImPlotFlags flags = ImPlotFlags_NoTitle | ImPlotFlags_NoMenus |
                              ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText |
                              (show_legend ? ImPlotFlags_None : ImPlotFlags_NoLegend);
    bool drawn = false;
    if (ImPlot::BeginPlot(plot_id, ImVec2(-1.0f, height), flags)) {
        drawn = true;
        ImPlot::SetupAxes(spec.x_label, y_axis_label(trace).c_str(), ImPlotAxisFlags_None,
                          ImPlotAxisFlags_None);
        ImPlot::SetupAxisLinks(ImAxis_X1, &axis.view_min, &axis.view_max);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, axis.full_min, axis.full_max);
        ImPlot::SetupAxisLinks(ImAxis_Y1, &view.y_min, &view.y_max);
        ImPlot::SetupFinish();

        const ImPlotRect limits = ImPlot::GetPlotLimits(ImAxis_X1, ImAxis_Y1);
        double visible_x_min = limits.X.Min;
        double visible_x_max = limits.X.Max;
        if (!std::isfinite(visible_x_min) || !std::isfinite(visible_x_max) ||
            !(visible_x_max > visible_x_min)) {
            visible_x_min = axis.view_min;
            visible_x_max = axis.view_max;
        }
        visible_x_min = std::clamp(visible_x_min, axis.full_min, axis.full_max);
        visible_x_max = std::clamp(visible_x_max, axis.full_min, axis.full_max);
        if (!(visible_x_max > visible_x_min)) {
            visible_x_min = axis.full_min;
            visible_x_max = axis.full_max;
        }
        AxisView visible_axis = axis;
        visible_axis.view_min = visible_x_min;
        visible_axis.view_max = visible_x_max;
        const int pixel_width = std::max(1, static_cast<int>(ImPlot::GetPlotSize().x));

        const ImVec4 color = spec.color;
        ImPlot::PushStyleColor(ImPlotCol_Line, color);
        refresh_series_cache(view, spec, visible_axis, pixel_width);
        plot_cached_series(view, spec, show_legend, spec.legend_label);
        ImPlot::PopStyleColor();

        if (view.cache.series.empty()) {
            const double centre_y = view.y_min + (view.y_max - view.y_min) * 0.5;
            ImPlot::PlotText(tr("当前范围无有效样本"), (visible_x_min + visible_x_max) * 0.5, centre_y);
        }
        if (!app.chart_capture.suppress_overlays() && ImPlot::IsPlotHovered()) {
            const ImPlotPoint mouse = ImPlot::GetPlotMousePos();
            draw_hover_marker_and_tooltip(spec, visible_axis, mouse.x);
        }
        ImPlot::EndPlot();
    }
    if (drawn) {
        view.reset_y = false;
        view.need_reset = false;
    }
    if (drawn && axis.valid()) {
        const double tolerance = std::max(1e-12, (axis.full_max - axis.full_min) * 1e-9);
        if (axis.view_min < axis.full_min - tolerance ||
            axis.view_max > axis.full_max + tolerance) {
            axis.view_min = std::clamp(axis.view_min, axis.full_min, axis.full_max);
            axis.view_max = std::clamp(axis.view_max, axis.full_min, axis.full_max);
            if (!(axis.view_max > axis.view_min)) {
                axis.view_min = axis.full_min;
                axis.view_max = axis.full_max;
            }
            view.need_reset = true;
            view.cache.valid = false;
        }
    }
    return drawn;
}

void draw_compare_overlay(App& app, const TracePlotSpec& original_spec,
                          const TracePlotSpec& processed_spec, PlotDomain domain,
                          float height) {
    auto& ws = app.workspace;
    auto& plot = ws.plot;
    auto& original_view = plot.compare_original;
    auto& processed_view = plot.compare_processed;
    sync_time_view(original_view, original_spec, domain);
    sync_time_view(processed_view, processed_spec, domain);
    AxisView& axis = original_view.x_axis;
    PlotViewRef orig_ref = as_view(original_view);
    PlotViewRef proc_ref = as_view(processed_view);

    const bool show_original = plot.compare_show_original;
    const bool show_processed = plot.compare_show_processed;
    if (!show_original && !show_processed) {
        muted_text(tr("原始与处理后曲线均已隐藏；勾选上方复选框可恢复显示。"));
        return;
    }

    const AxisView axis_before = axis;
    if (original_view.need_reset || processed_view.need_reset)
        ImPlot::SetNextAxisLimits(ImAxis_X1, axis.view_min, axis.view_max, ImPlotCond_Always);
    const bool reset_y = original_view.reset_y || processed_view.reset_y;
    if (reset_y) {
        std::optional<std::pair<double, double>> combined;
        const auto merge = [&combined](const std::optional<std::pair<double, double>>& range) {
            if (!range)
                return;
            if (!combined)
                combined = range;
            else {
                combined->first = std::min(combined->first, range->first);
                combined->second = std::max(combined->second, range->second);
            }
        };
        if (show_original)
            merge(visible_finite_range(*original_spec.trace, original_spec.time_mode, axis_before,
                                       original_spec.x_offset));
        if (show_processed)
            merge(visible_finite_range(*processed_spec.trace, processed_spec.time_mode, axis_before,
                                       processed_spec.x_offset));
        double y_min = -1.0;
        double y_max = 1.0;
        if (combined) {
            if (combined->second == combined->first) {
                const double pad = std::max(std::abs(combined->first) * 0.1, 1e-6);
                y_min = combined->first - pad;
                y_max = combined->first + pad;
            } else {
                const double pad = (combined->second - combined->first) * 0.06;
                y_min = combined->first - pad;
                y_max = combined->second + pad;
            }
        }
        original_view.y_min = y_min;
        original_view.y_max = y_max;
        processed_view.y_min = y_min;
        processed_view.y_max = y_max;
        ImPlot::SetNextAxisLimits(ImAxis_Y1, y_min, y_max, ImPlotCond_Always);
    }

    const ImPlotFlags flags = ImPlotFlags_NoTitle | ImPlotFlags_NoMenus |
                              ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText;
    bool drawn = false;
    if (ImPlot::BeginPlot("##time_compare_overlay", ImVec2(-1.0f, height), flags)) {
        drawn = true;
        ImPlot::SetupAxes(original_spec.x_label,
                          (y_axis_label(*original_spec.trace) + " / " +
                           y_axis_label(*processed_spec.trace)).c_str(),
                          ImPlotAxisFlags_None, ImPlotAxisFlags_None);
        ImPlot::SetupAxisLinks(ImAxis_X1, &axis.view_min, &axis.view_max);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, axis.full_min, axis.full_max);
        ImPlot::SetupAxisLinks(ImAxis_Y1, &original_view.y_min, &original_view.y_max);
        ImPlot::SetupFinish();

        const ImPlotRect limits = ImPlot::GetPlotLimits(ImAxis_X1, ImAxis_Y1);
        double visible_x_min = limits.X.Min;
        double visible_x_max = limits.X.Max;
        if (!std::isfinite(visible_x_min) || !std::isfinite(visible_x_max) ||
            !(visible_x_max > visible_x_min)) {
            visible_x_min = axis.view_min;
            visible_x_max = axis.view_max;
        }
        visible_x_min = std::clamp(visible_x_min, axis.full_min, axis.full_max);
        visible_x_max = std::clamp(visible_x_max, axis.full_min, axis.full_max);
        if (!(visible_x_max > visible_x_min)) {
            visible_x_min = axis.full_min;
            visible_x_max = axis.full_max;
        }
        AxisView visible_axis = axis;
        visible_axis.view_min = visible_x_min;
        visible_axis.view_max = visible_x_max;
        const int pixel_width = std::max(1, static_cast<int>(ImPlot::GetPlotSize().x));

        if (show_original) {
            ImPlot::PushStyleColor(ImPlotCol_Line, original_spec.color);
            refresh_series_cache(orig_ref, original_spec, visible_axis, pixel_width);
            plot_cached_series(orig_ref, original_spec, true, original_spec.legend_label);
            ImPlot::PopStyleColor();
        }
        if (show_processed) {
            ImPlot::PushStyleColor(ImPlotCol_Line, processed_spec.color);
            refresh_series_cache(proc_ref, processed_spec, visible_axis, pixel_width);
            plot_cached_series(proc_ref, processed_spec, true, processed_spec.legend_label);
            ImPlot::PopStyleColor();
        }
        const bool any_empty = (show_original && orig_ref.cache.series.empty()) ||
                               (show_processed && proc_ref.cache.series.empty());
        const bool all_empty =
            (!show_original || orig_ref.cache.series.empty()) &&
            (!show_processed || proc_ref.cache.series.empty());
        if (all_empty) {
            const double centre_y = original_view.y_min + (original_view.y_max - original_view.y_min) * 0.5;
            ImPlot::PlotText(tr("当前范围无有效样本"), (visible_x_min + visible_x_max) * 0.5, centre_y);
        } else if (any_empty) {
            (void)any_empty;
        }

        if (!app.chart_capture.suppress_overlays() && ImPlot::IsPlotHovered()) {
            const ImPlotPoint mouse = ImPlot::GetPlotMousePos();
            const auto hover_side = [&](const TracePlotSpec& spec, double& x, double& y,
                                        std::optional<std::size_t>& index) -> bool {
                const PlotDomain side_domain =
                    domain_of(*spec.trace, spec.time_mode, spec.x_offset);
                if (!domain_contains(side_domain, mouse.x))
                    return false;
                index = nearest_visible_sample(*spec.trace, spec.time_mode, visible_axis,
                                               mouse.x, spec.x_offset);
                if (!index)
                    return false;
                x = trace_x_at(*spec.trace, *index, spec.time_mode, spec.x_offset);
                y = spec.trace->samples[*index];
                return true;
            };
            double ox = 0.0, oy = 0.0, px = 0.0, py = 0.0;
            std::optional<std::size_t> oi, pi;
            const bool have_orig = show_original && hover_side(original_spec, ox, oy, oi);
            const bool have_proc = show_processed && hover_side(processed_spec, px, py, pi);
            if (have_orig || have_proc) {
                const auto marker = [](const TracePlotSpec& spec, double x, double y, const char* id) {
                    ImPlot::PushStyleColor(ImPlotCol_Line,
                                           ImVec4(spec.color.x, spec.color.y, spec.color.z, 0.5f));
                    ImPlot::PlotInfLines(id, &x, 1);
                    ImPlot::PopStyleColor();
                    if (std::isfinite(y)) {
                        ImPlot::PushStyleColor(ImPlotCol_MarkerFill, spec.color);
                        ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 4.0f, spec.color, 1.0f,
                                                   ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
                        ImPlot::PlotScatter(id, &x, &y, 1);
                        ImPlot::PopStyleColor();
                    }
                };
                if (have_orig)
                    marker(original_spec, ox, oy, "##hover_overlay_orig");
                if (have_proc)
                    marker(processed_spec, px, py, "##hover_overlay_proc");
                ImGui::BeginTooltip();
                ImGui::TextColored(original_spec.color, "%s", tr("当前通道对比"));
                ImGui::Separator();
                if (have_orig) {
                    ImGui::TextUnformatted(tr("原始数据"));
                    ImGui::Text(tr("  值：%s"), value_with_unit(*original_spec.trace, oy).c_str());
                    ImGui::Text(tr("  时间：%s s（原始记录轴）"), displayed_number(ox).c_str());
                    ImGui::Text(tr("  样本 %zu（从 1 起）"), *oi + 1);
                }
                if (have_proc) {
                    ImGui::TextUnformatted(tr("处理后数据"));
                    ImGui::Text(tr("  值：%s"), value_with_unit(*processed_spec.trace, py).c_str());
                    ImGui::Text(tr("  记录时间轴：%s s"), displayed_number(px).c_str());
                    ImGui::Text(tr("  样本 %zu（从 1 起）"), *pi + 1);
                }
                ImGui::EndTooltip();
            }
        }
        ImPlot::EndPlot();
    }
    if (drawn) {
        original_view.reset_y = false;
        original_view.need_reset = false;
        processed_view.reset_y = false;
        processed_view.need_reset = false;
    }
    if (drawn && axis.valid()) {
        const double tolerance = std::max(1e-12, (axis.full_max - axis.full_min) * 1e-9);
        if (axis.view_min < axis.full_min - tolerance ||
            axis.view_max > axis.full_max + tolerance) {
            axis.view_min = std::clamp(axis.view_min, axis.full_min, axis.full_max);
            axis.view_max = std::clamp(axis.view_max, axis.full_min, axis.full_max);
            if (!(axis.view_max > axis.view_min)) {
                axis.view_min = axis.full_min;
                axis.view_max = axis.full_max;
            }
            original_view.need_reset = true;
            processed_view.need_reset = true;
            original_view.cache.valid = false;
            processed_view.cache.valid = false;
        }
    }
}

}  // namespace

void draw_time_history_page(App& app) {
    auto& ws = app.workspace;
    const Trace* trace = ws.viewed_trace();
    if (!trace) {
        ImGui::TextDisabled("%s", tr("没有可显示的通道"));
        return;
    }
    draw_processing_panel(app);
    ImGui::Spacing();

    const std::size_t channel = ws.selection.view_channel;
    const std::uint64_t channel_version =
        channel < ws.record.channel_versions.size() ? ws.record.channel_versions[channel] : 0;
    const bool processed_valid = ws.processing_result_valid(channel);
    const ProcessingTrace* processed =
        processed_valid ? ws.processing.result_for(channel) : nullptr;
    const Trace* processed_trace = processed ? &processed->trace : nullptr;
    const AnalysisObject object = ws.selection.analysis_object;

    const Trace* title_trace = (object != AnalysisObject::Original && processed_trace)
                                   ? processed_trace
                                   : trace;
    ImGui::TextColored(accent_color(), "%s",
                       trace_title(*title_trace, channel + 1).c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("%s", object == AnalysisObject::Original
                                  ? tr("原始数据")
                                  : (object == AnalysisObject::Processed ? tr("处理后数据")
                                                                        : tr("原始/处理后对比")));

    const float plot_footer_height = ImGui::GetTextLineHeightWithSpacing() + 4.0f;
    bool reset_clicked = false;
    if (ImGui::Button(tr("重置视图")))
        reset_clicked = true;
    tooltip_if_hovered(tr("将当前模式的横轴恢复到完整范围，并按可见数据重置纵轴。"));
    ImGui::SameLine();
    if (ImGui::Button(tr("编辑通道参数…")))
        app.open_channel_dialog();
    ImGui::SameLine();
    if (ImGui::Button(tr("导出波形…")))
        app.open_export_dialog();
    const bool compare_chart_visible =
        ws.plot.compare_show_original || ws.plot.compare_show_processed;
    const bool chart_png_available =
        object == AnalysisObject::Original ||
        ((object == AnalysisObject::Processed || object == AnalysisObject::Compare) &&
         processed_valid && processed_trace &&
         (object != AnalysisObject::Compare || compare_chart_visible));
    ImGui::SameLine();
    ImGui::BeginDisabled(!chart_png_available || app.chart_capture.armed ||
                         app.pending_png_job.has_value() ||
                         app.task_kind == TaskKind::PngExport);
    if (ImGui::Button(tr("导出 PNG 图…"))) {
        const char* scope = object == AnalysisObject::Original
                                ? "original"
                                : (object == AnalysisObject::Processed ? "processed" : "compare");
        app.request_chart_png(time_history_chart_key(ws),
                              chart_png_default_name(ws, channel, scope, "time"));
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s",
                          chart_png_available
                              ? tr("保存当前显示的单条时程、叠加对比或完整上下分图；包含坐标轴、图例与分图标题，不受后续缩放影响。")
                              : tr("当前模式没有完整可用的图表（处理后结果缺失或两侧均已隐藏）。"));
    ImGui::Spacing();

    if (object == AnalysisObject::Original) {
        const std::string meta = timing_text(*trace);
        truncated_text("##channel_meta", meta, meta);
        ws.sync_plot_state();
        if (reset_clicked)
            ws.reset_plot_view();
        TracePlotSpec spec;
        spec.trace = trace;
        spec.time_mode = ws.plot.time_mode;
        spec.x_offset = 0.0;
        spec.channel = channel;
        spec.channel_version = channel_version;
        spec.result_version = 0;
        spec.curve_id = "time_original";
        spec.source_name = tr("原始数据");
        spec.color = accent_color();
        spec.x_label = spec.time_mode ? tr("经过时间 (s)") : tr("样本编号（从 1 起）");
        const float plot_height = std::max(120.0f, ImGui::GetContentRegionAvail().y - plot_footer_height);
        app.chart_capture.note_key(time_history_chart_key(ws));
        const bool drawn = draw_trace_plot(app, spec, as_view(ws.plot), ws.plot.x_axis,
                                           plot_height, "##time_history_plot", false);
        if (drawn)
            record_chart_item(app.chart_capture);
        if (ws.plot.cache.truncated)
            muted_text(tr("当前范围离散样本较多，显示已保守限制分段/点数；放大后恢复有效区间，导出不受影响。"));
        std::string info = spec.time_mode ? tr("横轴：经过时间 (s)，从首样本起算")
                                          : tr("横轴：样本编号（从 1 起），文件未提供采样间隔");
        if (trace->relative_start_seconds)
            info += tr("；文件相对起点 ") + displayed_number(*trace->relative_start_seconds) + " s";
        if (trace->start_time)
            info += tr("；首样本 UTC ") + timestamp(*trace->start_time);
        else
            info += tr("；未提供绝对起始时间");
        info += tr("；导出使用全部原始样本");
        truncated_text("##axis_info", info, info);
        return;
    }

    if (object == AnalysisObject::Processed) {
        if (!processed_valid || !processed_trace) {
            ImGui::Spacing();
            ImGui::TextColored(warning_color(), "%s", tr("当前通道缺少有效处理后结果"));
            wrapped_text(processed_missing_reason(ws, channel) +
                         tr(" 不会静默退回原始数据；请修改配方/勾选后重新处理。"));
            return;
        }
        const bool aligned = ws.processed_alignment_known(channel);
        const auto offset = ws.processed_time_offset(channel);
        TracePlotSpec spec;
        spec.trace = processed_trace;
        spec.time_mode = aligned ? true : trace_uses_time(*processed_trace);
        spec.x_offset = (aligned && offset) ? *offset : 0.0;
        spec.channel = channel;
        spec.channel_version = channel_version;
        spec.result_version = ws.processed_result_version(channel);
        spec.curve_id = "time_processed";
        spec.source_name = tr("处理后数据");
        spec.color = processed_color();
        spec.x_label = spec.time_mode
                           ? (aligned ? tr("原始记录经过时间 (s)") : tr("处理后经过时间 (s)"))
                           : tr("样本编号（从 1 起）");
        const PlotDomain domain = domain_of(*processed_trace, spec.time_mode, spec.x_offset);
        auto& view = ws.plot.processed;
        if (reset_clicked)
            soft_reset_view(as_view(view), view.x_axis);
        sync_time_view(view, spec, domain);

        std::string meta = timing_text(*processed_trace) +
                           tr("；执行 ") + std::to_string(processed->steps.size()) + tr(" 步");
        if (processed->elapsed_offset_seconds)
            meta += tr("；累计截取偏移 ") + displayed_number(*processed->elapsed_offset_seconds) + " s";
        if (processed->sample_offset)
            meta += tr("；源样本偏移 ") + std::to_string(*processed->sample_offset);
        if (processed->resample_end_shift_seconds)
            meta += tr("；重采样末端偏移 ") +
                    displayed_number(*processed->resample_end_shift_seconds) + " s";
        truncated_text("##processed_meta", meta, meta);
        if (aligned && spec.x_offset != 0.0) {
            muted_text(tr("对比/显示时间基准：处理后曲线按原始记录时间轴显示，起点偏移 +") +
                       displayed_number(spec.x_offset) + tr(" s（只使用核心记录的偏移一次）。"));
        } else if (aligned) {
            muted_text(tr("时间基准：处理后采样间隔与原始记录首样本对齐（偏移 0 s）。"));
        } else {
            muted_text(tr("时间基准不可靠：按处理后自身时间/样本坐标显示，不与原始记录虚构对齐。"));
        }
        const float plot_height = std::max(120.0f, ImGui::GetContentRegionAvail().y - plot_footer_height);
        app.chart_capture.note_key(time_history_chart_key(ws));
        const bool drawn = draw_trace_plot(app, spec, as_view(view), view.x_axis, plot_height,
                                           "##time_processed_plot", false);
        if (drawn)
            record_chart_item(app.chart_capture);
        if (view.cache.truncated)
            muted_text(tr("当前范围离散样本较多，显示已保守限制分段/点数；放大后恢复有效区间，导出不受影响。"));
        std::string info = spec.time_mode
                               ? (aligned ? tr("横轴：原始记录经过时间 (s)")
                                          : tr("横轴：处理后经过时间 (s)，从处理后首样本起算"))
                               : tr("横轴：处理后样本编号（从 1 起）");
        info += tr("；导出使用全部处理后样本与处理历史");
        truncated_text("##axis_info", info, info);
        return;
    }

    // 对比模式：两侧独立判断可用性；任一侧缺失时明确提示，不宣称完成对比。
    if (!processed_valid || !processed_trace) {
        ImGui::TextColored(warning_color(), "%s", tr("对比未完成：当前通道缺少有效处理后结果"));
        wrapped_text(std::string{tr("缺失侧：处理后数据（")} + processed_missing_reason(ws, channel) +
                     tr("） 以下仅显示原始数据，不构成完整对比，也不会静默回退为处理后导出。"));
        ws.sync_plot_state();
        if (reset_clicked)
            ws.reset_plot_view();
        TracePlotSpec spec;
        spec.trace = trace;
        spec.time_mode = ws.plot.time_mode;
        spec.channel = channel;
        spec.channel_version = channel_version;
        spec.curve_id = "time_original";
        spec.source_name = tr("原始数据");
        spec.color = accent_color();
        spec.x_label = spec.time_mode ? tr("经过时间 (s)") : tr("样本编号（从 1 起）");
        const float plot_height =
            std::max(120.0f, ImGui::GetContentRegionAvail().y - plot_footer_height);
        draw_trace_plot(app, spec, as_view(ws.plot), ws.plot.x_axis, plot_height,
                        "##time_compare_original_only", false);
        return;
    }

    const bool aligned = ws.processed_alignment_known(channel);
    const auto offset = ws.processed_time_offset(channel);
    TracePlotSpec original_spec;
    original_spec.trace = trace;
    original_spec.time_mode = trace_uses_time(*trace);
    original_spec.x_offset = 0.0;
    original_spec.channel = channel;
    original_spec.channel_version = channel_version;
    original_spec.result_version = 0;
    original_spec.curve_id = "time_compare_original";
    original_spec.legend_label = tr("原始数据");
    original_spec.source_name = tr("原始数据");
    original_spec.color = accent_color();
    original_spec.show_legend = true;
    TracePlotSpec processed_spec;
    processed_spec.trace = processed_trace;
    processed_spec.time_mode = aligned ? true : trace_uses_time(*processed_trace);
    processed_spec.x_offset = (aligned && offset) ? *offset : 0.0;
    processed_spec.channel = channel;
    processed_spec.channel_version = channel_version;
    processed_spec.result_version = ws.processed_result_version(channel);
    processed_spec.curve_id = "time_compare_processed";
    processed_spec.legend_label = tr("处理后数据");
    processed_spec.source_name = tr("处理后数据");
    processed_spec.color = processed_color();
    processed_spec.show_legend = true;

    const bool overlay_compatible =
        aligned && trace->quantity == processed_trace->quantity &&
        trace->unit == processed_trace->unit;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("曲线显示"));
    ImGui::SameLine();
    if (ImGui::Checkbox((std::string{tr("显示原始")} + "##compare_show_orig").c_str(),
                        &ws.plot.compare_show_original)) {
        ws.plot.compare_original.reset_y = true;
        ws.plot.compare_processed.reset_y = true;
    }
    ImGui::SameLine();
    if (ImGui::Checkbox((std::string{tr("显示处理后")} + "##compare_show_proc").c_str(),
                        &ws.plot.compare_show_processed)) {
        ws.plot.compare_original.reset_y = true;
        ws.plot.compare_processed.reset_y = true;
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("对比布局"));
    ImGui::SameLine();
    if (ImGui::RadioButton((std::string{tr("自动")} + "##compare_layout_auto").c_str(),
                           ws.plot.compare_layout == CompareLayout::Auto))
        ws.plot.compare_layout = CompareLayout::Auto;
    tooltip_if_hovered(tr("自动：时间基准可靠且物理量、单位相同时叠加；否则上下分图。"));
    ImGui::SameLine();
    ImGui::BeginDisabled(!overlay_compatible);
    if (ImGui::RadioButton((std::string{tr("叠加")} + "##compare_layout_overlay").c_str(),
                           ws.plot.compare_layout == CompareLayout::Overlay))
        ws.plot.compare_layout = CompareLayout::Overlay;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s",
                          overlay_compatible
                              ? tr("主动叠加：使用可靠的共同时间基准和统一纵轴。")
                              : tr("叠加不可用：必须具有可靠共同时间基准且物理量、单位相同；仍按分图显示。"));
    ImGui::SameLine();
    if (ImGui::RadioButton((std::string{tr("分图")} + "##compare_layout_split").c_str(),
                           ws.plot.compare_layout == CompareLayout::Split))
        ws.plot.compare_layout = CompareLayout::Split;
    tooltip_if_hovered(tr("主动分图：时间基准可靠时联动横轴，纵轴独立；基准不可靠时不联动。"));

    const auto layout = ws.plot.compare_layout;
    const bool overlay = overlay_compatible &&
                         (layout == CompareLayout::Overlay ||
                          layout == CompareLayout::Auto);
    const PlotDomain original_domain = domain_of(*trace, original_spec.time_mode, 0.0);
    const PlotDomain processed_domain =
        domain_of(*processed_trace, processed_spec.time_mode, processed_spec.x_offset);
    PlotDomain combined_domain = original_domain;
    if (aligned) {
        combined_domain.lower = std::min(original_domain.lower, processed_domain.lower);
        combined_domain.upper = std::max(original_domain.upper, processed_domain.upper);
    }
    if (aligned) {
        original_spec.x_label = tr("原始记录经过时间 (s)");
        processed_spec.x_label = tr("原始记录经过时间 (s)");
    } else {
        original_spec.x_label = original_spec.time_mode ? tr("原始经过时间 (s)") : tr("原始样本编号");
        processed_spec.x_label =
            processed_spec.time_mode ? tr("处理后经过时间 (s)") : tr("处理后样本编号");
    }
    const bool linked = aligned;
    const bool layout_changed =
        ws.plot.compare_linked != linked || ws.plot.compare_overlay != overlay;
    ws.plot.compare_linked = linked;
    ws.plot.compare_overlay = overlay;
    if (layout == CompareLayout::Overlay && !overlay_compatible)
        muted_text(tr("所选叠加不满足条件（共同时间基准不可靠或物理量/单位不同），已明确回退为上下分图。"));
    else if (layout == CompareLayout::Split)
        muted_text(linked
                       ? tr("对比方式：主动上下分图，横轴按原始记录时间联动，纵轴独立。")
                       : tr("时间基准不可靠：上下分图且横轴独立，不虚构时间对齐。"));
    else if (linked)
        muted_text(overlay
                       ? tr("对比方式：叠加显示（物理量与单位相同，共用纵轴），横轴按原始记录时间对齐。")
                       : tr("对比方式：上下分图（物理量/单位不同），横轴按原始记录时间联动，纵轴独立。"));
    else
        muted_text(tr("时间基准不可靠：上下分图且横轴独立，不虚构时间对齐。"));

    std::string meta = std::string{tr("原始：")} + timing_text(*trace) + "\n" + tr("处理后：") +
                       timing_text(*processed_trace) + tr("；执行 ") +
                       std::to_string(processed->steps.size()) + tr(" 步");
    if (aligned && processed_spec.x_offset != 0.0)
        meta += tr("；共同时间基准起点偏移 +") + displayed_number(processed_spec.x_offset) + " s";
    wrapped_text(meta);

    auto reset_compare = [&] {
        const auto reset_flags = [](TimePlotView& view) {
            view.reset_y = true;
            view.need_reset = true;
            view.cache.valid = false;
        };
        reset_flags(ws.plot.compare_original);
        reset_flags(ws.plot.compare_processed);
        if (linked) {
            ws.plot.compare_original.x_axis.reset();
        } else {
            ws.plot.compare_original.x_axis.reset();
            ws.plot.compare_processed.x_axis.reset();
        }
    };
    if (reset_clicked || layout_changed)
        reset_compare();

    app.chart_capture.note_key(time_history_chart_key(ws));
    const float available_height = std::max(160.0f, ImGui::GetContentRegionAvail().y - plot_footer_height);
    if (overlay) {
        sync_time_view(ws.plot.compare_original, original_spec, combined_domain);
        sync_time_view(ws.plot.compare_processed, processed_spec, combined_domain);
        draw_compare_overlay(app, original_spec, processed_spec, combined_domain, available_height);
        if (ws.plot.compare_show_original || ws.plot.compare_show_processed)
            record_chart_item(app.chart_capture);
        if ((ws.plot.compare_show_original && ws.plot.compare_original.cache.truncated) ||
            (ws.plot.compare_show_processed && ws.plot.compare_processed.cache.truncated))
            muted_text(tr("当前范围离散样本较多，显示已保守限制分段/点数；放大后恢复有效区间，导出不受影响。"));
        truncated_text("##axis_info",
                       tr("横轴：原始记录经过时间 (s)；导出使用两侧完整数据（按来源分别导出，不混写同一文件）。"),
                       tr("横轴：原始记录经过时间 (s)"));
        return;
    }

    const bool show_orig = ws.plot.compare_show_original;
    const bool show_proc = ws.plot.compare_show_processed;
    if (!show_orig && !show_proc) {
        muted_text(tr("原始与处理后曲线均已隐藏；勾选上方复选框可恢复显示。"));
        return;
    }
    const int visible_plots = (show_orig ? 1 : 0) + (show_proc ? 1 : 0);
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float single_height =
        visible_plots == 2 ? std::max(90.0f, (available_height - spacing) * 0.5f)
                           : available_height;
    const bool original_initialized =
        time_view_matches(ws.plot.compare_original, original_spec, linked ? combined_domain : original_domain);
    const bool processed_initialized =
        time_view_matches(ws.plot.compare_processed, processed_spec, linked ? combined_domain : processed_domain);
    if (!original_initialized)
        init_time_view(ws.plot.compare_original, original_spec,
                       linked ? combined_domain : original_domain);
    if (!processed_initialized)
        init_time_view(ws.plot.compare_processed, processed_spec,
                       linked ? combined_domain : processed_domain);

    AxisView& shared_axis = ws.plot.compare_original.x_axis;
    if (show_orig) {
        if (visible_plots == 2) {
            muted_text(tr("原始数据"));
            record_chart_item(app.chart_capture);
        }
        AxisView& axis = linked ? shared_axis : ws.plot.compare_original.x_axis;
        const bool drawn = draw_trace_plot(app, original_spec, as_view(ws.plot.compare_original),
                                           axis, single_height, "##time_compare_original_plot",
                                           false);
        if (drawn)
            record_chart_item(app.chart_capture);
    }
    if (show_proc) {
        if (visible_plots == 2) {
            muted_text(tr("处理后数据"));
            record_chart_item(app.chart_capture);
        }
        AxisView& axis = linked ? shared_axis : ws.plot.compare_processed.x_axis;
        const bool drawn = draw_trace_plot(
            app, processed_spec, as_view(ws.plot.compare_processed), axis, single_height,
            "##time_compare_processed_plot", false);
        if (drawn)
            record_chart_item(app.chart_capture);
    }
    if ((show_orig && ws.plot.compare_original.cache.truncated) ||
        (show_proc && ws.plot.compare_processed.cache.truncated))
        muted_text(tr("当前范围离散样本较多，显示已保守限制分段/点数；放大后恢复有效区间，导出不受影响。"));
    truncated_text("##axis_info",
                   linked ? tr("横轴：原始记录经过时间 (s)，两图联动；纵轴独立。导出使用两侧完整数据。")
                          : tr("横轴：各自真实时间/样本坐标，未联动；导出使用两侧完整数据。"),
                   linked ? tr("横轴：原始记录经过时间 (s)，两图联动")
                          : tr("横轴独立，不虚构时间对齐"));
}

}  // namespace gmtools::imgui
