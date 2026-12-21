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
#include <vector>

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

std::string spectrum_options_signature(const SpectrumOptions& options) {
    std::string text;
    text += "k" + std::to_string(static_cast<int>(options.kind));
    text += "w" + std::to_string(static_cast<int>(options.window));
    text += options.welch ? "W" : "w";
    text += options.remove_mean ? (*options.remove_mean ? "M" : "m") : "d";
    text += "n" + (options.nfft ? std::to_string(*options.nfft) : std::string{"a"});
    text += "s" + std::to_string(options.segment_length);
    text += "o" + exact_number(options.overlap_fraction);
    text += "f" + std::to_string(options.fft_length);
    return text;
}

std::string spectrum_label(SpectrumKind kind) {
    switch (kind) {
    case SpectrumKind::Fft: return tr("FFT 模值谱");
    case SpectrumKind::Amplitude: return tr("单边幅值谱");
    case SpectrumKind::Fas: return tr("Fourier 幅值谱 (FAS)");
    case SpectrumKind::Psd: return tr("Welch 功率谱密度 (PSD)");
    }
    return tr("频谱");
}

const char* window_name(WindowType window) {
    switch (window) {
    case WindowType::Rectangular: return tr("矩形窗 (Rectangular)");
    case WindowType::Hann: return tr("Hann 窗");
    case WindowType::Hamming: return tr("Hamming 窗");
    case WindowType::Blackman: return tr("Blackman 窗");
    }
    return tr("矩形窗");
}

void invalidate_spectrum(App& app) {
    app.workspace.analysis.invalidate_spectrum_results();
    app.cancel_active_analysis(AnalysisTaskType::Spectrum);
}

std::vector<AnalysisSource> requested_sources(AnalysisObject object) {
    switch (object) {
    case AnalysisObject::Original: return {AnalysisSource::Original};
    case AnalysisObject::Processed: return {AnalysisSource::Processed};
    case AnalysisObject::Compare: return {AnalysisSource::Original, AnalysisSource::Processed};
    }
    return {AnalysisSource::Original};
}

std::string result_filename(const Workspace& ws, std::size_t channel, AnalysisSource source,
                            const char* kind) {
    std::string stem = path_to_utf8(ws.record.source_path.stem());
    if (stem.empty())
        stem = "record";
    std::string channel_label = channel + 1 < 10 ? "0" + std::to_string(channel + 1)
                                                  : std::to_string(channel + 1);
    return stem + "-ch" + channel_label + "-" +
           (source == AnalysisSource::Processed ? "processed" : "original") + "-" + kind + ".csv";
}

}  // namespace

