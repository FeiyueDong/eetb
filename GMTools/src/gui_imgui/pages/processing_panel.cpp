#include "pages/pages.hpp"

#include "app.hpp"
#include "common/file_dialog.hpp"
#include "common/format.hpp"
#include "common/plot_series.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <variant>

namespace gmtools::imgui {
namespace {

const char* kOperationNames[] = {
    "时程截取（Crop）", "去均值（0 阶去趋势）", "线性去趋势（1 阶）", "Butterworth 滤波",
    "积分", "微分", "重采样",
};
constexpr int kOperationCount = static_cast<int>(sizeof(kOperationNames) / sizeof(kOperationNames[0]));

const char* filter_mode_text(FilterMode mode) {
    switch (mode) {
    case FilterMode::LowPass: return "低通";
    case FilterMode::HighPass: return "高通";
    case FilterMode::BandPass: return "带通";
    case FilterMode::BandStop: return "带阻";
    }
    return "滤波";
}

ProcessingOperation default_operation(int kind, const Trace* trace) {
    switch (kind) {
    case 0: {
        CropOptions crop;
        const auto count = trace ? trace->samples.size() : 0;
        crop.first_sample = std::size_t{1};
        crop.last_sample = std::max<std::size_t>(count, 1);
        return crop;
    }
    case 1:
        return DetrendOptions{0};
    case 2:
        return DetrendOptions{1};
    case 3: {
        ButterworthOptions filter;
        if (trace && trace_uses_time(*trace)) {
            const double nyquist = 0.5 / *trace->dt_seconds;
            if (nyquist > 0.0 && std::isfinite(nyquist) && !(filter.high_hz < nyquist)) {
                filter.high_hz = nyquist * 0.8;
                if (!(filter.low_hz > 0.0 && filter.low_hz < filter.high_hz)) {
                    filter.low_hz = filter.high_hz * 0.1;
                    if (!(filter.low_hz > 0.0))
                        filter.low_hz = filter.high_hz * 0.5;
                }
            }
        }
        return filter;
    }
    case 4:
        return IntegrationOptions{0.0};
    case 5:
        return DifferentiationOptions{};
    default: {
        ResampleOptions resample;
        resample.target_sampling_rate_hz = 100.0;
        if (trace && trace_uses_time(*trace)) {
            const double old_rate = 1.0 / *trace->dt_seconds;
            const double factor = resample.target_sampling_rate_hz / old_rate;
            if (!(factor >= 0.125 && factor <= 8.0))
                resample.target_sampling_rate_hz = old_rate;
        }
        return resample;
    }
    }
}

const char* operation_type_name(const ProcessingOperation& operation) {
    return std::visit(
        [](const auto& value) -> const char* {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, CropOptions>)
                return "时程截取";
            else if constexpr (std::is_same_v<T, DetrendOptions>)
                return value.order == 0 ? "去均值（0 阶去趋势）" : "线性去趋势";
            else if constexpr (std::is_same_v<T, ButterworthOptions>)
                return "Butterworth 滤波";
            else if constexpr (std::is_same_v<T, IntegrationOptions>)
                return "积分";
            else if constexpr (std::is_same_v<T, DifferentiationOptions>)
                return "微分";
            else
                return "重采样";
        },
        operation);
}

std::string operation_summary(const ProcessingOperation& operation) {
    return std::visit(
        [](const auto& value) -> std::string {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, CropOptions>) {
                if (value.start_seconds)
                    return "时程截取：" + displayed_number(*value.start_seconds) + " – " +
                           displayed_number(*value.end_seconds) + " s";
                if (value.first_sample)
                    return "时程截取：样本 " + std::to_string(*value.first_sample) + " – " +
                           std::to_string(*value.last_sample);
                return "时程截取（未设置范围）";
            } else if constexpr (std::is_same_v<T, DetrendOptions>) {
                return value.order == 0 ? "去均值（0 阶去趋势）" : "线性去趋势";
            } else if constexpr (std::is_same_v<T, ButterworthOptions>) {
                std::string text = std::string{"Butterworth "} + filter_mode_text(value.mode) + "，";
                if (value.mode == FilterMode::BandPass || value.mode == FilterMode::BandStop)
                    text += displayed_number(value.low_hz) + " – " + displayed_number(value.high_hz) + " Hz";
                else
                    text += displayed_number(value.cutoff_hz) + " Hz";
                text += "，" + std::to_string(value.order) + " 阶";
                if (value.zero_phase)
                    text += "，零相位";
                return text;
            } else if constexpr (std::is_same_v<T, IntegrationOptions>) {
                return "积分（梯形，初值 " + displayed_number(value.initial_value) + "）";
            } else if constexpr (std::is_same_v<T, DifferentiationOptions>) {
                return "微分（中心差分）";
            } else {
                return "重采样至 " + displayed_number(value.target_sampling_rate_hz) + " Hz（线性）";
            }
        },
        operation);
}

