#include "pages/pages.hpp"

#include "app.hpp"
#include "common/chart_capture_ui.hpp"
#include "common/chart_keys.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"
#include "pages/analysis_common.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>

namespace gmtools::imgui {
namespace {

std::string combo_items(std::initializer_list<const char*> items) {
    std::string text;
    for (const char* item : items) {
        text += item;
        text += '\0';
    }
    return text;
}

const char* component_label(ResponseSpectrumComponent component) {
    switch (component) {
    case ResponseSpectrumComponent::Sd: return tr("Sd 位移反应谱");
    case ResponseSpectrumComponent::Sv: return tr("Sv 速度反应谱");
    case ResponseSpectrumComponent::Sa: return tr("Sa 绝对加速度反应谱");
    case ResponseSpectrumComponent::Psv: return tr("PSV 拟速度反应谱");
    case ResponseSpectrumComponent::Psa: return tr("PSA 拟加速度反应谱");
    }
    return tr("Sa");
}

const char* component_unit(ResponseSpectrumComponent component) {
    switch (component) {
    case ResponseSpectrumComponent::Sd: return "m";
    case ResponseSpectrumComponent::Sv: return "m/s";
    case ResponseSpectrumComponent::Sa: return "m/s²";
    case ResponseSpectrumComponent::Psv: return "m/s";
    case ResponseSpectrumComponent::Psa: return "m/s²";
    }
    return "";
}

const char* component_note(ResponseSpectrumComponent component) {
    switch (component) {
    case ResponseSpectrumComponent::Sd: return tr("相对位移反应谱，单位 m");
    case ResponseSpectrumComponent::Sv: return tr("相对速度反应谱，单位 m/s（真实相对速度）");
    case ResponseSpectrumComponent::Sa:
        return tr("绝对加速度反应谱，单位 m/s²（真实绝对加速度）");
    case ResponseSpectrumComponent::Psv:
        return tr("拟速度反应谱 PSV = ω·Sd，单位 m/s；不要与 Sv 混同");
    case ResponseSpectrumComponent::Psa:
        return tr("拟加速度反应谱 PSA = ω²·Sd，单位 m/s²；不要与 Sa 混同");
    }
    return "";
}

const std::vector<double>* component_values(const ResponseSpectrum& result,
                                            ResponseSpectrumComponent component) {
    switch (component) {
    case ResponseSpectrumComponent::Sd: return &result.sd;
    case ResponseSpectrumComponent::Sv: return &result.sv;
    case ResponseSpectrumComponent::Sa: return &result.sa;
    case ResponseSpectrumComponent::Psv: return &result.psv;
    case ResponseSpectrumComponent::Psa: return &result.psa;
    }
    return nullptr;
}

std::string response_options_tag(const ResponseSpectrumOptions& options) {
    return "d" + exact_number(options.damping_ratio) + "|min" +
           exact_number(options.period_min_seconds) + "|max" +
           exact_number(options.period_max_seconds) + "|step" +
           exact_number(options.period_step_seconds);
}

void invalidate_response(App& app) {
    app.workspace.analysis.invalidate_response_results();
    app.cancel_active_analysis(AnalysisTaskType::ResponseSpectrum);
    reset_xy_domain(app.workspace.analysis.response_view);
}

std::vector<AnalysisSource> requested_sources(AnalysisObject object) {
    switch (object) {
    case AnalysisObject::Original: return {AnalysisSource::Original};
    case AnalysisObject::Processed: return {AnalysisSource::Processed};
    case AnalysisObject::Compare: return {AnalysisSource::Original, AnalysisSource::Processed};
    }
    return {AnalysisSource::Original};
}

std::string result_filename(const Workspace& ws, std::size_t channel, AnalysisSource source) {
    std::string stem = path_to_utf8(ws.record.source_path.stem());
    if (stem.empty())
        stem = "record";
    std::string channel_label = channel + 1 < 10 ? "0" + std::to_string(channel + 1)
                                                  : std::to_string(channel + 1);
    return stem + "-ch" + channel_label + "-" +
           (source == AnalysisSource::Processed ? "processed" : "original") + "-response.csv";
}

}  // namespace

void draw_response_spectrum_page(App& app) {
    auto& ws = app.workspace;
    auto& state = ws.analysis;
    const auto* original = ws.viewed_trace();
    if (!original)
        return;
    const std::size_t channel = ws.selection.view_channel;
    const auto object = ws.selection.analysis_object;
    auto& options = state.response_options;
    bool options_changed = false;

    ImGui::TextColored(accent_color(), "%s", tr("弹性反应谱分析"));
    ImGui::SameLine();
    muted_text(tr("当前通道：") + trace_title(*original, channel + 1) + " · " +
               (object == AnalysisObject::Original
                    ? tr("原始数据")
                    : (object == AnalysisObject::Processed ? tr("处理后数据")
                                                          : tr("原始/处理后对比"))));
    ImGui::Separator();

    int component_index = static_cast<int>(state.response_component);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("显示谱类型"));
    ImGui::SameLine(110.0f);
    ImGui::SetNextItemWidth(250.0f);
    const std::string component_items = combo_items(
        {tr("Sd 位移反应谱"), tr("Sv 速度反应谱"), tr("Sa 绝对加速度反应谱"),
         tr("PSV 拟速度反应谱"), tr("PSA 拟加速度反应谱")});
    if (ImGui::Combo("##response_component", &component_index,
                     component_items.c_str())) {
        state.response_component = static_cast<ResponseSpectrumComponent>(component_index);
        // 一次计算返回五条谱，切换 Sd/Sv/Sa/PSV/PSA 只改变展示，不重算。
        reset_xy_domain(state.response_view);
    }
    tooltip_if_hovered(tr("核心一次计算同时给出 Sd、Sv、Sa、PSV、PSA；切换仅切换曲线与单位。"));
    wrapped_text(std::string{component_note(state.response_component)} + tr("；纵轴单位 ") +
                 component_unit(state.response_component));

