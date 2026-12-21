#include "dialogs/parse_dialog.hpp"

#include "app.hpp"
#include "common/file_dialog.hpp"
#include "common/format.hpp"
#include "common/localization.hpp"
#include "common/theme.hpp"
#include "common/ui_helpers.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numeric>
#include <sstream>
#include <stdexcept>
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

bool suggestion_applicable(const TextSuggestion& suggestions) {
    const auto& proposed = suggestions.options;
    return proposed.text.first_line || proposed.text.layout || proposed.text.time_column ||
           proposed.overrides.quantity || proposed.overrides.unit;
}

std::string join_columns(const std::vector<std::size_t>& columns) {
    std::string text;
    for (std::size_t i = 0; i < columns.size(); ++i) {
        if (i)
            text += ',';
        text += std::to_string(columns[i]);
    }
    return text;
}

std::vector<Unit> allowed_units(bool quantity_override, Quantity quantity) {
    std::vector<Unit> result;
    for (const auto unit : units()) {
        if (quantity_override && quantity != Quantity::Unknown) {
            if (compatible_quantity_unit(quantity, unit))
                result.push_back(unit);
        } else {
            result.push_back(unit);
        }
    }
    return result;
}

std::vector<Unit> calibration_units() {
    std::vector<Unit> result;
    for (const auto unit : units())
        if (unit_factor(unit, unit))
            result.push_back(unit);
    return result;
}

std::string header_preview_for(const ReadResult& result) {
    std::string text;
    for (std::size_t i = 0; i < result.data.traces.size(); ++i) {
        const auto& trace = result.data.traces[i];
        if (!text.empty())
            text += "\n";
        text += trace_title(trace, i + 1) + "\n";
        if (trace.start_time)
            text += tr("起始 UTC = ") + timestamp(*trace.start_time) + "\n";
        if (trace.relative_start_seconds)
            text += tr("相对起点 = ") + displayed_number(*trace.relative_start_seconds) + " s\n";
        text += timing_text(trace) + "\n";
        for (const auto* key : {"modified.dimension", "modified.sensitivity", "modified.si_unit",
                                "calibration.factor", "mseed.encoding", "sac.reference_utc",
                                "channel.source_id"}) {
            const auto it = trace.attributes.find(key);
            if (it != trace.attributes.end())
                text += std::string{key} + " = " + it->second + "\n";
        }
    }
    return text;
}

} // namespace

void ParseDialogState::build_source_preview() {
    raw_text = false;
    raw_preview_text.clear();
    raw_preview_label.clear();
    header_preview_text.clear();
    header_preview_available = false;
    if (!input)
        return;
    if (const auto text = text_view(input->bytes); text) {
        raw_text = true;
        constexpr std::size_t limit = 220;
        constexpr std::size_t line_limit = 1000;
        std::vector<std::string> lines;
        std::string_view rest = *text;
        std::size_t row = 0;
        while (!rest.empty()) {
            ++row;
            const auto end = rest.find_first_of("\r\n");
            const auto line = rest.substr(0, end);
            if (row <= limit) {
                std::size_t visible = std::min(line.size(), line_limit);
                while (visible < line.size() &&
                       (static_cast<unsigned char>(line[visible]) & 0xc0) == 0x80)
                    --visible;
                std::string display{line.substr(0, visible)};
                if (visible < line.size())
                    display += "…";
                char prefix[32];
                std::snprintf(prefix, sizeof(prefix), "%6zu  ", row);
                lines.emplace_back(std::string{prefix} + display);
            }
            if (end == std::string_view::npos)
                break;
            rest.remove_prefix(end + (rest[end] == '\r' && rest.substr(end, 2) == "\r\n" ? 2 : 1));
        }
        for (std::size_t i = 0; i < lines.size(); ++i) {
            if (i)
                raw_preview_text += '\n';
            raw_preview_text += lines[i];
        }
        raw_preview_label = std::string{tr("原文预览 · 前 ")} +
                            std::to_string(lines.size()) + tr(" 行 / 共 ") +
                            std::to_string(row) + tr(" 行");
    } else {
        raw_preview_label = tr("解码头段信息");
    }
}

void ParseDialogState::update_header_preview() {
    if (raw_text) {
        header_preview_available = false;
        return;
    }
    header_preview_available = true;
    if (preview_result && !preview_result->data.traces.empty())
        header_preview_text = header_preview_for(*preview_result);
    else
        header_preview_text.clear();
}