void load_recipe_dialog(App& app) {
    auto& ws = app.workspace;
    if (app.busy() || !ws.record.valid())
        return;
    std::string start;
    if (app.settings.remember_directories && !app.settings.last_input_dir.empty())
        start = app.settings.last_input_dir;
    else
        start = path_to_utf8(ws.record.source_path.parent_path());
    const auto picked = open_json_dialog(start);
    if (!picked.error.empty()) {
        app.show_message("无法打开配方文件", picked.error);
        return;
    }
    if (!picked.path)
        return;
    auto loaded = load_processing_recipe(*picked.path);
    if (has_errors(loaded.diagnostics)) {
        app.show_message("无法加载处理配方", "配方文件无效，当前配方保持不变。",
                         diagnostic_text(loaded.diagnostics));
        return;
    }
    ws.processing.recipe = std::move(loaded.recipe);
    app.selected_recipe_step =
        ws.processing.recipe.operations.empty()
            ? -1
            : static_cast<int>(ws.processing.recipe.operations.size() - 1);
    app.on_recipe_changed();
    app.set_status("已加载处理配方：" + path_to_utf8(picked.path->filename()));
}

void save_recipe_to(App& app, const std::filesystem::path& path, const ProcessingRecipe& recipe,
                    bool overwrite, const std::filesystem::path& protected_input) {
    const auto diagnostics = save_processing_recipe(path, recipe, overwrite, protected_input);
    if (has_errors(diagnostics)) {
        app.show_message("无法保存处理配方", "配方未写出。", diagnostic_text(diagnostics));
        return;
    }
    app.set_status("处理配方已保存：" + path_to_utf8(path));
}

void save_recipe_dialog(App& app) {
    auto& ws = app.workspace;
    if (app.busy() || !ws.record.valid())
        return;
    if (ws.processing.recipe.operations.empty()) {
        app.set_status("处理配方为空：没有可保存的步骤。");
        return;
    }
    std::string start;
    if (app.settings.remember_directories && !app.settings.last_input_dir.empty())
        start = app.settings.last_input_dir;
    else
        start = path_to_utf8(ws.record.source_path.parent_path());
    std::string suggested = trim(ws.processing.recipe.name);
    if (suggested.empty()) {
        suggested = path_to_utf8(ws.record.source_path.stem());
        if (suggested.empty())
            suggested = "processing";
        suggested += "_recipe";
    }
    const auto picked = save_json_dialog(start, suggested);
    if (!picked.error.empty()) {
        app.show_message("无法保存配方", picked.error);
        return;
    }
    if (!picked.path)
        return;
    const auto target = *picked.path;
    const auto recipe = ws.processing.recipe;
    const auto protected_input = ws.record.source_path;
    std::error_code ec;
    const bool exists = std::filesystem::exists(target, ec);
    if (!ec && exists) {
        app.ask_confirm("覆盖处理配方？",
                        path_to_utf8(target) + " 已存在，覆盖后原文件内容将丢失。", "覆盖保存",
                        [&app, target, recipe, protected_input] {
                            save_recipe_to(app, target, recipe, true, protected_input);
                        });
        return;
    }
    save_recipe_to(app, target, recipe, false, protected_input);
}