    double damping = options.damping_ratio;
    ImGui::TextUnformatted(tr("阻尼比"));
    ImGui::SameLine(110.0f);
    ImGui::SetNextItemWidth(100.0f);
    if (ImGui::InputDouble("##response_damping", &damping, 0.005, 0.01, "%.4f")) {
        options.damping_ratio = std::clamp(damping, 0.0, 1.0);
        options_changed = true;
    }
    tooltip_if_hovered(tr("核心要求阻尼比为有限非负数；界面沿用旧 Qt 范围 0–1，默认 0.05。"));
    double period_min = options.period_min_seconds;
    ImGui::TextUnformatted(tr("周期起 (s)"));
    ImGui::SameLine(110.0f);
    ImGui::SetNextItemWidth(95.0f);
    if (ImGui::InputDouble("##response_pmin", &period_min, 0.02, 0.2, "%.6g")) {
        options.period_min_seconds = period_min;
        options_changed = true;
    }
    double period_max = options.period_max_seconds;
    ImGui::SameLine();
    ImGui::TextUnformatted(tr("止 (s)"));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(95.0f);
    if (ImGui::InputDouble("##response_pmax", &period_max, 0.02, 0.2, "%.6g")) {
        options.period_max_seconds = period_max;
        options_changed = true;
    }
    double period_step = options.period_step_seconds;
    ImGui::SameLine();
    ImGui::TextUnformatted(tr("步长 (s)"));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(95.0f);
    if (ImGui::InputDouble("##response_step", &period_step, 0.005, 0.05, "%.6g")) {
        options.period_step_seconds = period_step;
        options_changed = true;
    }
    tooltip_if_hovered(tr("等步长线性周期网格（核心仅有这一种离散方式）；包含零周期时由核心按 T=0 规则处理，"
                          "不会除零。"));
    if (options_changed)
        invalidate_response(app);