void ParseDialogState::load_options(const ReadOptions& options) {
    format = options.format;
    layout_index = options.text.layout
                       ? (*options.text.layout == Layout::Sequential ? 1 : 2)
                       : 0;
    delimiter = options.text.delimiter;
    first_line = options.text.first_line ? std::to_string(*options.text.first_line) : std::string{};
    last_line = options.text.last_line ? std::to_string(*options.text.last_line) : std::string{};
    data_columns = join_columns(options.text.data_columns);
    time_column = options.text.time_column ? std::to_string(*options.text.time_column) : std::string{};
    numeric_factor = options.text.numeric_factor ? exact_number(*options.text.numeric_factor) : std::string{};
    sampling_kind = options.overrides.fs_hz ? 1 : 0;
    sampling_value = options.overrides.fs_hz
                         ? exact_number(*options.overrides.fs_hz)
                         : (options.overrides.dt_seconds ? exact_number(*options.overrides.dt_seconds)
                                                         : std::string{});
    quantity_override = options.overrides.quantity.has_value();
    quantity = options.overrides.quantity.value_or(Quantity::Unknown);
    unit_override = options.overrides.unit.has_value();
    unit = options.overrides.unit.value_or(Unit::Unknown);
    calibration = options.calibration;
    calibration_factor = options.calibration_factor ? exact_number(*options.calibration_factor) : std::string{};
    calibration_unit = options.calibration_unit;
    sac_standard_units = options.sac_standard_units.value_or(false);
}

void ParseDialogState::invalidate_preview() {
    preview_valid = false;
    preview_result.reset();
    confirm_ready = false;
    pending_confirm_result.reset();
    suggestion = TextSuggestion{};
    has_suggestion = false;
    if (!raw_text)
        header_preview_text.clear();
    if (!busy)
        feedback = tr("参数已更改，请点击“预览解析”或“确认导入”应用新参数。");
}

ReadOptions ParseDialogState::current_options() const {
    ReadOptions result;
    result.format = format;
    result.extension_hint = extension;

    const auto sampling = trim(sampling_value);
    if (!sampling.empty()) {
        const auto value = parse_finite_number(sampling, tr("采样"));
        if (!value)
            throw std::invalid_argument(sampling_kind == 0 ? tr("采样间隔 dt 必须是有限数字")
                                                           : tr("采样频率 fs 必须是有限数字"));
        if (sampling_kind == 0)
            result.overrides.dt_seconds = *value;
        else
            result.overrides.fs_hz = *value;
    }
    if (quantity_override)
        result.overrides.quantity = quantity;
    if (unit_override)
        result.overrides.unit = unit;

    result.calibration = calibration;
    if (calibration == Calibration::Manual) {
        const auto factor_text = trim(calibration_factor);
        const auto factor = parse_number(factor_text);
        if (!factor || !std::isfinite(*factor) || *factor == 0.0)
            throw std::invalid_argument(tr("手动标定需要有限非零的“单位/计数”系数"));
        if (!calibration_unit)
            throw std::invalid_argument(tr("手动标定需要选择目标物理单位"));
        result.calibration_factor = *factor;
        result.calibration_unit = *calibration_unit;
    }

    const FormatId effective = format == FormatId::Auto ? detected : format;
    const bool text_enabled = raw_text && input &&
                              (is_generic_text(effective) || effective == FormatId::At2 ||
                               effective == FormatId::Vt2 || effective == FormatId::Dt2);
    if (effective == FormatId::Sac && sac_standard_units)
        result.sac_standard_units = true;
    if (!text_enabled)
        return result;

    auto& text = result.text;
    const auto first = trim(first_line);
    if (!first.empty()) {
        const auto index = parse_positive_index(first, tr("起始行"));
        if (!index)
            throw std::invalid_argument(tr("起始行必须是正整数（行号从 1 起）"));
        text.first_line = *index;
    }
    const auto last = trim(last_line);
    if (!last.empty()) {
        const auto index = parse_positive_index(last, tr("结束行"));
        if (!index)
            throw std::invalid_argument(tr("结束行必须是正整数（行号从 1 起）"));
        text.last_line = *index;
    }
    if (layout_index != 0)
        text.layout = layout_index == 1 ? Layout::Sequential : Layout::Columnar;
    text.delimiter = delimiter;
    if (layout_index != 1) {
        const auto time_text = trim(time_column);
        if (!time_text.empty()) {
            const auto index = parse_positive_index(time_text, tr("时间列"));
            if (!index)
                throw std::invalid_argument(tr("时间列必须是正整数（列号从 1 起）"));
            text.time_column = *index;
        }
        const auto columns_text = trim(data_columns);
        if (!columns_text.empty()) {
            const auto columns = parse_column_list(columns_text);
            if (!columns)
                throw std::invalid_argument(tr("数据列请使用逗号分隔的正整数，例如 2,3"));
            text.data_columns = *columns;
        }
    }
    const auto factor_text = trim(numeric_factor);
    if (!factor_text.empty()) {
        const auto factor = parse_number(factor_text);
        if (!factor || !std::isfinite(*factor))
            throw std::invalid_argument(tr("数值因子必须是有限数字"));
        if (*factor == 0.0)
            throw std::invalid_argument(tr("数值因子不能为 0"));
        text.numeric_factor = *factor;
    }
    return result;
}