bool edit_crop(CropOptions& options, const Trace* trace) {
    bool changed = false;
    int mode = options.start_seconds.has_value() ? 0 : 1;
    if (ImGui::Combo("模式##crop_mode", &mode,
                     "按时间 (s)，相对当前步骤输入首样本\0按样本编号（1 起，闭区间）\0")) {
        CropOptions replacement;
        if (mode == 0) {
            const double span = trace ? trace->record_length().value_or(0.0) : 0.0;
            replacement.start_seconds = 0.0;
            replacement.end_seconds = span > 0.0 ? span : 1.0;
        } else {
            const auto count = trace ? trace->samples.size() : 0;
            replacement.first_sample = std::size_t{1};
            replacement.last_sample = std::max<std::size_t>(count, 1);
        }
        options = replacement;
        changed = true;
    }
    if (mode == 0) {
        double start = options.start_seconds.value_or(0.0);
        double end = options.end_seconds.value_or(1.0);
        if (ImGui::InputDouble("开始时间 (s)##crop_start", &start, 0.1, 1.0, "%.9g")) {
            options.start_seconds = start;
            changed = true;
        }
        if (ImGui::InputDouble("结束时间 (s)##crop_end", &end, 0.1, 1.0, "%.9g")) {
            options.end_seconds = end;
            changed = true;
        }
        wrapped_text("两端均包含；时间为相对当前步骤输入首样本的秒数。实际样本由核心按采样间隔取整并校验。");
    } else {
        int first = static_cast<int>(std::min<std::size_t>(
            options.first_sample.value_or(1), static_cast<std::size_t>(INT32_MAX)));
        int last = static_cast<int>(std::min<std::size_t>(
            options.last_sample.value_or(1), static_cast<std::size_t>(INT32_MAX)));
        if (ImGui::InputInt("起始样本（从 1 起）##crop_first", &first, 1, 100)) {
            options.first_sample = static_cast<std::size_t>(std::max(1, first));
            changed = true;
        }
        if (ImGui::InputInt("结束样本（包含）##crop_last", &last, 1, 100)) {
            options.last_sample = static_cast<std::size_t>(std::max(1, last));
            changed = true;
        }
        wrapped_text("样本编号从 1 起且包含首末样本；超出输入长度或顺序错误由核心拒绝并显示诊断。");
    }
    return changed;
}

bool edit_butterworth(ButterworthOptions& options) {
    bool changed = false;
    int mode = static_cast<int>(options.mode);
    if (ImGui::Combo("滤波类型##filter_mode", &mode, "低通\0高通\0带通\0带阻\0")) {
        options.mode = static_cast<FilterMode>(mode);
        if (options.mode == FilterMode::LowPass || options.mode == FilterMode::HighPass) {
            if (!(options.cutoff_hz > 0.0) && !std::isfinite(options.cutoff_hz))
                options.cutoff_hz = 1.0;
            else if (!(options.cutoff_hz > 0.0))
                options.cutoff_hz = 1.0;
        } else {
            if (!(options.low_hz > 0.0) || !(options.high_hz > options.low_hz)) {
                options.low_hz = 0.1;
                options.high_hz = 20.0;
            }
        }
        changed = true;
    }
    int order = options.order;
    if (ImGui::InputInt("阶数（1–4）##filter_order", &order, 1, 1)) {
        options.order = std::clamp(order, 1, 4);
        changed = true;
    }
    const bool band = options.mode == FilterMode::BandPass || options.mode == FilterMode::BandStop;
    if (band) {
        double low = options.low_hz;
        double high = options.high_hz;
        if (ImGui::InputDouble("低频边界 (Hz)##filter_low", &low, 0.05, 0.5, "%.9g")) {
            options.low_hz = low;
            changed = true;
        }
        if (ImGui::InputDouble("高频边界 (Hz)##filter_high", &high, 0.05, 0.5, "%.9g")) {
            options.high_hz = high;
            changed = true;
        }
        wrapped_text("带通/带阻要求 0 < 低频 < 高频 < 奈奎斯特频率；超出时由核心返回诊断。");
    } else {
        double cutoff = options.cutoff_hz;
        if (ImGui::InputDouble("截止频率 (Hz)##filter_cutoff", &cutoff, 0.05, 0.5, "%.9g")) {
            options.cutoff_hz = cutoff;
            changed = true;
        }
        wrapped_text("截止频率必须为正且低于奈奎斯特频率；零相位反向滤波需要足够样本长度。");
    }
    if (ImGui::Checkbox("零相位（正向 + 反向滤波）##filter_zero_phase", &options.zero_phase))
        changed = true;
    return changed;
}