    bool log_x = state.response_log_x;
    bool log_y = state.response_log_y;
    ImGui::TextUnformatted(tr("坐标与显示"));
    ImGui::SameLine(110.0f);
    if (ImGui::Checkbox((std::string{tr("对数周期轴")} + "##response_log_x").c_str(), &log_x)) {
        state.response_log_x = log_x;
        reset_xy_domain(state.response_view);
    }
    ImGui::SameLine();
    if (ImGui::Checkbox((std::string{tr("对数谱值轴")} + "##response_log_y").c_str(), &log_y)) {
        state.response_log_y = log_y;
        reset_xy_domain(state.response_view);
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("重置视图")))
        reset_xy_domain(state.response_view);
    tooltip_if_hovered(tr("恢复完整周期范围并按当前可见数据重置谱值纵轴。"));
    if (object == AnalysisObject::Compare) {
        ImGui::SameLine();
        if (ImGui::Checkbox((std::string{tr("显示原始")} + "##response_show_orig").c_str(),
                            &state.response_show_original)) {
            state.response_view.reset_y[0] = true;
            state.response_view.reset_y[1] = true;
        }
        ImGui::SameLine();
        if (ImGui::Checkbox((std::string{tr("显示处理后")} + "##response_show_proc").c_str(),
                            &state.response_show_processed)) {
            state.response_view.reset_y[0] = true;
            state.response_view.reset_y[1] = true;
        }
    }
    ImGui::Spacing();

    std::array<AnalysisSource, 2> sources{AnalysisSource::Original, AnalysisSource::Original};
    std::size_t source_count = 0;
    for (const auto source : requested_sources(object))
        sources[source_count++] = source;

    std::string missing_text;
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        const bool available = analysis_source_available(ws, channel, source);
        if (!available) {
            const std::string reason = analysis_source_missing_reason(ws, channel, source);
            if (!missing_text.empty())
                missing_text += " ";
            missing_text += std::string{analysis_source_label(source)} + tr("不可用：") + reason;
            continue;
        }
        const auto status = ws.response_slot_status(channel, source);
        const bool pending = status == AnalysisSlotStatus::Pending;
        if (i > 0)
            ImGui::SameLine();
        ImGui::PushID(static_cast<int>(source) + 100);
        ImGui::BeginDisabled(pending);
        char label_buffer[256];
        std::snprintf(label_buffer, sizeof(label_buffer),
                      tr(status == AnalysisSlotStatus::Valid ? "重新计算%s反应谱" : "计算%s反应谱"),
                      analysis_source_label(source));
        const std::string label{label_buffer};
        if (ImGui::Button(label.c_str()))
            app.force_analysis(AnalysisTaskType::ResponseSpectrum, channel, source);
        ImGui::EndDisabled();
        if (pending)
            ImGui::SameLine(), muted_text(tr("计算中/排队中…"));
        ImGui::PopID();
    }
    if (app.task_kind == TaskKind::Analysis && app.active_analysis &&
        app.active_analysis->type == AnalysisTaskType::ResponseSpectrum) {
        ImGui::SameLine();
        if (ImGui::Button(tr("取消反应谱计算"))) {
            app.cancel_active_analysis(AnalysisTaskType::ResponseSpectrum);
            app.set_status(tr("正在取消弹性反应谱计算…"));
        }
    }
    tooltip_if_hovered(tr("反应谱不会自动计算；修改参数、切换通道/来源后若缓存失效，请显式点击计算。"));
    if (!missing_text.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(warning_color(), "%s", missing_text.c_str());
        if (object == AnalysisObject::Compare)
            ImGui::TextColored(warning_color(),
                               "%s",
                               tr("对比未完成：缺少一侧有效结果；不自动微分/换算其他数据，也不假设未知单位。"));
        ImGui::PopTextWrapPos();
    }
    if (object == AnalysisObject::Processed && !analysis_source_available(ws, channel, sources[0]))
        return;

    const std::string options_tag = response_options_tag(options);
    const auto component = state.response_component;
    const auto* unit = component_unit(component);
    std::array<AnalysisCurveInput, 2> curves;
    bool any_valid = false;
    bool any_pending = false;
    std::string identity = "ch" + std::to_string(channel) + "|cv" +
                           std::to_string(ws.record.channel_versions[channel]) + "|obj" +
                           std::to_string(static_cast<int>(object)) + "|c" +
                           std::to_string(static_cast<int>(component)) + "|" + options_tag + "|";
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        auto& curve = curves[i];
        curve.source = source;
        curve.requested = true;
        curve.show = object != AnalysisObject::Compare ||
                     (source == AnalysisSource::Original ? state.response_show_original
                                                         : state.response_show_processed);
        curve.label = analysis_source_label(source);
        curve.unit_text = unit;
        curve.y_label =
            std::string{component_label(component)} + tr("（") + unit + tr("）");
        curve.quantity_tag = tr("周期");
        curve.compatibility_tag = std::to_string(static_cast<int>(component)) + "|acc";
        const auto slot_token = state.response_slot(channel, source).token;
        curve.data_tag = std::string{"resp:"} + std::to_string(static_cast<int>(source)) + ":" +
                         std::to_string(static_cast<int>(component)) + ":" +
                         std::to_string(ws.record.channel_versions[channel]) + ":t" +
                         std::to_string(slot_token);
        if (source == AnalysisSource::Processed)
            curve.data_tag += ":" + std::to_string(ws.processing.recipe_version) + ":" +
                              std::to_string(ws.processed_result_version(channel));
        identity += "t" + std::to_string(slot_token) + ";";
        if (source == AnalysisSource::Processed) {
            identity += "p" + std::to_string(ws.processing.recipe_version) + ":" +
                        std::to_string(ws.processed_result_version(channel)) + ";";
        }
        if (!analysis_source_available(ws, channel, source))
            continue;
        const auto status = ws.response_slot_status(channel, source);
        if (status == AnalysisSlotStatus::Pending) {
            any_pending = true;
            continue;
        }
        if (status == AnalysisSlotStatus::Valid) {
            const auto& slot = state.response_slot(channel, source);
            const auto* values = component_values(slot.result, component);
            if (slot.result.available && values && !slot.result.period_seconds.empty() &&
                values->size() == slot.result.period_seconds.size()) {
                curve.result_valid = true;
                curve.x = &slot.result.period_seconds;
                curve.y = values;
                any_valid = true;
                identity += std::string{"v"} + std::to_string(static_cast<int>(source)) + ";";
                continue;
            }
        }
        const auto& slot = state.response_slot(channel, source);
        if (status == AnalysisSlotStatus::Empty) {
            ImGui::TextColored(warning_color(), tr("%s：%s 尚未计算反应谱，请点击“计算%s反应谱”。"),
                               analysis_source_label(source),
                               trace_title(*original, channel + 1).c_str(),
                               analysis_source_label(source));
            continue;
        }
        ImGui::TextColored(error_color(), tr("%s：反应谱不可用/计算失败"),
                           analysis_source_label(source));
        wrapped_text(slot.diagnostics.empty() ? std::string{tr("计算未产生可用结果。")}
                                              : diagnostic_text(slot.diagnostics));
    }
    if (any_pending)
        muted_text(tr("弹性反应谱正在后台计算；其他来源/参数的旧请求不会在完成后覆盖当前视图。"));

    // 分别导出有效来源，不合并原始与处理后结果。
    bool any_export = false;
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        if (ws.response_slot_status(channel, source) != AnalysisSlotStatus::Valid)
            continue;
        const auto& slot = state.response_slot(channel, source);
        if (!slot.result.available)
            continue;
        if (!any_export)
            any_export = true;
        else
            ImGui::SameLine();
        ImGui::PushID(static_cast<int>(source) + 200);
        char label_buffer[256];
        std::snprintf(label_buffer, sizeof(label_buffer), tr("导出%s反应谱…"),
                      analysis_source_label(source));
        const std::string label{label_buffer};
        if (ImGui::Button(label.c_str())) {
            const auto generation = ws.record.generation;
            const auto channel_version = ws.record.channel_versions[channel];
            const auto recipe_version = ws.processing.recipe_version;
            const auto result_version = ws.processed_result_version(channel);
            const auto token = slot.token;
            auto build_snapshot =
                [&app, channel, source, generation, channel_version, recipe_version,
                 result_version, token]() -> std::optional<AnalysisExportSnapshot> {
                auto& work = app.workspace;
                if (!work.record.valid() || work.record.generation != generation ||
                    channel >= work.record.channel_count() ||
                    channel >= work.record.channel_versions.size() ||
                    work.record.channel_versions[channel] != channel_version)
                    return std::nullopt;
                if (work.response_slot_status(channel, source) != AnalysisSlotStatus::Valid)
                    return std::nullopt;
                const auto& current = work.analysis.response_slot(channel, source);
                if (current.token != token || !current.result.available)
                    return std::nullopt;
                if (source == AnalysisSource::Processed &&
                    (!work.processing_result_valid(channel) ||
                     work.processing.recipe_version != recipe_version ||
                     work.processed_result_version(channel) != result_version))
                    return std::nullopt;
                auto result = std::make_shared<ResponseSpectrum>(current.result);
                AnalysisExportSnapshot snapshot;
                if (source == AnalysisSource::Original) {
                    auto record = work.record.record;
                    if (!record || channel >= record->data.traces.size())
                        return std::nullopt;
                    snapshot.serialize = [result, record, channel] {
                        return response_spectrum_csv(record->data.traces[channel], *result);
                    };
                } else {
                    const auto* processed = work.processing.result_for(channel);
                    if (!processed)
                        return std::nullopt;
                    auto trace = std::make_shared<Trace>(processed->trace);
                    snapshot.serialize = [result, trace] {
                        return response_spectrum_csv(*trace, *result);
                    };
                }
                return snapshot;
            };
            export_analysis_text(app, result_filename(ws, channel, source), "csv",
                                 tr("CSV 文件"), tr("导出弹性反应谱结果"),
                                 std::move(build_snapshot));
        }
        tooltip_if_hovered(tr("导出核心完整反应谱 CSV（全部五条谱与完整周期网格）；不受显示缩放/图例影响。"));
        ImGui::PopID();
    }

    const bool any_curve_visible = std::ranges::any_of(
        curves, [](const AnalysisCurveInput& curve) { return curve.result_valid && curve.show; });
    if (any_valid) {
        ImGui::Spacing();
        ImGui::BeginDisabled(!any_curve_visible || app.chart_capture.armed ||
                             app.pending_png_job.has_value() ||
                             app.task_kind == TaskKind::PngExport);
        if (ImGui::Button(tr("导出 PNG 图…"))) {
            const char* scope = object == AnalysisObject::Original
                                    ? "original"
                                    : (object == AnalysisObject::Processed ? "processed" : "compare");
            app.request_chart_png(response_chart_key(ws, channel, object),
                                  chart_png_default_name(ws, channel, scope, "response"));
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s",
                              any_curve_visible
                                  ? tr("保存当前反应谱图（含实际显示的对比曲线或分图、坐标轴与图例）。")
                                  : tr("当前没有可显示的反应谱曲线（可能均已隐藏）。"));
    }
    if (!any_valid)
        return;
    ImGui::Spacing();
    const float height = std::max(140.0f, ImGui::GetContentRegionAvail().y - 26.0f);
    app.chart_capture.note_key(response_chart_key(ws, channel, object));
    draw_analysis_xy_plot(app, state.response_view, state.response_log_x,
                          state.response_log_y, identity, height, "##response_plot",
                          tr("周期 (s)"), "s", curves);
    truncated_text("##response_footer",
                   std::string{tr("当前显示：")} + component_label(component) + " · " +
                       component_note(component) +
                       tr("；核心采用等步长线性周期网格与 First-order-hold 递推，导出包含五条完整谱。"),
                   component_note(component));
}

}  // namespace gmtools::imgui