void ParseDialogState::start_preview(App& app, bool confirm) {
    if (busy || !input)
        return;
    ReadOptions used;
    try {
        used = current_options();
    } catch (const std::exception& problem) {
        feedback = std::string{tr("参数无效：")} + problem.what();
        confirming = false;
        return;
    }
    preview_valid = false;
    preview_result.reset();
    confirm_ready = false;
    pending_confirm_result.reset();
    suggestion = TextSuggestion{};
    has_suggestion = false;
    preview_options = used;
    busy = true;
    confirming = confirm;
    feedback = confirm ? tr("正在解析并准备导入…") : tr("正在解析记录…");

    struct PreviewOutcome {
        std::shared_ptr<ReadResult> result;
        TextSuggestion suggestion;
        bool has_suggestion{false};
    };
    auto outcome = std::make_shared<PreviewOutcome>();
    auto bytes_input = input;
    auto* self = this;
    auto* app_ptr = &app;

    const bool started = app.start_task(
        TaskKind::Preview, confirm ? tr("正在解析并准备导入…") : tr("正在解析导入参数…"),
        [bytes_input, used, confirm, outcome](std::stop_token) {
            outcome->result = std::make_shared<ReadResult>(read(bytes_input->bytes, used));
            if (!confirm && is_generic_text(outcome->result->data.source_format)) {
                ReadOptions active = used;
                active.format = outcome->result->data.source_format;
                outcome->suggestion = suggest_text(bytes_input->bytes, active);
                outcome->has_suggestion = true;
            }
        },
        [self, app_ptr, outcome, used, confirm] {
            if (!self->open)
                return;
            self->busy = false;
            self->confirming = false;
            if (!app_ptr->task_error.empty()) {
                self->feedback = tr("解析失败：") + app_ptr->task_error;
                return;
            }
            if (!outcome || !outcome->result) {
                self->feedback = tr("解析失败：没有返回结果。");
                return;
            }
            const auto& result = *outcome->result;
            if (confirm) {
                if (!has_errors(result.diagnostics) && !result.data.traces.empty()) {
                    self->pending_confirm_result = outcome->result;
                    self->pending_confirm_options = used;
                    self->confirm_ready = true;
                    self->feedback = tr("解析完成，正在导入…");
                    return;
                }
                self->preview_result = outcome->result;
                self->preview_valid = false;
                self->update_header_preview();
                self->feedback = has_errors(result.diagnostics)
                                     ? diagnostic_text(result.diagnostics)
                                     : std::string{tr("解析结果没有任何通道，请检查输入参数或指定格式。")};
                return;
            }
            self->preview_result = outcome->result;
            self->preview_valid = !has_errors(result.diagnostics) && !result.data.traces.empty();
            self->preview_options = used;
            self->suggestion = outcome->suggestion;
            self->has_suggestion = outcome->has_suggestion;
            self->update_header_preview();
            std::string description = diagnostic_text(result.diagnostics);
            if (self->preview_valid) {
                std::string summary = std::string{tr("就绪 · ")} +
                                      format_text(result.data.source_format) + " · " +
                                      std::to_string(result.data.traces.size()) + tr(" 个通道");
                for (std::size_t i = 0; i < result.data.traces.size(); ++i) {
                    const auto& trace = result.data.traces[i];
                    summary += "\n" + trace_title(trace, i + 1) + " — " + timing_text(trace);
                }
                description = summary + (description.empty() ? "" : "\n" + description);
            } else if (description.empty()) {
                description = tr("解析失败：没有可用通道。");
            }
            for (const auto& evidence : outcome->suggestion.evidence)
                description += std::string{"\n"} + tr("建议依据 · ") + evidence;
            if (!outcome->suggestion.diagnostics.empty())
                description += "\n" + diagnostic_text(outcome->suggestion.diagnostics);
            self->feedback = description;
        });
    if (!started) {
        busy = false;
        confirming = false;
        feedback = tr("当前有任务正在执行，请稍后再解析。");
    }
}