void draw_spectrum_page(App& app) {
    auto& ws = app.workspace;
    auto& state = ws.analysis;
    const auto* original = ws.viewed_trace();
    if (!original)
        return;
    const std::size_t channel = ws.selection.view_channel;
    const auto object = ws.selection.analysis_object;
    auto& options = state.spectrum_options;
    bool options_changed = false;

    ImGui::TextColored(accent_color(), "%s", tr("频谱分析"));
    ImGui::SameLine();
    muted_text(tr("当前通道：") + trace_title(*original, channel + 1) + " · " +
               (object == AnalysisObject::Original
                    ? tr("原始数据")
                    : (object == AnalysisObject::Processed ? tr("处理后数据")
                                                          : tr("原始/处理后对比"))));
    ImGui::Separator();

    int kind_index = static_cast<int>(options.kind);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("谱类型"));
    ImGui::SameLine(110.0f);
    ImGui::SetNextItemWidth(240.0f);
    const std::string kind_items = combo_items(
        {tr("FFT 模值谱"), tr("单边幅值谱"), tr("Fourier 幅值谱 (FAS)"),
         tr("Welch 功率谱密度 (PSD)")});
    if (ImGui::Combo("##spectrum_kind", &kind_index,
                     kind_items.c_str())) {
        options.kind = static_cast<SpectrumKind>(kind_index);
        const bool psd = options.kind == SpectrumKind::Psd;
        // 沿用旧 GUI 切换谱型时的可见默认；不改核心算法或归一化定义。
        options.welch = psd;
        options.window = psd ? WindowType::Hann : WindowType::Rectangular;
        options.remove_mean = psd;
        options_changed = true;
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("重新计算频谱"))) {
        for (const auto source : requested_sources(object)) {
            if (analysis_source_available(ws, channel, source))
                app.force_analysis(AnalysisTaskType::Spectrum, channel, source);
        }
    }
    tooltip_if_hovered(tr("重新计算当前模式涉及的可用来源；已在排队的请求不会重复加入。"));
    ImGui::TextUnformatted(tr("窗函数"));
    ImGui::SameLine(110.0f);
    ImGui::SetNextItemWidth(210.0f);
    if (ImGui::BeginCombo("##spectrum_window", window_name(options.window))) {
        for (const auto window : {WindowType::Rectangular, WindowType::Hann, WindowType::Hamming,
                                  WindowType::Blackman}) {
            ImGui::PushID(static_cast<int>(window));
            const bool selected = options.window == window;
            if (ImGui::Selectable(window_name(window), selected)) {
                options.window = window;
                options_changed = true;
            }
            if (selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    bool remove_mean = options.remove_mean.value_or(false);
    if (ImGui::Checkbox((std::string{tr("去除均值（逐段）")} + "##spectrum_remove_mean").c_str(),
                        &remove_mean)) {
        options.remove_mean = remove_mean;
        options_changed = true;
    }
    tooltip_if_hovered(tr("核心仅支持逐记录/逐 Welch 段去除均值；没有线性去趋势参数。PSD 默认启用。"));

    if (options.kind == SpectrumKind::Psd) {
        int segment = static_cast<int>(std::min<std::size_t>(
            options.segment_length, static_cast<std::size_t>(INT32_MAX)));
        ImGui::TextUnformatted(tr("Welch 段长"));
        ImGui::SameLine(110.0f);
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::InputInt("##spectrum_segment", &segment, 256, 1024)) {
            if (segment < 0)
                segment = 0;
            if (segment == 1)
                segment = 2;
            options.segment_length = static_cast<std::size_t>(segment);
            options_changed = true;
        }
        tooltip_if_hovered(tr("0 = 自动 min(4096, 样本数)；核心要求段长 2..样本数，段数不超过 100000。"));
        ImGui::SameLine();
        double overlap = options.overlap_fraction;
        ImGui::TextUnformatted(tr("重叠率"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90.0f);
        if (ImGui::InputDouble("##spectrum_overlap", &overlap, 0.05, 0.1, "%.3f")) {
            options.overlap_fraction = std::clamp(overlap, 0.0, 0.95);
            options_changed = true;
        }
        tooltip_if_hovered(tr("相邻段重叠比例，核心允许 [0,1)；界面限制到 0–0.95。"));
        int fft_length = static_cast<int>(std::min<std::size_t>(
            options.fft_length, static_cast<std::size_t>(INT32_MAX)));
        ImGui::TextUnformatted(tr("段 FFT 长度"));
        ImGui::SameLine(110.0f);
        ImGui::SetNextItemWidth(110.0f);
        if (ImGui::InputInt("##spectrum_fft_length", &fft_length, 256, 1024)) {
            if (fft_length < 0)
                fft_length = 0;
            options.fft_length = static_cast<std::size_t>(fft_length);
            options_changed = true;
        }
        tooltip_if_hovered(tr("0 = 与段长相同；不得小于段长，最大 2^24。"));
    } else {
        int nfft = static_cast<int>(std::min<std::size_t>(
            options.nfft.value_or(0), static_cast<std::size_t>(INT32_MAX)));
        ImGui::TextUnformatted(tr("NFFT / 补零长度"));
        ImGui::SameLine(110.0f);
        ImGui::SetNextItemWidth(130.0f);
        if (ImGui::InputInt("##spectrum_nfft", &nfft, 256, 1024)) {
            if (nfft <= 0) {
                options.nfft.reset();
            } else {
                options.nfft = static_cast<std::size_t>(std::min(nfft, 1 << 24));
            }
            options_changed = true;
        }
        tooltip_if_hovered(tr("0 = 自动使用样本数 N；不得短于完整记录，最大 2^24。仅 PSD 使用段长/重叠/段 FFT。"));
    }
    if (options_changed) {
        if (options.kind != SpectrumKind::Psd)
            options.welch = false;
        invalidate_spectrum(app);
    }

    bool log_x = state.spectrum_log_x;
    bool log_y = state.spectrum_log_y;
    ImGui::TextUnformatted(tr("坐标与显示"));
    ImGui::SameLine(110.0f);
    if (ImGui::Checkbox((std::string{tr("对数频率轴")} + "##spectrum_log_x").c_str(), &log_x)) {
        state.spectrum_log_x = log_x;
        reset_xy_domain(state.spectrum_view);
    }
    tooltip_if_hovered(tr("对数轴只绘制有限且为正的频率点；0 Hz 等非正值仍保留在完整结果与导出中。"));
    ImGui::SameLine();
    if (ImGui::Checkbox((std::string{tr("对数谱值轴")} + "##spectrum_log_y").c_str(), &log_y)) {
        state.spectrum_log_y = log_y;
        reset_xy_domain(state.spectrum_view);
    }
    tooltip_if_hovered(tr("对数轴只绘制有限且为正的谱值点；非正值不被删除、替换或用于连线。"));
    ImGui::SameLine();
    if (ImGui::Button(tr("重置视图"))) {
        reset_xy_domain(state.spectrum_view);
    }
    tooltip_if_hovered(tr("恢复完整频率范围并按当前可见数据重置谱值纵轴。"));

    if (object == AnalysisObject::Compare) {
        ImGui::SameLine();
        if (ImGui::Checkbox((std::string{tr("显示原始")} + "##spectrum_show_orig").c_str(),
                            &state.spectrum_show_original)) {
            state.spectrum_view.reset_y[0] = true;
            state.spectrum_view.reset_y[1] = true;
        }
        ImGui::SameLine();
        if (ImGui::Checkbox((std::string{tr("显示处理后")} + "##spectrum_show_proc").c_str(),
                            &state.spectrum_show_processed)) {
            state.spectrum_view.reset_y[0] = true;
            state.spectrum_view.reset_y[1] = true;
        }
    }
    ImGui::Spacing();

    std::array<AnalysisSource, 2> sources{AnalysisSource::Original, AnalysisSource::Original};
    std::size_t source_count = 0;
    for (const auto source : requested_sources(object))
        sources[source_count++] = source;

    // 按需自动请求当前模式需要的可用来源；失败/不适用不会在每帧重复发起。
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        if (!analysis_source_available(ws, channel, source))
            continue;
        if (ws.spectrum_slot_status(channel, source) == AnalysisSlotStatus::Empty)
            app.ensure_analysis(AnalysisTaskType::Spectrum, channel, source);
    }

    const std::string options_tag = spectrum_options_signature(options);
    std::string identity = "ch" + std::to_string(channel) + "|cv" +
                           std::to_string(ws.record.channel_versions[channel]) + "|obj" +
                           std::to_string(static_cast<int>(object)) + "|" + options_tag + "|";
    std::array<AnalysisCurveInput, 2> curves;
    std::string missing_text;
    bool any_valid = false;
    bool any_pending = false;
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        auto& curve = curves[i];
        curve.source = source;
        curve.requested = true;
        curve.show = object != AnalysisObject::Compare ||
                     (source == AnalysisSource::Original ? state.spectrum_show_original
                                                         : state.spectrum_show_processed);
        curve.label = analysis_source_label(source);
        curve.quantity_tag = tr("频率");
        const auto slot_token = state.spectrum_slot(channel, source).token;
        curve.data_tag = std::string{"spec:"} + std::to_string(static_cast<int>(source)) + ":" +
                         std::to_string(ws.record.channel_versions[channel]) + ":t" +
                         std::to_string(slot_token);
        if (source == AnalysisSource::Processed) {
            curve.data_tag += ":" + std::to_string(ws.processing.recipe_version) + ":" +
                              std::to_string(ws.processed_result_version(channel));
            identity += "p" + std::to_string(ws.processing.recipe_version) + ":" +
                        std::to_string(ws.processed_result_version(channel)) + ";";
        }
        identity += "t" + std::to_string(slot_token) + ";";
        if (!analysis_source_available(ws, channel, source)) {
            const std::string reason = analysis_source_missing_reason(ws, channel, source);
            if (!missing_text.empty())
                missing_text += " ";
            missing_text += std::string{analysis_source_label(source)} + tr("不可用：") + reason;
            continue;
        }
        const auto status = ws.spectrum_slot_status(channel, source);
        if (status == AnalysisSlotStatus::Pending) {
            any_pending = true;
            continue;
        }
        if (status == AnalysisSlotStatus::Valid) {
            const auto& slot = state.spectrum_slot(channel, source);
            if (slot.result.available && !slot.result.frequency_hz.empty() &&
                slot.result.frequency_hz.size() == slot.result.value.size()) {
                curve.result_valid = true;
                curve.x = &slot.result.frequency_hz;
                curve.y = &slot.result.value;
                curve.unit_text = slot.result.unit_text;
                curve.y_label = std::string{tr("谱值（")} + slot.result.unit_text + tr("）");
                curve.compatibility_tag =
                    std::to_string(static_cast<int>(slot.result.quantity)) + "|" +
                    std::to_string(static_cast<int>(slot.result.unit)) + "|" +
                    std::to_string(static_cast<int>(slot.result.kind));
                any_valid = true;
                identity += std::string{"v"} + std::to_string(static_cast<int>(source)) + ";";
                continue;
            }
        }
        // 失败、不适用或结果不一致：显示诊断并允许用户明确重试。
        const auto& slot = state.spectrum_slot(channel, source);
        const std::string diag = slot.diagnostics.empty()
                                     ? std::string{tr("计算未产生可用结果。")}
                                     : diagnostic_text(slot.diagnostics);
        ImGui::PushID(static_cast<int>(source));
        ImGui::TextColored(error_color(), "%s：%s", analysis_source_label(source),
                           status == AnalysisSlotStatus::Failed ? tr("计算失败/不适用")
                                                               : tr("结果不可用"));
        wrapped_text(diag);
        if (ImGui::SmallButton(tr("重试该来源频谱")))
            app.force_analysis(AnalysisTaskType::Spectrum, channel, source);
        ImGui::PopID();
    }
    if (!missing_text.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextColored(warning_color(), "%s", missing_text.c_str());
        if (object == AnalysisObject::Compare)
            ImGui::TextColored(warning_color(),
                               "%s",
                               tr("对比未完成：缺少一侧有效结果；不会以原始数据代替处理后结果。"));
        ImGui::PopTextWrapPos();
    }

    if (object == AnalysisObject::Processed && !analysis_source_available(ws, channel, sources[0])) {
        // 明确提示后直接返回，不显示任何伪造曲线。
        return;
    }
    if (any_pending)
        muted_text(tr("频谱正在后台计算；等待期间保留已有效的另一侧结果与当前参数。"));

    // 导出按钮：原始/处理后分别导出，即使对比模式也不合并文件。
    bool any_export = false;
    std::vector<std::string> peak_lines;
    for (std::size_t i = 0; i < source_count; ++i) {
        const auto source = sources[i];
        if (ws.spectrum_slot_status(channel, source) != AnalysisSlotStatus::Valid)
            continue;
        const auto& slot = state.spectrum_slot(channel, source);
        if (!slot.result.available)
            continue;
        if (!any_export) {
            ImGui::Spacing();
            any_export = true;
        } else {
            ImGui::SameLine();
        }
        char label_buffer[256];
        std::snprintf(label_buffer, sizeof(label_buffer), tr("导出%s频谱…"),
                      analysis_source_label(source));
        const std::string label{label_buffer};
        ImGui::PushID(static_cast<int>(source) + 100);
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
                if (work.spectrum_slot_status(channel, source) != AnalysisSlotStatus::Valid)
                    return std::nullopt;
                const auto& current = work.analysis.spectrum_slot(channel, source);
                if (current.token != token || !current.result.available)
                    return std::nullopt;
                if (source == AnalysisSource::Processed &&
                    (!work.processing_result_valid(channel) ||
                     work.processing.recipe_version != recipe_version ||
                     work.processed_result_version(channel) != result_version))
                    return std::nullopt;
                auto result = std::make_shared<Spectrum>(current.result);
                AnalysisExportSnapshot snapshot;
                if (source == AnalysisSource::Original) {
                    auto record = work.record.record;
                    if (!record || channel >= record->data.traces.size())
                        return std::nullopt;
                    snapshot.serialize = [result, record, channel] {
                        return spectrum_csv(record->data.traces[channel], *result);
                    };
                } else {
                    const auto* processed = work.processing.result_for(channel);
                    if (!processed)
                        return std::nullopt;
                    auto trace = std::make_shared<Trace>(processed->trace);
                    snapshot.serialize = [result, trace] {
                        return spectrum_csv(*trace, *result);
                    };
                }
                return snapshot;
            };
            export_analysis_text(app, result_filename(ws, channel, source, "spectrum"), "csv",
                                 tr("CSV 文件"), tr("导出频谱分析结果"), std::move(build_snapshot));
        }
        tooltip_if_hovered(tr("使用完整频谱结果导出核心 CSV；显示缩放、降采样、图例/坐标轴切换不影响导出。"));
        ImGui::PopID();
        const std::string peak = tr("峰值 ") + displayed_number(slot.result.peak_value) + " " +
                                 slot.result.unit_text + " @ " +
                                 displayed_number(slot.result.peak_frequency_hz) + " Hz";
        peak_lines.push_back(source_count > 1
                                 ? std::string{analysis_source_label(source)} + " " + peak
                                 : peak);
    }
    for (std::size_t i = 0; i < peak_lines.size(); ++i) {
        ImGui::PushID(static_cast<int>(i) + 700);
        muted_text(peak_lines[i]);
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
            app.request_chart_png(spectrum_chart_key(ws, channel, object),
                                  chart_png_default_name(ws, channel, scope, "spectrum"));
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s",
                              any_curve_visible
                                  ? tr("保存当前频谱图（含实际显示的对比曲线或分图、坐标轴与图例）。")
                                  : tr("当前没有可显示的频谱曲线（可能均已隐藏）。"));
    }
    if (!any_valid)
        return;
    ImGui::Spacing();
    const float height = std::max(140.0f, ImGui::GetContentRegionAvail().y - 26.0f);
    app.chart_capture.note_key(spectrum_chart_key(ws, channel, object));
    draw_analysis_xy_plot(app, state.spectrum_view, state.spectrum_log_x, state.spectrum_log_y,
                          identity, height, "##spectrum_plot",
                          tr("频率 (Hz)"), "Hz", curves);
    const auto& final_options = state.spectrum_options;
    const std::string footer_note =
        final_options.kind == SpectrumKind::Psd
            ? std::string{tr(" · Welch 分段估计（逐段去均值/置窗）")}
            : std::string{tr(" · 全记录 FFT（补零长度 ")} +
                  (final_options.nfft ? std::to_string(*final_options.nfft)
                                      : std::string{tr("自动")}) +
                  tr("）");
    truncated_text("##spectrum_footer",
                   std::string{tr("当前谱类型：")} + spectrum_label(final_options.kind) +
                       footer_note + tr("；完整结果与导出不依赖显示缩放或图例。"),
                   tr("当前频谱参数与显示说明"));
}

}  // namespace gmtools::imgui
