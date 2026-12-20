#include "pages/analysis_common.hpp"

#include "common/file_dialog.hpp"
#include "common/format.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <implot.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace gmtools::imgui {
namespace {

struct AvailableCurve {
    std::size_t index{0};
    int side{0};
    AnalysisSource source{AnalysisSource::Original};
    const std::vector<double>* x{nullptr};
    const std::vector<double>* y{nullptr};
    std::string unit_text;
    std::string y_label;
    std::string quantity_tag;
    std::string compatibility_tag;
    std::string data_tag;
    const char* label{"原始数据"};
    ImVec4 color;
    bool show{true};
};

std::optional<std::pair<double, double>> full_y_domain(const std::vector<double>& y, bool log_y) {
    bool found = false;
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -std::numeric_limits<double>::infinity();
    for (const double value : y) {
        if (!std::isfinite(value))
            continue;
        if (log_y && !(value > 0.0))
            continue;
        minimum = std::min(minimum, value);
        maximum = std::max(maximum, value);
        found = true;
    }
    if (!found || !std::isfinite(minimum) || !std::isfinite(maximum))
        return std::nullopt;
    if (maximum == minimum) {
        if (log_y) {
            minimum *= 0.9;
            maximum *= 1.1;
        } else {
            const double pad = std::max(std::abs(minimum) * 0.06, 1e-9);
            minimum -= pad;
            maximum += pad;
        }
    } else if (log_y) {
        const double low_log = std::log(minimum);
        const double high_log = std::log(maximum);
        const double span = high_log - low_log;
        minimum = std::exp(low_log - span * 0.06);
        maximum = std::exp(high_log + span * 0.06);
    } else {
        const double pad = (maximum - minimum) * 0.06;
        minimum -= pad;
        maximum += pad;
    }
    if (!(maximum > minimum))
        return std::nullopt;
    return std::pair{minimum, maximum};
}

void fit_y_range(const std::optional<std::pair<double, double>>& range, bool log_y,
                 double full_min, double full_max, double& low, double& high) {
    if (!range) {
        low = full_min;
        high = full_max;
    } else if (range->second == range->first) {
        if (log_y) {
            low = range->first * 0.9;
            high = range->first * 1.1;
        } else {
            const double pad = std::max(std::abs(range->first) * 0.1, 1e-6);
            low = range->first - pad;
            high = range->first + pad;
        }
    } else if (log_y) {
        const double low_log = std::log(range->first);
        const double high_log = std::log(range->second);
        const double span = high_log - low_log;
        low = std::exp(low_log - span * 0.06);
        high = std::exp(high_log + span * 0.06);
    } else {
        const double pad = (range->second - range->first) * 0.06;
        low = range->first - pad;
        high = range->second + pad;
    }
    low = std::max(low, full_min);
    high = std::min(high, full_max);
    if (log_y) {
        low = std::max(low, std::numeric_limits<double>::min());
        if (!(high > low))
            high = std::min(full_max, low * 1.1);
    }
    if (!(high > low)) {
        low = full_min;
        high = full_max;
    }
}

void setup_xy_axes(AxisView& x_axis, double& y_min, double& y_max, double y_full_min,
                   double y_full_max, bool log_x, bool log_y, const char* x_label,
                   const std::string& y_label) {
    ImPlot::SetupAxes(x_label, y_label.c_str(), ImPlotAxisFlags_None, ImPlotAxisFlags_None);
    ImPlot::SetupAxisScale(ImAxis_X1, log_x ? ImPlotScale_Log10 : ImPlotScale_Linear);
    ImPlot::SetupAxisScale(ImAxis_Y1, log_y ? ImPlotScale_Log10 : ImPlotScale_Linear);
    ImPlot::SetupAxisLinks(ImAxis_X1, &x_axis.view_min, &x_axis.view_max);
    ImPlot::SetupAxisLinks(ImAxis_Y1, &y_min, &y_max);
    ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, x_axis.full_min, x_axis.full_max);
    ImPlot::SetupAxisLimitsConstraints(ImAxis_Y1, y_full_min, y_full_max);
    ImPlot::SetupFinish();
}