bool edit_selected_operation(ProcessingOperation& operation, const Trace* trace) {
    bool changed = false;
    std::visit(
        [&](auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, CropOptions>) {
                changed = edit_crop(value, trace);
            } else if constexpr (std::is_same_v<T, DetrendOptions>) {
                int order = value.order;
                if (ImGui::Combo("模型##detrend_order", &order, "去均值（0 阶）\0线性去趋势（1 阶）\0")) {
                    value.order = order;
                    changed = true;
                }
                wrapped_text(value.order == 0
                                 ? "移除整个输入的均值（常数去趋势）。"
                                 : "最小二乘拟合线性趋势并从每个样本扣除；至少需要 2 个样本。");
            } else if constexpr (std::is_same_v<T, ButterworthOptions>) {
                changed = edit_butterworth(value);
            } else if constexpr (std::is_same_v<T, IntegrationOptions>) {
                double initial = value.initial_value;
                if (ImGui::InputDouble("积分初值（SI 输出单位）##integrate_initial", &initial, 0.01,
                                       0.1, "%.9g")) {
                    value.initial_value = initial;
                    changed = true;
                }
                wrapped_text("累计梯形积分：加速度→速度 (m/s)，速度→位移 (m)。初值为 SI 单位，"
                             "同一配方作用于多个通道时所有通道使用同一个初值。");
            } else if constexpr (std::is_same_v<T, ResampleOptions>) {
                double rate = value.target_sampling_rate_hz;
                if (ImGui::InputDouble("目标采样率 (Hz)##resample_rate", &rate, 1.0, 10.0, "%.9g")) {
                    value.target_sampling_rate_hz = rate;
                    changed = true;
                }
                wrapped_text("线性插值（linear_v1）。核心要求新旧采样率之比在 1/8–8 之间且输出不超过 "
                             "10,000,000 点；降采样时自动应用 4 阶零相位抗混叠低通。");
            } else if constexpr (std::is_same_v<T, DifferentiationOptions>) {
                wrapped_text("首末样本单侧差分，中间样本中心差分；速度→加速度，位移→速度；"
                             "时间步长与长度保持不变。微分放大高频噪声，必要时先加入低通滤波。");
            }
        },
        operation);
    return changed;
}

}  // namespace