void ParseDialogState::open_dialog(App& app, std::shared_ptr<const InputFile> input_bytes,
                                   std::filesystem::path input_path, const ReadOptions& initial) {
    input = std::move(input_bytes);
    path = std::move(input_path);
    extension = path_to_utf8(path.extension());
    detected = input ? detect_input_format(input->bytes, extension) : FormatId::Auto;
    build_source_preview();
    preview_valid = false;
    preview_result.reset();
    suggestion = TextSuggestion{};
    has_suggestion = false;
    pending_apply_suggestion = TextSuggestion{};
    profile_overwrite = false;
    busy = false;
    confirming = false;
    confirm_ready = false;
    pending_confirm_result.reset();
    load_options(initial);
    feedback = tr("请检查原文与解析参数，然后预览解析或确认导入。");
    open = true;
    start_preview(app, false);
}

void ParseDialogState::close_dialog() {
    open = false;
    busy = false;
    confirming = false;
    confirm_ready = false;
    pending_confirm_result.reset();
}

void ParseDialogState::apply_suggestions(App& app) {
    if (busy || !has_suggestion || !suggestion_applicable(suggestion))
        return;
    try {
        const auto active = current_options();
        const auto merged = merge_profile(suggestion.options, active);
        load_options(merged.options);
        invalidate_preview();
    } catch (const std::exception& problem) {
        feedback = std::string{tr("无法应用文本建议：")} + problem.what();
        return;
    }
    start_preview(app, false);
}