AxisView read_visible_x_axis(const AxisView& axis) {
    const ImPlotRect limits = ImPlot::GetPlotLimits(ImAxis_X1, ImAxis_Y1);
    double minimum = limits.X.Min;
    double maximum = limits.X.Max;
    if (!std::isfinite(minimum) || !std::isfinite(maximum) || !(maximum > minimum)) {
        minimum = axis.view_min;
        maximum = axis.view_max;
    }
    minimum = std::clamp(minimum, axis.full_min, axis.full_max);
    maximum = std::clamp(maximum, axis.full_min, axis.full_max);
    if (!(maximum > minimum)) {
        minimum = axis.full_min;
        maximum = axis.full_max;
    }
    AxisView visible = axis;
    visible.view_min = minimum;
    visible.view_max = maximum;
    return visible;
}

std::string xy_cache_key(const XyViewState& view, const AnalysisCurveInput& curve,
                         const AxisView& visible, bool log_y, int width) {
    return view.signature + "|" + curve.data_tag + "|" +
           (visible.logarithmic ? "logx" : "linx") + "|" + (log_y ? "logy" : "liny") + "|" +
           std::to_string(width) + "|" + exact_number(visible.view_min) + "|" +
           exact_number(visible.view_max) + "|" + exact_number(visible.full_min) + "|" +
           exact_number(visible.full_max);
}

void refresh_xy_cache(XyViewState& view, const AnalysisCurveInput& curve, int side,
                      const AxisView& visible, bool log_y, int width) {
    auto& cache = view.caches[side];
    const auto key = xy_cache_key(view, curve, visible, log_y, width);
    if (cache.valid && cache.signature == key)
        return;
    cache.valid = true;
    cache.signature = key;
    cache.truncated = false;
    cache.series = build_xy_display_series(*curve.x, *curve.y, visible, log_y, width,
                                           &cache.truncated);
}

void draw_xy_series(const XyViewState& view, int side, const AnalysisCurveInput& curve,
                    bool show_legend) {
    bool first_label = true;
    for (const auto& series : view.caches[side].series) {
        if (series.x.empty())
            continue;
        const int count = static_cast<int>(
            std::min<std::size_t>(series.x.size(),
                                  static_cast<std::size_t>(std::numeric_limits<int>::max())));
        const std::string label =
            show_legend && first_label
                ? std::string(curve.label) + "##xy_legend_" + std::to_string(side)
                : std::string{"##xy_curve_"} + std::to_string(side);
        if (count == 1) {
            const ImVec4 color = analysis_source_color(curve.source);
            ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 3.2f, color, 1.0f, color);
            ImPlot::PlotScatter(label.c_str(), series.x.data(), series.y.data(), count);
        } else {
            ImPlot::PlotLine(label.c_str(), series.x.data(), series.y.data(), count);
        }
        first_label = false;
    }
}

void draw_xy_hover_tooltip_row(const AnalysisCurveInput& curve, std::size_t index,
                               const std::string& x_unit, const char* prefix,
                               const std::string& suffix) {
    (void)prefix;
    (void)suffix;
    const double x = (*curve.x)[index];
    const double y = (*curve.y)[index];
    ImGui::TextColored(analysis_source_color(curve.source), "%s", curve.label);
    ImGui::Text("  %s：%s %s", curve.quantity_tag.c_str(), displayed_number(x).c_str(),
                x_unit.c_str());
    ImGui::Text("  值：%s %s", displayed_number(y).c_str(), curve.unit_text.c_str());
}

void draw_xy_marker(const AnalysisCurveInput& curve, int side, double x, double y,
                    bool draw_line) {
    const ImVec4 color = analysis_source_color(curve.source);
    const std::string id = "##xy_hover_" + std::to_string(side);
    if (draw_line) {
        ImPlot::PushStyleColor(ImPlotCol_Line, ImVec4(color.x, color.y, color.z, 0.55f));
        ImPlot::PlotInfLines((id + "_line").c_str(), &x, 1);
        ImPlot::PopStyleColor();
    }
    if (std::isfinite(y)) {
        ImPlot::PushStyleColor(ImPlotCol_MarkerFill, color);
        ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, 4.0f, color, 1.0f,
                                   ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
        ImPlot::PlotScatter((id + "_point").c_str(), &x, &y, 1);
        ImPlot::PopStyleColor();
    }
}