void draw_processing_panel(App& app) {
    auto& ws = app.workspace;
    if (!ws.record.valid())
        return;
    if (!ImGui::CollapsingHeader("信号处理与配方###processing_panel",
                                 ImGuiTreeNodeFlags_DefaultOpen))
        return;

    auto& processing = ws.processing;
    bool auto_update = processing.auto_update;
    if (ImGui::Checkbox("自动更新###auto_update", &auto_update))
        app.on_auto_update_toggled(auto_update);
    tooltip_if_hovered("启用后，配方或处理通道变化经短暂防抖自动执行；关闭后仅手动“立即处理”。"
                       "自动更新开关和配方草稿在新记录中保留，但旧结果不会跨记录沿用。");
    ImGui::SameLine();
    const bool no_steps = processing.recipe.operations.empty();
    const bool no_channels = ws.checked_channels().empty();
    ImGui::BeginDisabled(no_steps || no_channels || app.task_kind == TaskKind::Process);
    if (primary_button("立即处理", ImVec2(96.0f, 0.0f)))
        app.request_manual_processing();
    ImGui::EndDisabled();
    tooltip_if_hovered("按当前配方重新处理全部已勾选通道（即使已有有效结果）。");

    ImGui::SameLine();
    ImGui::BeginDisabled(app.task_kind != TaskKind::Process);
    if (ImGui::Button("取消处理", ImVec2(86.0f, 0.0f))) {
        app.request_cancel_task();
        app.set_status("正在取消信号处理任务…");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("清空配方")) {
        processing.recipe.operations.clear();
        app.selected_recipe_step = -1;
        app.on_recipe_changed();
        app.set_status("处理配方已清空；旧处理结果已失效，当前仅原始数据可用。");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(app.busy());
    if (ImGui::Button("加载配方…"))
        load_recipe_dialog(app);
    ImGui::SameLine();
    if (ImGui::Button("保存配方…"))
        save_recipe_dialog(app);
    ImGui::EndDisabled();

    // 配方摘要与状态
    const auto checked = ws.checked_channels();
    std::size_t valid_count = 0;
    for (const auto channel : checked)
        if (ws.processing_result_valid(channel - 1))
            ++valid_count;
    std::string status;
    if (no_steps) {
        status = "配方为空：没有处理步骤，不产生处理后结果；查看/导出使用原始数据。";
    } else if (app.task_kind == TaskKind::Process) {
        status = app.task_label;
    } else if (app.manual_processing_pending) {
        status = "手动处理请求等待后台任务结束…";
    } else if (processing.auto_update && app.auto_processing_pending) {
        status = "等待参数稳定后自动处理…";
    } else if (checked.empty()) {
        status = "没有勾选处理通道；处理后结果不完整。";
    } else if (valid_count == checked.size()) {
        status = "已勾选 " + std::to_string(checked.size()) + " 个通道，均有当前有效处理结果。";
    } else {
        status = "已勾选 " + std::to_string(checked.size()) + " 个通道，仅 " +
                 std::to_string(valid_count) +
                 " 个通道有当前有效结果" +
                 (processing.auto_update ? "；等待自动处理。" : "；请手动执行处理。");
    }
    wrapped_text(status);
    if (processing.last_run.attempted &&
        processing.last_run.recipe_version == processing.recipe_version &&
        processing.last_run.state != gmtools::ProcessingState::Succeeded) {
        const bool cancelled = processing.last_run.state == gmtools::ProcessingState::Cancelled;
        ImGui::TextColored(cancelled ? warning_color() : error_color(),
                           cancelled ? "最近一次处理已取消" : "最近一次处理失败（未发布部分结果）");
        const auto details = diagnostic_text(processing.last_run.diagnostics);
        if (!details.empty())
            text_panel("##processing_last_diagnostics", details, ImVec2(0.0f, 58.0f), true, "（无诊断）");
    }

    ImGui::Spacing();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("配方名称");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::min(360.0f, std::max(160.0f, ImGui::GetContentRegionAvail().x - 260.0f)));
    if (ImGui::InputTextWithHint("##recipe_name", "例如：基线校正 + 带通滤波", &processing.recipe.name)) {
        if (processing.recipe.name.size() > 120)
            processing.recipe.name.resize(120);
        app.on_recipe_changed();
    }
    ImGui::SameLine();
    muted_text("步骤按从上到下顺序执行");

    // 步骤列表与参数编辑放在固定高度区域，步骤增多不会不断压缩波形。
    const float editor_height = std::clamp(ImGui::GetContentRegionAvail().y * 0.36f, 165.0f, 245.0f);
    ImGui::BeginChild("##recipe_editor_area", ImVec2(0.0f, editor_height), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float left_width = std::clamp(ImGui::GetContentRegionAvail().x * 0.42f, 230.0f, 420.0f);
    ImGui::BeginChild("##recipe_left", ImVec2(left_width, 0.0f), false);
    const float actions_height = ImGui::GetFrameHeightWithSpacing() * 2.0f + 4.0f;
    ImGui::BeginChild("##recipe_steps_list", ImVec2(0.0f, -actions_height), ImGuiChildFlags_Borders);
    auto& operations = processing.recipe.operations;
    if (app.selected_recipe_step >= static_cast<int>(operations.size()))
        app.selected_recipe_step = operations.empty() ? -1 : static_cast<int>(operations.size() - 1);
    for (std::size_t i = 0; i < operations.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        const std::string label = std::to_string(i + 1) + ". " + operation_summary(operations[i]);
        if (ImGui::Selectable(label.c_str(), app.selected_recipe_step == static_cast<int>(i)))
            app.selected_recipe_step = static_cast<int>(i);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", label.c_str());
        ImGui::PopID();
    }
    if (operations.empty())
        muted_text("尚无步骤。选择下方操作并点击“添加步骤”。");
    ImGui::EndChild();

    ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - 78.0f));
    if (ImGui::BeginCombo("##add_operation", kOperationNames[app.add_recipe_operation])) {
        for (int i = 0; i < kOperationCount; ++i) {
            if (ImGui::Selectable(kOperationNames[i], app.add_recipe_operation == i))
                app.add_recipe_operation = i;
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("添加步骤")) {
        operations.push_back(default_operation(app.add_recipe_operation, ws.viewed_trace()));
        app.selected_recipe_step = static_cast<int>(operations.size() - 1);
        app.on_recipe_changed();
    }
    const bool has_selection =
        app.selected_recipe_step >= 0 &&
        app.selected_recipe_step < static_cast<int>(operations.size());
    ImGui::BeginDisabled(!has_selection);
    if (ImGui::SmallButton("上移") && has_selection && app.selected_recipe_step > 0) {
        std::swap(operations[static_cast<std::size_t>(app.selected_recipe_step)],
                  operations[static_cast<std::size_t>(app.selected_recipe_step - 1)]);
        --app.selected_recipe_step;
        app.on_recipe_changed();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("下移") && has_selection &&
        app.selected_recipe_step + 1 < static_cast<int>(operations.size())) {
        std::swap(operations[static_cast<std::size_t>(app.selected_recipe_step)],
                  operations[static_cast<std::size_t>(app.selected_recipe_step + 1)]);
        ++app.selected_recipe_step;
        app.on_recipe_changed();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!has_selection);
    if (ImGui::SmallButton("删除") && has_selection) {
        operations.erase(operations.begin() + app.selected_recipe_step);
        if (operations.empty())
            app.selected_recipe_step = -1;
        else if (app.selected_recipe_step >= static_cast<int>(operations.size()))
            app.selected_recipe_step = static_cast<int>(operations.size() - 1);
        app.on_recipe_changed();
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##recipe_step_editor", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    if (!has_selection) {
        muted_text("选择左侧步骤以编辑参数；也双击右侧区域无效果，所有修改都会立即更新草稿。");
    } else {
        ImGui::PushID(app.selected_recipe_step);
        const auto& selected_operation =
            operations[static_cast<std::size_t>(app.selected_recipe_step)];
        ImGui::TextColored(accent_color(), "步骤 %d · %s", app.selected_recipe_step + 1,
                           operation_type_name(selected_operation));
        // 使用当前步骤类型的实际名称，而不是“添加步骤”当前选项。
        ImGui::SameLine();
        muted_text(operation_summary(selected_operation));
        ImGui::Separator();
        ImGui::PushTextWrapPos(0.0f);
        bool changed = false;
        if (edit_selected_operation(operations[static_cast<std::size_t>(app.selected_recipe_step)],
                                    ws.viewed_trace())) {
            changed = true;
        }
        ImGui::PopTextWrapPos();
        ImGui::PopID();
        if (changed)
            app.on_recipe_changed();
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

}  // namespace gmtools::imgui