void ParseDialogState::draw(App& app) {
    const std::string popup_id = std::string{tr("导入设置")} + "###gmtools_parse_modal";
    const char* parse_popup_id = popup_id.c_str();
    // 后台确认成功后由 poll_tasks 设置 open=false；弹窗本身仍需在 ImGui
    // 帧内关闭，因此在 open=false 时若弹窗仍打开，补一次关闭操作。
    if (!open) {
        if (ImGui::IsPopupOpen(parse_popup_id)) {
            if (ImGui::BeginPopupModal(parse_popup_id, nullptr, ImGuiWindowFlags_NoSavedSettings)) {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
            }
        }
        return;
    }
    if (!ImGui::IsPopupOpen(parse_popup_id))
        ImGui::OpenPopup(parse_popup_id);
    if (!begin_modal(parse_popup_id, ImVec2(1080.0f, 760.0f), ImVec2(720.0f, 480.0f)))
        return;

    if (confirm_ready) {
        auto result = pending_confirm_result;
        auto options = pending_confirm_options;
        auto input_now = input;
        auto path_now = path;
        confirm_ready = false;
        pending_confirm_result.reset();
        close_dialog();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        if (result)
            app.commit_parsed(std::move(path_now), std::move(input_now), std::move(options),
                              std::move(result), "配置导入");
        return;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && !busy) {
        close_dialog();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    bool changed = false;
    ImGui::TextColored(accent_color(), "%s", tr("导入设置"));
    ImGui::SameLine();
    const std::string file = path_to_utf8(path.filename());
    const std::string full_path = path_to_utf8(path);
    truncated_text("##parse_file", file, full_path, ImGui::GetContentRegionAvail().x * 0.55f);
    ImGui::SameLine();
    muted_text(tr("行号与列号从 1 起"));
    ImGui::Separator();

    const float footer_height = ImGui::GetFrameHeightWithSpacing() + 8.0f;
    const float body_height = ImGui::GetContentRegionAvail().y - footer_height;
    const float left_width = std::clamp(ImGui::GetContentRegionAvail().x * 0.37f, 340.0f, 420.0f);

    ImGui::BeginChild("##parse_settings", ImVec2(left_width, body_height), ImGuiChildFlags_Borders);
    ImGui::BeginDisabled(busy);

    section_heading(tr("输入格式"));
    const std::string format_label =
        format == FormatId::Auto ? std::string{tr("自动识别")} : format_text(format);
    if (ImGui::BeginCombo("##input_format", format_label.c_str())) {
        if (ImGui::Selectable(tr("自动识别"), format == FormatId::Auto)) {
            if (format != FormatId::Auto) {
                format = FormatId::Auto;
                changed = true;
            }
        }
        for (const auto& info : formats()) {
            if (!info.readable)
                continue;
            ImGui::PushID(static_cast<int>(info.id));
            const bool selected = format == info.id;
            const std::string label = format_text(info.id);
            if (ImGui::Selectable(label.c_str(), selected)) {
                if (format != info.id) {
                    format = info.id;
                    changed = true;
                }
            }
            if (ImGui::IsItemHovered() && !info.notes.empty())
                ImGui::SetTooltip("%s", std::string{info.notes}.c_str());
            if (selected)
                ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if (detected != FormatId::Auto)
        muted_text(tr("自动识别结果：") + format_text(detected));

    const FormatId effective = format == FormatId::Auto ? detected : format;
    const bool generic = raw_text && input && is_generic_text(effective);
    const bool text_enabled = raw_text && input &&
                              (is_generic_text(effective) || effective == FormatId::At2 ||
                               effective == FormatId::Vt2 || effective == FormatId::Dt2);

    if (text_enabled) {
        section_heading(tr("文本数据"));
        ImGui::TextUnformatted(tr("起始行"));
        changed |= ImGui::InputTextWithHint("##first_line", tr("自动"), &first_line);
        ImGui::TextUnformatted(tr("结束行"));
        changed |= ImGui::InputTextWithHint("##last_line", tr("文件末尾"), &last_line);
        ImGui::TextUnformatted(tr("布局"));
        const std::string layout_items =
            combo_items({tr("格式默认"), tr("顺序 (Sequential)"), tr("按列 (Columnar)")});
        changed |= ImGui::Combo("##layout", &layout_index,
                                layout_items.c_str());
        tooltip_if_hovered(tr("顺序：每行数值依次属于同一通道；按列：每个数据列为一个通道。"));
        ImGui::TextUnformatted(tr("分隔符"));
        int delimiter_index = static_cast<int>(delimiter);
        const std::string delimiter_items =
            combo_items({tr("自动"), tr("空白"), tr("逗号"), tr("制表符")});
        if (ImGui::Combo("##delimiter", &delimiter_index,
                         delimiter_items.c_str())) {
            delimiter = static_cast<Delimiter>(delimiter_index);
            changed = true;
        }
        ImGui::BeginDisabled(layout_index == 1);
        ImGui::TextUnformatted(tr("数据列"));
        changed |= ImGui::InputTextWithHint("##data_columns", tr("除时间列外的全部列，例如 2,3"),
                                            &data_columns);
        ImGui::TextUnformatted(tr("时间列"));
        changed |= ImGui::InputTextWithHint("##time_column", tr("秒值列号，例如 1"), &time_column);
        ImGui::EndDisabled();
        ImGui::TextUnformatted(tr("数值因子"));
        changed |= ImGui::InputTextWithHint("##numeric_factor", tr("可选样本乘数"),
                                            &numeric_factor);
        tooltip_if_hovered(tr("在原生解码和仪器标定之后应用的样本乘数。"));
    }

    section_heading(tr("采样与源参数覆盖"));
    ImGui::TextUnformatted(tr("采样覆盖"));
    ImGui::SetNextItemWidth(96.0f);
    changed |= ImGui::Combo("##sampling_kind", &sampling_kind, "dt (s)\0fs (Hz)\0");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    changed |= ImGui::InputTextWithHint("##sampling_value", tr("留空保持源值"), &sampling_value);

    ImGui::TextUnformatted(tr("物理量覆盖"));
    changed |= ImGui::Checkbox((std::string{tr("覆盖当前物理量")} + "##parse_quantity_override").c_str(),
                               &quantity_override);
    if (quantity_override) {
        int quantity_index = static_cast<int>(quantity);
        ImGui::SetNextItemWidth(-1.0f);
        const std::string quantity_items =
            combo_items({tr("未知"), tr("加速度"), tr("速度"), tr("位移"), tr("计数")});
        if (ImGui::Combo("##parse_quantity", &quantity_index, quantity_items.c_str())) {
            quantity = static_cast<Quantity>(quantity_index);
            changed = true;
            if (unit_override) {
                const auto options = allowed_units(quantity_override, quantity);
                if (std::ranges::find(options, unit) == options.end())
                    unit = options.empty() ? Unit::Unknown : options.front();
            }
        }
    }
    ImGui::TextUnformatted(tr("输入单位覆盖"));
    changed |= ImGui::Checkbox((std::string{tr("覆盖当前单位")} + "##parse_unit_override").c_str(),
                               &unit_override);
    if (unit_override) {
        const auto options = allowed_units(quantity_override, quantity);
        if (std::ranges::find(options, unit) == options.end())
            unit = options.empty() ? Unit::Unknown : options.front();
        ImGui::SetNextItemWidth(-1.0f);
        const std::string unit_label = std::string{name(unit)};
        if (ImGui::BeginCombo("##parse_unit", unit_label.c_str())) {
            for (const auto option : options) {
                ImGui::PushID(static_cast<int>(option));
                const bool selected = option == unit;
                if (ImGui::Selectable(std::string{name(option)}.c_str(), selected)) {
                    unit = option;
                    changed = true;
                }
                if (selected)
                    ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        tooltip_if_hovered(tr("仅说明既有样本的单位，不换算数值；输入单位与物理量必须兼容。"));
    }

    section_heading(tr("标定"));
    int calibration_index = static_cast<int>(calibration);
    const std::string calibration_items =
        combo_items({tr("格式默认标定"), tr("原始 counts/数值"), tr("使用文件源标定"),
                     tr("手动标定（单位/计数）")});
    if (ImGui::Combo("##calibration", &calibration_index,
                     calibration_items.c_str())) {
        calibration = static_cast<Calibration>(calibration_index);
        changed = true;
    }
    if (calibration == Calibration::Manual) {
        ImGui::TextUnformatted(tr("单位/计数"));
        changed |= ImGui::InputTextWithHint("##calibration_factor", tr("物理单位每计数"),
                                            &calibration_factor);
        ImGui::TextUnformatted(tr("目标物理单位"));
        ImGui::SetNextItemWidth(-1.0f);
        const std::string unit_label =
            calibration_unit ? std::string{name(*calibration_unit)}
                             : std::string{tr("选择物理单位")};
        if (ImGui::BeginCombo("##calibration_unit", unit_label.c_str())) {
            if (ImGui::Selectable(tr("（未选择）"), !calibration_unit)) {
                calibration_unit.reset();
                changed = true;
            }
            for (const auto option : calibration_units()) {
                ImGui::PushID(static_cast<int>(option));
                const bool selected = calibration_unit && *calibration_unit == option;
                if (ImGui::Selectable(std::string{name(option)}.c_str(), selected)) {
                    calibration_unit = option;
                    changed = true;
                }
                if (selected)
                    ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
    }
    if (effective == FormatId::Sac) {
        changed |= ImGui::Checkbox((std::string{tr("按标准纳米单位解释 SAC IDEP")} +
                                    "##parse_sac_units").c_str(),
                                   &sac_standard_units);
        tooltip_if_hovered(tr("仅当文件数据确实遵循 SAC 纳米制时勾选。"));
    }

    if (generic) {
        section_heading(tr("文本配置 Profile"));
        if (ImGui::Button(tr("加载 Profile…"))) {
            const std::string dir = app.settings.remember_directories ? app.settings.last_input_dir : std::string{};
            const auto chosen = open_json_dialog(dir);
            if (!chosen.error.empty()) {
                feedback = tr("加载 Profile 失败：") + chosen.error;
            } else if (chosen.path) {
                const auto profile = load_profile(*chosen.path);
                if (has_errors(profile.diagnostics)) {
                    feedback = diagnostic_text(profile.diagnostics);
                } else {
                    load_options(profile.options);
                    invalidate_preview();
                    start_preview(app, false);
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("保存 Profile…"))) {
            try {
                const auto options = current_options();
                const std::string dir = app.settings.remember_directories ? app.settings.last_input_dir : std::string{};
                const std::string default_name = path_to_utf8(path.stem()) + ".profile.json";
                const auto chosen = save_json_dialog(dir, default_name);
                if (!chosen.error.empty()) {
                    feedback = tr("保存 Profile 失败：") + chosen.error;
                } else if (chosen.path) {
                    std::error_code ec;
                    const bool exists = std::filesystem::exists(*chosen.path, ec);
                    if (exists && !profile_overwrite) {
                        feedback = tr("目标 Profile 已存在；如需替换，请勾选“保存时允许覆盖已有文件”。");
                    } else {
                        const auto diagnostics = save_profile(*chosen.path, options, profile_overwrite, path);
                        feedback = has_errors(diagnostics)
                                       ? diagnostic_text(diagnostics)
                                       : tr("已保存 Profile：") + path_to_utf8(*chosen.path);
                    }
                }
            } catch (const std::exception& problem) {
                feedback = std::string{tr("保存 Profile 失败：")} + problem.what();
            }
        }
        ImGui::Checkbox((std::string{tr("保存时允许覆盖已有文件")} +
                         "##parse_profile_overwrite").c_str(),
                        &profile_overwrite);
        ImGui::PushTextWrapPos(0.0f);
        muted_text(tr("Profile 复用既有 JSON 契约，保存文本布局与采样/物理量/单位覆盖。"));
        ImGui::PopTextWrapPos();
    }

    if (generic) {
        ImGui::Spacing();
        const bool can_apply = !busy && has_suggestion && suggestion_applicable(suggestion);
        ImGui::BeginDisabled(!can_apply);
        if (ImGui::Button(tr("应用文本建议")))
            apply_suggestions(app);
        ImGui::EndDisabled();
        tooltip_if_hovered(tr("把当前自动识别建议合并到表单，然后重新预览。"));
    }

    ImGui::EndDisabled();
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##parse_preview_pane", ImVec2(0.0f, body_height), false);
    const std::string preview_title =
        raw_text ? raw_preview_label : std::string{tr("解码头段信息")};
    ImGui::TextUnformatted(preview_title.c_str());
    const float raw_height = std::max(90.0f, ImGui::GetContentRegionAvail().y * 0.46f);
    text_panel("##parse_raw_preview", raw_text ? raw_preview_text : header_preview_text,
               ImVec2(0.0f, raw_height), false,
               raw_text ? tr("（空文本）") : tr("预览解析后显示解码头段信息。"));
    ImGui::TextUnformatted(tr("解析反馈"));
    const float feedback_height = std::max(60.0f, ImGui::GetContentRegionAvail().y);
    text_panel("##parse_feedback", feedback, ImVec2(0.0f, feedback_height), true, tr("（无反馈）"));
    ImGui::EndChild();

    if (changed)
        invalidate_preview();

    ImGui::Separator();
    const float button_width = 110.0f;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float right_group_width = button_width * 3.0f + spacing * 2.0f;
    const float right_start = ImGui::GetWindowContentRegionMax().x - right_group_width;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), right_start));
    ImGui::BeginDisabled(busy);
    if (ImGui::Button(tr("取消"), ImVec2(button_width, 0.0f))) {
        close_dialog();
        ImGui::CloseCurrentPopup();
        ImGui::EndDisabled();
        ImGui::EndPopup();
        return;
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("预览解析"), ImVec2(button_width, 0.0f)))
        start_preview(app, false);
    ImGui::SameLine();
    const bool can_confirm = !busy;
    ImGui::BeginDisabled(!can_confirm);
    if (primary_button(tr("确认导入"), ImVec2(button_width, 0.0f))) {
        if (preview_valid && preview_result) {
            auto path_now = path;
            auto input_now = input;
            auto options_now = preview_options;
            auto result_now = preview_result;
            close_dialog();
            preview_result.reset();
            ImGui::CloseCurrentPopup();
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            ImGui::EndPopup();
            app.commit_parsed(std::move(path_now), std::move(input_now), std::move(options_now),
                              std::move(result_now), "配置导入");
            return;
        }
        start_preview(app, true);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

} // namespace gmtools::imgui