void clamp_xy_x_after_plot(XyViewState& view, bool& cache_invalid, bool& need_reset) {
    if (!view.x_axis.valid())
        return;
    const double tolerance =
        std::max(1e-12, (view.x_axis.full_max - view.x_axis.full_min) * 1e-9);
    if (view.x_axis.view_min < view.x_axis.full_min - tolerance ||
        view.x_axis.view_max > view.x_axis.full_max + tolerance) {
        view.x_axis.view_min =
            std::clamp(view.x_axis.view_min, view.x_axis.full_min, view.x_axis.full_max);
        view.x_axis.view_max =
            std::clamp(view.x_axis.view_max, view.x_axis.full_min, view.x_axis.full_max);
        if (!(view.x_axis.view_max > view.x_axis.view_min)) {
            view.x_axis.view_min = view.x_axis.full_min;
            view.x_axis.view_max = view.x_axis.full_max;
        }
        cache_invalid = true;
        need_reset = true;
    }
}

}  // namespace

ImVec4 analysis_source_color(AnalysisSource source) {
    return source == AnalysisSource::Processed ? ImVec4(0.92f, 0.47f, 0.16f, 1.0f)
                                                : accent_color();
}

const char* analysis_source_label(AnalysisSource source) {
    return source == AnalysisSource::Processed ? "处理后数据" : "原始数据";
}

bool analysis_source_available(const Workspace& workspace, std::size_t channel,
                               AnalysisSource source) {
    if (channel >= workspace.record.channel_count())
        return false;
    if (source == AnalysisSource::Original)
        return true;
    return workspace.processing_result_valid(channel);
}

std::string analysis_source_missing_reason(const Workspace& workspace, std::size_t channel,
                                           AnalysisSource source) {
    if (source == AnalysisSource::Original)
        return "没有可用的原始通道。";
    const auto& processing = workspace.processing;
    if (processing.recipe.operations.empty())
        return "处理配方为空，没有处理后数据。";
    if (channel < workspace.selection.processing_selected.size() &&
        !workspace.selection.processing_selected[channel])
        return "当前通道未勾选处理。";
    if (processing.results_recipe_version != processing.recipe_version)
        return "处理配方或源数据已修改，当前通道尚无与当前配方一致的有效处理结果。";
    if (processing.last_run.attempted &&
        processing.last_run.recipe_version == processing.recipe_version) {
        if (processing.last_run.state == gmtools::ProcessingState::Cancelled)
            return "最近一次处理已取消，未发布部分结果。";
        if (processing.last_run.state == gmtools::ProcessingState::Failed)
            return "最近一次处理失败，未发布部分结果；请查看时程分析页诊断。";
    }
    return "当前通道尚未执行处理或结果已失效。";
}

void reset_xy_domain(XyViewState& view) {
    view.x_axis = AxisView{};
    view.need_reset = true;
    view.reset_y[0] = view.reset_y[1] = true;
    for (auto& cache : view.caches) {
        cache.valid = false;
        cache.signature.clear();
        cache.series.clear();
        cache.truncated = false;
    }
}

void export_analysis_text(App& app, const std::string& default_name,
                          const std::string& extension, const std::string& filter_label,
                          const std::string& title, const std::string& text) {
    auto& ws = app.workspace;
    if (!ws.record.valid())
        return;
    std::string start;
    if (app.settings.remember_directories && !app.settings.last_output_dir.empty()) {
        std::error_code ec;
        if (std::filesystem::is_directory(path_from_utf8(app.settings.last_output_dir), ec) && !ec)
            start = app.settings.last_output_dir;
    }
    if (start.empty()) {
        const auto parent = ws.record.source_path.parent_path();
        start = path_to_utf8(parent.empty() ? std::filesystem::path{"."} : parent);
    }
    const auto picked = save_file_dialog(start, default_name, extension, filter_label);
    if (!picked.error.empty()) {
        app.show_message("无法导出分析结果", picked.error);
        return;
    }
    if (!picked.path)
        return;
    const auto target = *picked.path;
    const auto protected_input = ws.record.source_path;
    const auto write_now = [&app, target, text, protected_input](bool overwrite) {
        const auto diagnostics = save_analysis_output(target, text, overwrite, protected_input);
        if (has_errors(diagnostics)) {
            app.show_message("无法导出分析结果", "结果文件未写出。", diagnostic_text(diagnostics));
            return;
        }
        if (app.settings.remember_directories) {
            const auto parent = target.parent_path();
            app.settings.last_output_dir =
                path_to_utf8(parent.empty() ? std::filesystem::path{"."} : parent);
        }
        app.set_status("已导出分析结果：" + path_to_utf8(target));
    };
    std::error_code ec;
    const bool exists = std::filesystem::exists(target, ec);
    if (!ec && exists) {
        app.ask_confirm(title + "：覆盖现有文件？",
                        path_to_utf8(target) + " 已存在，覆盖后原文件内容将丢失。", "覆盖保存",
                        [write_now] { write_now(true); });
        return;
    }
    write_now(false);
}

void draw_analysis_xy_plot(App& app, XyViewState& view, bool& log_x, bool& log_y,
                           const std::string& identity_signature, float height,
                           const char* plot_id, const char* x_label,
                           const std::string& x_unit,
                           const std::array<AnalysisCurveInput, 2>& curves) {
    if (view.signature != identity_signature) {
        view = XyViewState{};
        view.signature = identity_signature;
    }
    if (view.x_axis.valid() && view.x_axis.logarithmic != log_x)
        reset_xy_domain(view);

    std::vector<AvailableCurve> available;
    for (std::size_t i = 0; i < curves.size(); ++i) {
        const auto& curve = curves[i];
        if (!curve.requested || !curve.result_valid || !curve.x || !curve.y)
            continue;
        if (curve.x->empty() || curve.y->empty())
            continue;
        AvailableCurve entry;
        entry.index = i;
        entry.side = static_cast<int>(AnalysisState::index(curve.source));
        entry.source = curve.source;
        entry.x = curve.x;
        entry.y = curve.y;
        entry.unit_text = curve.unit_text;
        entry.y_label = curve.y_label;
        entry.quantity_tag = curve.quantity_tag;
        entry.compatibility_tag = curve.compatibility_tag;
        entry.data_tag = curve.data_tag;
        entry.label = curve.label;
        entry.color = analysis_source_color(curve.source);
        entry.show = curve.show;
        available.push_back(std::move(entry));
    }
    if (available.empty())
        return;

    if (log_y) {
        bool missing_positive = false;
        for (const auto& entry : available)
            if (!full_y_domain(*entry.y, true)) {
                missing_positive = true;
                break;
            }
        if (missing_positive) {
            log_y = false;
            reset_xy_domain(view);
            app.set_status("存在没有正值的曲线，已关闭对数纵轴；完整计算结果未修改。");
        }
    }

    if (!view.x_axis.valid()) {
        std::optional<std::pair<double, double>> x_domain;
        for (const auto& entry : available) {
            const auto domain = xy_x_domain(*entry.x, log_x);
            if (!domain)
                continue;
            if (!x_domain)
                x_domain = domain;
            else {
                x_domain->first = std::min(x_domain->first, domain->first);
                x_domain->second = std::max(x_domain->second, domain->second);
            }
        }
        if (!x_domain && log_x) {
            log_x = false;
            reset_xy_domain(view);
            app.set_status("所选结果没有正的横坐标值，已关闭对数横轴；完整计算结果未修改。");
            for (const auto& entry : available) {
                const auto domain = xy_x_domain(*entry.x, false);
                if (!domain)
                    continue;
                if (!x_domain)
                    x_domain = domain;
                else {
                    x_domain->first = std::min(x_domain->first, domain->first);
                    x_domain->second = std::max(x_domain->second, domain->second);
                }
            }
        }
        if (!x_domain)
            return;
        if (!set_xy_axis(view.x_axis, x_domain->first, x_domain->second, log_x)) {
            app.set_status("无法为当前 XY 数据建立坐标轴范围。");
            return;
        }
        view.need_reset = true;
        view.reset_y[0] = view.reset_y[1] = true;
        for (const auto& entry : available) {
            const auto full_y = full_y_domain(*entry.y, log_y);
            if (!full_y)
                continue;
            view.y_full_min[entry.side] = full_y->first;
            view.y_full_max[entry.side] = full_y->second;
            view.y_min[entry.side] = full_y->first;
            view.y_max[entry.side] = full_y->second;
        }
        for (auto& cache : view.caches) {
            cache.valid = false;
            cache.signature.clear();
            cache.series.clear();
            cache.truncated = false;
        }
    }

    std::vector<AvailableCurve> drawn;
    for (const auto& entry : available)
        if (entry.show)
            drawn.push_back(entry);
    if (drawn.empty()) {
        muted_text("当前对比曲线均已隐藏；勾选上方复选框可恢复显示。");
        return;
    }

    bool any_truncated = false;
    const bool overlay =
        drawn.size() == 2 && drawn[0].unit_text == drawn[1].unit_text &&
        drawn[0].quantity_tag == drawn[1].quantity_tag &&
        drawn[0].compatibility_tag == drawn[1].compatibility_tag &&
        drawn[0].y_label == drawn[1].y_label;

    if (overlay) {
        const int side0 = drawn[0].side;
        double full_min = std::numeric_limits<double>::infinity();
        double full_max = -std::numeric_limits<double>::infinity();
        for (const auto& entry : drawn) {
            full_min = std::min(full_min, view.y_full_min[entry.side]);
            full_max = std::max(full_max, view.y_full_max[entry.side]);
        }
        if (!std::isfinite(full_min) || !(full_max > full_min)) {
            full_min = -1.0;
            full_max = 1.0;
        }
        const bool reset_y = view.reset_y[0] || view.reset_y[1];
        if (view.need_reset)
            ImPlot::SetNextAxisLimits(ImAxis_X1, view.x_axis.view_min, view.x_axis.view_max,
                                      ImPlotCond_Always);
        if (reset_y) {
            std::optional<std::pair<double, double>> combined;
            for (const auto& entry : drawn) {
                const auto range = visible_xy_y_range(*entry.x, *entry.y, view.x_axis, log_y);
                if (!range)
                    continue;
                if (!combined)
                    combined = range;
                else {
                    combined->first = std::min(combined->first, range->first);
                    combined->second = std::max(combined->second, range->second);
                }
            }
            double low = full_min;
            double high = full_max;
            fit_y_range(combined, log_y, full_min, full_max, low, high);
            view.y_min[side0] = low;
            view.y_max[side0] = high;
            view.y_min[1 - side0] = low;
            view.y_max[1 - side0] = high;
            ImPlot::SetNextAxisLimits(ImAxis_Y1, low, high, ImPlotCond_Always);
        }
        const ImPlotFlags flags = ImPlotFlags_NoTitle | ImPlotFlags_NoMenus |
                                  ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText;
        bool plot_drawn = false;
        if (ImPlot::BeginPlot(plot_id, ImVec2(-1.0f, height), flags)) {
            plot_drawn = true;
            setup_xy_axes(view.x_axis, view.y_min[side0], view.y_max[side0], full_min, full_max,
                          log_x, log_y, x_label, drawn[0].y_label);
            const AxisView visible = read_visible_x_axis(view.x_axis);
            const int width = std::max(1, static_cast<int>(ImPlot::GetPlotSize().x));
            for (const auto& entry : drawn) {
                refresh_xy_cache(view, curves[entry.index], entry.side, visible, log_y, width);
                any_truncated = any_truncated || view.caches[entry.side].truncated;
                draw_xy_series(view, entry.side, curves[entry.index], true);
            }
            if (ImPlot::IsPlotHovered()) {
                const ImPlotPoint mouse = ImPlot::GetPlotMousePos();
                struct Hit {
                    const AvailableCurve* curve{nullptr};
                    std::optional<std::size_t> index;
                    double x{0.0};
                    double y{0.0};
                };
                std::vector<Hit> hits;
                for (const auto& entry : drawn) {
                    const auto index =
                        nearest_xy_sample(*entry.x, *entry.y, visible, log_y, mouse.x);
                    if (!index)
                        continue;
                    Hit hit;
                    hit.curve = &entry;
                    hit.index = index;
                    hit.x = (*entry.x)[*index];
                    hit.y = (*entry.y)[*index];
                    hits.push_back(hit);
                    draw_xy_marker(curves[entry.index], entry.side, hit.x, hit.y, true);
                }
                if (!hits.empty()) {
                    ImGui::BeginTooltip();
                    ImGui::TextUnformatted("完整结果最近点");
                    ImGui::Separator();
                    for (const auto& hit : hits)
                        draw_xy_hover_tooltip_row(curves[hit.curve->index], *hit.index, x_unit,
                                                  nullptr, {});
                    ImGui::EndTooltip();
                }
            }
            ImPlot::EndPlot();
        }
        if (plot_drawn) {
            view.need_reset = false;
            view.reset_y[0] = view.reset_y[1] = false;
            bool cache_invalid = false;
            clamp_xy_x_after_plot(view, cache_invalid, view.need_reset);
            if (cache_invalid) {
                for (auto& cache : view.caches)
                    cache.valid = false;
            }
        }
    } else {
        const bool two_plots = drawn.size() == 2;
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        const float plot_height =
            two_plots ? std::max(90.0f, (height - spacing) * 0.5f) : height;
        bool any_drawn = false;
        for (const auto& entry : drawn) {
            const int side = entry.side;
            if (two_plots) {
                ImGui::TextColored(entry.color, "%s", entry.label);
                tooltip_if_hovered("此图纵轴使用该来源自身的物理量/单位与结果；不与其他来源共用纵轴。");
            }
            const std::string single_plot_id =
                two_plots ? std::string(plot_id) + "_" + std::to_string(side) : std::string(plot_id);
            const bool reset_this_y = view.reset_y[side];
            const double full_min = view.y_full_min[side];
            const double full_max = view.y_full_max[side];
            if (view.need_reset)
                ImPlot::SetNextAxisLimits(ImAxis_X1, view.x_axis.view_min, view.x_axis.view_max,
                                          ImPlotCond_Always);
            if (reset_this_y) {
                const auto range = visible_xy_y_range(*entry.x, *entry.y, view.x_axis, log_y);
                double low = full_min;
                double high = full_max;
                fit_y_range(range, log_y, full_min, full_max, low, high);
                view.y_min[side] = low;
                view.y_max[side] = high;
                ImPlot::SetNextAxisLimits(ImAxis_Y1, low, high, ImPlotCond_Always);
            }
            const ImPlotFlags flags = ImPlotFlags_NoTitle | ImPlotFlags_NoMenus |
                                      ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText |
                                      ImPlotFlags_NoLegend;
            bool plot_drawn = false;
            if (ImPlot::BeginPlot(single_plot_id.c_str(), ImVec2(-1.0f, plot_height), flags)) {
                plot_drawn = true;
                setup_xy_axes(view.x_axis, view.y_min[side], view.y_max[side], full_min, full_max,
                              log_x, log_y, x_label, entry.y_label);
                const AxisView visible = read_visible_x_axis(view.x_axis);
                const int width = std::max(1, static_cast<int>(ImPlot::GetPlotSize().x));
                refresh_xy_cache(view, curves[entry.index], side, visible, log_y, width);
                any_truncated = any_truncated || view.caches[side].truncated;
                draw_xy_series(view, side, curves[entry.index], false);
                if (ImPlot::IsPlotHovered()) {
                    const ImPlotPoint mouse = ImPlot::GetPlotMousePos();
                    const auto index =
                        nearest_xy_sample(*entry.x, *entry.y, visible, log_y, mouse.x);
                    if (index) {
                        const double x = (*entry.x)[*index];
                        const double y = (*entry.y)[*index];
                        draw_xy_marker(curves[entry.index], side, x, y, true);
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted("完整结果最近点");
                        ImGui::Separator();
                        draw_xy_hover_tooltip_row(curves[entry.index], *index, x_unit, nullptr, {});
                        ImGui::EndTooltip();
                    }
                }
                ImPlot::EndPlot();
            }
            if (plot_drawn) {
                any_drawn = true;
                view.reset_y[side] = false;
                if (!two_plots || side == drawn.back().side)
                    view.need_reset = false;
            }
        }
        if (any_drawn) {
            bool cache_invalid = false;
            clamp_xy_x_after_plot(view, cache_invalid, view.need_reset);
            if (cache_invalid) {
                for (auto& cache : view.caches) {
                    if (cache.valid)
                        cache.valid = false;
                }
            }
        }
    }
    if (any_truncated)
        muted_text("当前范围点数较多，显示已按屏幕分区保守降采样并保留极值；悬浮与导出仍使用完整结果。");
}

}  // namespace gmtools::imgui
